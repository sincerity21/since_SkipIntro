-- SkipIntro v1.1.0 by sincerity2103
-- Thin UE4SS v3 shim: locate the live CopyrightWidget on the game thread,
-- then ask the native DLL to advance it to AC7's own loader-wait state.

local TAG = "[SkipIntro] "

local function log(message)
    print(TAG .. tostring(message) .. "\n")
end

local function resolve_mod_dir()
    local source = debug and debug.getinfo and debug.getinfo(1, "S").source
    if type(source) ~= "string" then
        return nil
    end
    source = source:gsub("^@", ""):gsub("\\", "/")
    local scripts_dir = source:match("^(.*)/[^/]+$")
    return scripts_dir and scripts_dir:match("^(.*)/[^/]+$") or nil
end

local mod_dir = resolve_mod_dir()
if not mod_dir then
    log("ERROR: Unable to resolve the mod directory.")
    return
end

local dll_path = (mod_dir .. "/SkipIntro.dll"):gsub("/", "\\")
local init = package.loadlib(dll_path, "luaopen_SkipIntro")
local apply = package.loadlib(dll_path, "lua_SkipIntro_Apply")
local status = package.loadlib(dll_path, "lua_SkipIntro_Status")

if type(init) ~= "function" or type(apply) ~= "function" then
    log("ERROR: Failed to load SkipIntro.dll or its required exports.")
    return
end

local ok_init, ready, init_message = pcall(init)
if not ok_init then
    log("ERROR: Native initialization failed: " .. tostring(ready))
    return
end
log(tostring(init_message or "native component initialized"))
if ready ~= true then
    return
end
log("Title-screen auto-accept is intentionally disabled (no verified safe accept surface yet).")

local state = {
    done = false,
    pending = false,
    attempts = 0,
    last_message = nil,
}

local function valid(object)
    if object == nil then
        return false
    end
    local ok, result = pcall(function() return object:IsValid() end)
    return ok and result == true
end

local function find_live_copyright_widget()
    local default_ui = StaticFindObject("/Script/Nimbus.Default__UIManagerActor")
    local copyright_class = StaticFindObject("/Script/Nimbus.CopyrightWidget")
    if not valid(default_ui) or not valid(copyright_class) then
        return nil
    end

    local ok_manager, manager = pcall(function()
        return default_ui:GetCurrentUIManagerActor()
    end)
    if not ok_manager or not valid(manager) or manager.MenuWidgetArray == nil then
        return nil
    end

    local found = nil
    pcall(function()
        manager.MenuWidgetArray:ForEach(function(_, value)
            if found ~= nil then
                return
            end
            local widget = value:get()
            if not valid(widget) or not widget:IsA(copyright_class) then
                return
            end
            if widget:IsVisible() and widget:IsEnableControl() then
                found = widget
            end
        end)
    end)
    return found
end

local function try_skip()
    local widget = find_live_copyright_widget()
    if not valid(widget) then
        return
    end

    local ok, accepted, message = pcall(apply, widget:GetAddress())
    message = tostring(message or accepted)
    if state.last_message ~= message then
        state.last_message = message
        log(message)
    end
    if not ok then
        state.done = true
        log("ERROR: Native apply call failed: " .. tostring(accepted))
    elseif accepted == true then
        state.done = true
    elseif message:find("unsupported", 1, true)
        or message:find("mismatch", 1, true)
        or message:find("signatures", 1, true) then
        state.done = true
    end
end

local function begin_polling()
    -- UE4SS starts early enough to observe /Game/UI/Menu/Boot, but UObject/UI
    -- creation is asynchronous. Keep all UObject access on the game thread.
    LoopAsync(50, function()
        if state.done then
            return true
        end
        if state.pending then
            return false
        end
        state.pending = true
        state.attempts = state.attempts + 1
        ExecuteInGameThread(function()
            local ok, err = pcall(try_skip)
            if not ok then
                state.done = true
                log("ERROR: Startup probe failed: " .. tostring(err))
            elseif state.attempts >= 1200 then
                state.done = true
                log("WARN: Timed out waiting 60 seconds for the active CopyrightWidget.")
            end
            state.pending = false
        end)
        return state.done
    end)
end

if type(RegisterConsoleCommandHandler) == "function" then
    pcall(RegisterConsoleCommandHandler, "skipintro_status", function()
        if type(status) ~= "function" then
            log("Native status export is unavailable.")
            return true
        end
        local ok, applied, message = pcall(status)
        if ok then
            log("Status: applied=" .. tostring(applied) .. " — " .. tostring(message))
        else
            log("ERROR: Status query failed: " .. tostring(applied))
        end
        return true
    end)
end

begin_polling()
