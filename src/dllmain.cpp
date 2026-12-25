// SkipIntro v1.1.0 by sincerity2103
//
// Advances Ace Combat 7's native CopyrightWidget logo sequence to the same
// "visual sequence complete; wait for loader" state used by the stock game.
// The Lua shim supplies the live widget address from the game thread.
//
// No movie files, .pak files, Engine.ini, or save data are modified.
// Static CRT (/MT); the intended release import surface is KERNEL32.dll only.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

#include "config.h"

namespace {

constexpr const wchar_t* kVersion = L"1.1.0";

constexpr std::uintptr_t kCopyrightTickRva = 0x00656FC0u;
constexpr std::uintptr_t kVisualEndRva     = 0x0065724Du;
constexpr std::uintptr_t kLoaderWaitRva    = 0x00657096u;

constexpr std::size_t kVtableCopyrightTick = 0x0420u;
constexpr std::size_t kTimerSource         = 0x0280u;
constexpr std::size_t kIsActive            = 0x03B0u;
constexpr std::size_t kIsFinished          = 0x03C5u;
constexpr std::size_t kEndWaitFlags        = 0x04C9u;
constexpr std::size_t kSequenceTimer       = 0x04CCu;
constexpr std::size_t kCopyrightWidgetSize = 0x0540u;

constexpr std::uint32_t kExpectedTimeDateStamp = 0x6362748Eu;
constexpr std::uint32_t kExpectedSizeOfImage   = 0x0441A000u;

constexpr unsigned char kTickPrefix[] = {
    0x40, 0x53, 0x48, 0x81, 0xEC, 0x90, 0x00, 0x00, 0x00
};
constexpr unsigned char kVisualEndBytes[] = {
    0x8B, 0x83, 0x80, 0x02, 0x00, 0x00,
    0x89, 0x83, 0xCC, 0x04, 0x00, 0x00,
    0x66, 0xC7, 0x83, 0xC9, 0x04, 0x00, 0x00, 0x01, 0x00
};
constexpr unsigned char kLoaderWaitBytes[] = {
    0x80, 0xBB, 0xC9, 0x04, 0x00, 0x00, 0x00, 0x74, 0x21
};

struct State {
    HMODULE self{};
    unsigned char* gameBase{};
    HANDLE log{INVALID_HANDLE_VALUE};
    bool initialized{};
    bool enabled{true};
    bool verbose{true};
    bool hasOutdatedIni{};
    std::string outdatedDetail;
    bool buildVerified{};
    bool applied{};
    bool permanentFailure{};
    char status[160]{"not initialized"};
};

State g;

std::size_t TextLength(const char* text) {
    std::size_t n = 0;
    if (text) {
        while (text[n] != '\0') {
            ++n;
        }
    }
    return n;
}

void CopyStatus(const char* text) {
    const std::size_t cap = sizeof(g.status) - 1;
    std::size_t n = TextLength(text);
    if (n > cap) {
        n = cap;
    }
    if (n != 0) {
        std::memcpy(g.status, text, n);
    }
    g.status[n] = '\0';
}

void Log(const char* text, bool force = false) {
    if (g.log == INVALID_HANDLE_VALUE || (!g.verbose && !force)) {
        return;
    }
    SYSTEMTIME now{};
    GetLocalTime(&now);
    char prefix[] = "[00:00:00.000] ";
    const auto write2 = [](char* out, unsigned value) {
        out[0] = static_cast<char>('0' + ((value / 10u) % 10u));
        out[1] = static_cast<char>('0' + (value % 10u));
    };
    const auto write3 = [](char* out, unsigned value) {
        out[0] = static_cast<char>('0' + ((value / 100u) % 10u));
        out[1] = static_cast<char>('0' + ((value / 10u) % 10u));
        out[2] = static_cast<char>('0' + (value % 10u));
    };
    write2(prefix + 1, now.wHour);
    write2(prefix + 4, now.wMinute);
    write2(prefix + 7, now.wSecond);
    write3(prefix + 10, now.wMilliseconds);
    DWORD written = 0;
    WriteFile(g.log, prefix, static_cast<DWORD>(sizeof(prefix) - 1), &written, nullptr);
    WriteFile(g.log, text, static_cast<DWORD>(TextLength(text)), &written, nullptr);
    static constexpr char newline[] = "\r\n";
    WriteFile(g.log, newline, 2, &written, nullptr);
    FlushFileBuffers(g.log);
}

bool IsReadable(const void* address, std::size_t length) {
    if (!address || length == 0) {
        return false;
    }
    auto* cursor = static_cast<const unsigned char*>(address);
    const auto* end = cursor + length;
    if (end < cursor) {
        return false;
    }
    while (cursor < end) {
        MEMORY_BASIC_INFORMATION info{};
        if (VirtualQuery(cursor, &info, sizeof(info)) == 0 ||
            info.State != MEM_COMMIT ||
            (info.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0) {
            return false;
        }
        const auto* regionEnd =
            static_cast<const unsigned char*>(info.BaseAddress) + info.RegionSize;
        if (regionEnd <= cursor) {
            return false;
        }
        cursor = regionEnd;
    }
    return true;
}

bool ReadPeIdentity(
    const unsigned char* base,
    std::uint32_t& stamp,
    std::uint32_t& sizeOfImage)
{
    if (!base || !IsReadable(base, sizeof(IMAGE_DOS_HEADER))) {
        return false;
    }
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE ||
        dos->e_lfanew < 0x40 || dos->e_lfanew > 0x1000) {
        return false;
    }
    if (!IsReadable(base + dos->e_lfanew, sizeof(IMAGE_NT_HEADERS64))) {
        return false;
    }
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE ||
        nt->FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64 ||
        nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) {
        return false;
    }
    stamp = nt->FileHeader.TimeDateStamp;
    sizeOfImage = nt->OptionalHeader.SizeOfImage;
    return true;
}

template <std::size_t N>
bool Matches(const unsigned char* address, const unsigned char (&expected)[N]) {
    return IsReadable(address, N) &&
        std::memcmp(address, expected, N) == 0;
}

bool VerifyBuild() {
    std::uint32_t stamp = 0;
    std::uint32_t size = 0;
    if (!ReadPeIdentity(g.gameBase, stamp, size) ||
        stamp != kExpectedTimeDateStamp ||
        size != kExpectedSizeOfImage) {
        CopyStatus("unsupported Ace7Game.exe build");
        Log(g.status, true);
        return false;
    }
    if (!Matches(g.gameBase + kCopyrightTickRva, kTickPrefix) ||
        !Matches(g.gameBase + kVisualEndRva, kVisualEndBytes) ||
        !Matches(g.gameBase + kLoaderWaitRva, kLoaderWaitBytes)) {
        CopyStatus("native logo-sequence signatures do not match");
        Log(g.status, true);
        return false;
    }
    return true;
}

void ResolvePathsAndConfig() {
    wchar_t modulePath[MAX_PATH * 4]{};
    constexpr DWORD modulePathCount =
        static_cast<DWORD>(sizeof(modulePath) / sizeof(modulePath[0]));
    const DWORD length = GetModuleFileNameW(
        g.self, modulePath, modulePathCount);
    if (length == 0 || length >= modulePathCount) {
        return;
    }
    wchar_t* slash = modulePath + length;
    while (slash > modulePath && slash[-1] != L'\\' && slash[-1] != L'/') {
        --slash;
    }
    *slash = L'\0';

    wchar_t iniPath[MAX_PATH * 4]{};
    wchar_t logPath[MAX_PATH * 4]{};
    lstrcpyW(iniPath, modulePath);
    lstrcatW(iniPath, L"SkipIntro.ini");
    lstrcpyW(logPath, modulePath);
    lstrcatW(logPath, L"SkipIntro.log");

    g.log = CreateFileW(
        logPath, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
        CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);

    skip_intro::Config cfg;
    HANDLE hIni = CreateFileW(
        iniPath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hIni != INVALID_HANDLE_VALUE) {
        std::string text;
        char buf[4096];
        DWORD bytesRead = 0;
        while (ReadFile(hIni, buf, sizeof(buf), &bytesRead, nullptr) && bytesRead > 0) {
            text.append(buf, bytesRead);
            if (text.size() > 64u * 1024u) {
                break;
            }
        }
        CloseHandle(hIni);
        skip_intro::ParseIniText(text, cfg);
    }
    g.enabled        = cfg.skipLogos;
    g.verbose        = cfg.verboseLog;
    g.hasOutdatedIni = cfg.hasOutdatedIni;
    g.outdatedDetail = cfg.outdatedDetail;
}

bool Initialize() {
    if (g.initialized) {
        return g.buildVerified && g.enabled;
    }
    g.initialized = true;
    g.gameBase = reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr));
    ResolvePathsAndConfig();
    Log("SkipIntro v1.1.0 initializing", true);
    if (g.hasOutdatedIni) {
        const std::string warn =
            "WARN: Outdated SkipIntro.ini detected (" + g.outdatedDetail +
            ") — please replace SkipIntro.ini with v1.1.0 (use [General], SkipLogos, VerboseLog).";
        Log(warn.c_str(), true);
    }

    if (!g.enabled) {
        CopyStatus("disabled by SkipIntro.ini");
        Log(g.status, true);
        return false;
    }
    g.buildVerified = VerifyBuild();
    if (!g.buildVerified) {
        g.permanentFailure = true;
        return false;
    }
    CopyStatus("ready; waiting for CopyrightWidget");
    Log(g.status);
    return true;
}

enum class ApplyResult {
    Waiting,
    Applied,
    AlreadyFinished,
    InvalidWidget,
    PermanentFailure
};

ApplyResult Apply(void* rawWidget) {
    if (!Initialize()) {
        return ApplyResult::PermanentFailure;
    }
    if (g.applied) {
        return ApplyResult::AlreadyFinished;
    }
    auto* widget = static_cast<unsigned char*>(rawWidget);
    if (!IsReadable(widget, kCopyrightWidgetSize)) {
        CopyStatus("invalid CopyrightWidget address");
        return ApplyResult::InvalidWidget;
    }

    auto** vtable = *reinterpret_cast<void***>(widget);
    if (!IsReadable(vtable, kVtableCopyrightTick + sizeof(void*)) ||
        vtable[kVtableCopyrightTick / sizeof(void*)] !=
            g.gameBase + kCopyrightTickRva) {
        CopyStatus("widget identity mismatch (CopyrightWidget tick slot)");
        Log(g.status, true);
        g.permanentFailure = true;
        return ApplyResult::PermanentFailure;
    }

    if (widget[kIsFinished] != 0) {
        CopyStatus("native logo sequence already finished");
        return ApplyResult::AlreadyFinished;
    }
    if (widget[kIsActive] == 0) {
        CopyStatus("CopyrightWidget found but not active yet");
        return ApplyResult::Waiting;
    }

    *reinterpret_cast<float*>(widget + kSequenceTimer) =
        *reinterpret_cast<const float*>(widget + kTimerSource);
    *reinterpret_cast<std::uint16_t*>(widget + kEndWaitFlags) = 1u;

    g.applied = true;
    CopyStatus("startup logos advanced to native loader-wait state");
    Log("STARTUP_LOGOS_SKIPPED_NATIVE_WAIT", true);
    return ApplyResult::Applied;
}

// ABI-neutral access to the exact Lua 5.4 forwarding exports in the AC7 UE4SS
// custom build. This is the same constrained pattern used by AC7MultiSP.
struct LuaApi {
    using Top = int(*)(void*);
    using Integer = std::int64_t(*)(void*, int, int*);
    using Boolean = void(*)(void*, int);
    using String = const char*(*)(void*, const char*, std::size_t);

    Top top{};
    Integer integer{};
    Boolean boolean{};
    String string{};
    bool valid{};

    static void* Resolve(
        HMODULE module,
        const char* name,
        const unsigned char* prefix,
        std::size_t prefixLength,
        unsigned char opcode)
    {
        const auto* entry = reinterpret_cast<const unsigned char*>(
            GetProcAddress(module, name));
        if (!entry || !IsReadable(entry, prefixLength + 5) ||
            std::memcmp(entry, prefix, prefixLength) != 0 ||
            entry[prefixLength] != opcode) {
            return nullptr;
        }
        std::int32_t displacement = 0;
        std::memcpy(&displacement, entry + prefixLength + 1, sizeof(displacement));
        const auto* destination = entry + prefixLength + 5 + displacement;

        std::uint32_t stamp = 0;
        std::uint32_t imageSize = 0;
        const auto* base = reinterpret_cast<const unsigned char*>(module);
        if (!ReadPeIdentity(base, stamp, imageSize) ||
            destination < base || destination >= base + imageSize) {
            return nullptr;
        }
        return const_cast<unsigned char*>(destination);
    }

    LuaApi() {
        HMODULE module = GetModuleHandleW(L"UE4SS.dll");
        if (!module) {
            return;
        }
        constexpr unsigned char forward[] = {0x48, 0x8B, 0x09};
        constexpr unsigned char pushBoolean[] =
            {0x48, 0x8B, 0x09, 0x0F, 0xB6, 0xD2};
        constexpr unsigned char getInteger[] = {
            0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10,
            0x57, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0xF1, 0x45, 0x33,
            0xC0, 0x48, 0x8B, 0x09, 0x8B, 0xFA
        };
        top = reinterpret_cast<Top>(Resolve(
            module, "?get_stack_size@Lua@LuaMadeSimple@RC@@QEBAHXZ",
            forward, sizeof(forward), 0xE9));
        integer = reinterpret_cast<Integer>(Resolve(
            module, "?get_integer@Lua@LuaMadeSimple@RC@@QEBA_JH@Z",
            getInteger, sizeof(getInteger), 0xE8));
        boolean = reinterpret_cast<Boolean>(Resolve(
            module, "?set_bool@Lua@LuaMadeSimple@RC@@QEBAX_N@Z",
            pushBoolean, sizeof(pushBoolean), 0xE9));
        string = reinterpret_cast<String>(Resolve(
            module, "?set_string@Lua@LuaMadeSimple@RC@@QEBAXPEBD_K@Z",
            forward, sizeof(forward), 0xE9));
        valid = top && integer && boolean && string;
    }
};

int ReturnStatus(void* luaState, bool value, const char* text) {
    static const LuaApi api;
    if (!api.valid) {
        return 0;
    }
    api.boolean(luaState, value ? 1 : 0);
    api.string(luaState, text, TextLength(text));
    return 2;
}

} // namespace

extern "C" int __cdecl luaopen_SkipIntro(void* luaState) {
    const bool ready = Initialize();
    return ReturnStatus(luaState, ready, g.status);
}

extern "C" int __cdecl lua_SkipIntro_Apply(void* luaState) {
    static const LuaApi api;
    if (!api.valid) {
        return 0;
    }
    if (api.top(luaState) != 1) {
        return ReturnStatus(luaState, false, "expected one CopyrightWidget address");
    }
    int valid = 0;
    const std::int64_t rawAddress = api.integer(luaState, 1, &valid);
    if (!valid || rawAddress == 0) {
        return ReturnStatus(luaState, false, "invalid CopyrightWidget integer address");
    }
    const ApplyResult result = Apply(reinterpret_cast<void*>(
        static_cast<std::uintptr_t>(rawAddress)));
    const bool success =
        result == ApplyResult::Applied || result == ApplyResult::AlreadyFinished;
    return ReturnStatus(luaState, success, g.status);
}

extern "C" int __cdecl lua_SkipIntro_Status(void* luaState) {
    return ReturnStatus(luaState, g.applied, g.status);
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g.self = instance;
        DisableThreadLibraryCalls(instance);
    } else if (reason == DLL_PROCESS_DETACH) {
        if (g.log != INVALID_HANDLE_VALUE) {
            CloseHandle(g.log);
            g.log = INVALID_HANDLE_VALUE;
        }
    }
    return TRUE;
}
