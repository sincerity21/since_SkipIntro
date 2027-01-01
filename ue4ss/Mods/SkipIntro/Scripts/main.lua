-- SkipIntro v1.2.0 by sincerity2103
-- Thin UE4SS v3 loader for SkipIntro.dll.
-- Native initialization installs 2 W^X detours (UCopyrightWidget::OnInit +
-- ULevelManager::IsPreloading) so startup logos are collapsed via SetPage(7)
-- before Frame 0 and AC7 finishes preloading MainMenu cleanly with zero loading
-- screen flash. A single one-shot GameThread fallback handles late-loaded widgets.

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

local function valid(object)
    if object == nil then
        return false
    end
    local ok, result = pcall(function() return object:IsValid() end)
    return ok and result == true
end

local function try_apply_widget(widget)
    if not valid(widget) then
        return false
    end
    local ok_addr, addr = pcall(function() return widget:GetAddress() end)
    if not ok_addr or addr == nil or addr == 0 then
        return false
    end
    local ok, accepted, message = pcall(apply, addr)
    if ok and accepted == true then
        log(tostring(message or "startup logos advanced (fallback)"))
        return true
    end
    return false
end

local function check_existing_once()
    if type(status) == "function" then
        local ok_st, applied = pcall(status)
        if ok_st and applied == true then
            return
        end
    end

    local copyright_class = StaticFindObject("/Script/Nimbus.CopyrightWidget")
    local default_ui = StaticFindObject("/Script/Nimbus.Default__UIManagerActor")

    if valid(default_ui) and valid(copyright_class) then
        local ok_manager, manager = pcall(function()
            return default_ui:GetCurrentUIManagerActor()
        end)
        if ok_manager and valid(manager) and manager.MenuWidgetArray ~= nil then
            local applied = false
            pcall(function()
                manager.MenuWidgetArray:ForEach(function(_, value)
                    if applied then
                        return
                    end
                    local widget = value:get()
                    if valid(widget) and widget:IsA(copyright_class) then
                        applied = try_apply_widget(widget)
                    end
                end)
            end)
            if applied then
                return
            end
        end
    end

    if type(FindAllOf) == "function" then
        local ok_all, widgets = pcall(FindAllOf, "CopyrightWidget")
        if ok_all and type(widgets) == "table" then
            for _, widget in ipairs(widgets) do
                if try_apply_widget(widget) then
                    return
                end
            end
        end
    elseif type(FindFirstOf) == "function" then
        local ok_one, widget = pcall(FindFirstOf, "CopyrightWidget")
        if ok_one and valid(widget) then
            try_apply_widget(widget)
        end
    end
end

if type(ExecuteInGameThread) == "function" then
    pcall(ExecuteInGameThread, function()
        pcall(check_existing_once)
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
