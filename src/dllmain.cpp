// SkipIntro v1.2.0 by sincerity2103
//
// Zero-flash, zero-loading-screen startup-logo skip for Ace Combat 7: Skies Unknown.
// Installs 2 W^X detours (FF 25 chain-safe):
//   1. UCopyrightWidget::OnInit — immediately after stock OnInit binds all child
//      widgets (before OnOpen, Tick, or Frame 0), arms AC7's native loader-wait
//      completion flags and calls UCopyrightWidget::SetPage(self, 7) to collapse
//      all 8 logo/copyright/warning widgets and paint FadeImage solid black.
//   2. ULevelManager::IsPreloading — fixes AC7's 1-frame preloader race where
//      OnOpen queues MainMenu into preloader->pendingLevel (+0x80) while state
//      (+0x9C) is still 0 (Idle) until ULevelManager::Tick runs Preloader::Tick,
//      preventing Tick Frame 0 from launching synchronous OpenLevel and flashing
//      AC7's SPW-tip loading screen.
//
// No movie files, .pak files, Engine.ini, or save data are modified.
// Static CRT (/MT); release import surface is strictly KERNEL32.dll only.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

#include "config.h"
#include "portable/pe_sections.h"
#include "portable/trampoline_v2.h"
#include "skip_apply.h"
#ifdef AC7_ENABLE_PORTABLE
#include "skip_resolver.h"
#endif

namespace {

constexpr std::uintptr_t kCopyrightOnInitRva          = 0x00656A30u;
constexpr std::uintptr_t kCopyrightTickRva            = 0x00656FC0u;
constexpr std::uintptr_t kVisualEndRva                = 0x0065724Du;
constexpr std::uintptr_t kLoaderWaitRva               = 0x00657096u;
constexpr std::uintptr_t kCopyrightSetPageRva         = 0x00657330u;
constexpr std::uintptr_t kGameInstanceIsPreloadingRva = 0x003CE550u;
constexpr std::uintptr_t kLevelMgrIsPreloadingRva     = 0x003D8CD0u;

constexpr std::size_t kVtableCopyrightTick = 0x0420u;
constexpr std::size_t kTimerSource         = 0x0280u;
constexpr std::size_t kIsActive            = 0x03B0u;
constexpr std::size_t kIsFinished          = 0x03C5u;
constexpr std::size_t kEndWaitFlags        = 0x04C9u;
constexpr std::size_t kSequenceTimer       = 0x04CCu;
constexpr std::size_t kPreloaderPtrOff     = 0x0038u;
constexpr std::size_t kPreloaderStateOff   = 0x009Cu;
constexpr std::size_t kPreloaderPendingOff = 0x0080u;
constexpr std::size_t kCopyrightWidgetSize = 0x0540u;

constexpr std::uint32_t kExpectedTimeDateStamp = 0x6362748Eu;
constexpr std::uint32_t kExpectedSizeOfImage   = 0x0441A000u;

// Exact 20-byte instruction-aligned prologue of UCopyrightWidget::OnInit (0x00656A30):
//   48 89 5C 24 10        mov [rsp+0x10], rbx
//   57                    push rdi
//   48 83 EC 20           sub rsp, 0x20
//   48 8B D9              mov rbx, rcx
//   C6 81 2C 04 00 00 01  mov byte ptr [rcx+0x42C], 1
constexpr std::uint8_t kOnInitPrologue[20] = {
    0x48u, 0x89u, 0x5Cu, 0x24u, 0x10u,
    0x57u,
    0x48u, 0x83u, 0xECu, 0x20u,
    0x48u, 0x8Bu, 0xD9u,
    0xC6u, 0x81u, 0x2Cu, 0x04u, 0x00u, 0x00u, 0x01u
};

// Exact 16-byte instruction-aligned prologue of ULevelManager::IsPreloading (0x003D8CD0):
//   33 D2                 xor edx, edx
//   8B C2                 mov eax, edx
//   48 89 54 24 08        mov [rsp+8], rdx
//   48 39 91 B0 00 00 00  cmp [rcx+0xB0], rdx
constexpr std::uint8_t kIsPreloadingPrologue[16] = {
    0x33u, 0xD2u,
    0x8Bu, 0xC2u,
    0x48u, 0x89u, 0x54u, 0x24u, 0x08u,
    0x48u, 0x39u, 0x91u, 0xB0u, 0x00u, 0x00u, 0x00u
};

constexpr unsigned char kIsPreloadingStateBytes[] = {
    0x48, 0x8B, 0x41, 0x38,
    0x44, 0x8B, 0x80, 0x9C, 0x00, 0x00, 0x00
};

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

using FnCopyrightOnInit  = void(__fastcall*)(void* self);
using FnCopyrightSetPage = void(__fastcall*)(void* self, std::uint8_t page);
using FnIsPreloading     = std::uint8_t(__fastcall*)(void* levelManager);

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
    bool usingPortableFallback{};
    std::atomic<bool> applied{false};
    std::atomic<bool> preloaderRaceHeld{false};
    bool permanentFailure{};

    std::uintptr_t onInitRva{kCopyrightOnInitRva};
    std::uintptr_t tickRva{kCopyrightTickRva};
    std::uintptr_t setPageRva{kCopyrightSetPageRva};
    std::uintptr_t isPreloadingRva{kLevelMgrIsPreloadingRva};
    std::size_t timerSourceOff{kTimerSource};
    std::size_t isActiveOff{kIsActive};
    std::size_t isFinishedOff{kIsFinished};
    std::size_t endWaitFlagsOff{kEndWaitFlags};
    std::size_t sequenceTimerOff{kSequenceTimer};
    std::size_t preloaderPtrOff{kPreloaderPtrOff};
    std::size_t preloaderStateOff{kPreloaderStateOff};
    std::size_t preloaderPendingOff{kPreloaderPendingOff};
    std::size_t minWidgetSize{kCopyrightWidgetSize};

    ac7p::NearTrampolinePool trampolinePool;
    ac7p::PortableDetour     onInitDetour;
    ac7p::PortableDetour     isPreloadingDetour;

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
    return ac7p::IsCommittedReadable(address, length);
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

bool VerifyRel32Branch(std::uintptr_t siteRva, unsigned char expectedOpcode, std::uintptr_t expectedTargetRva) {
    const unsigned char* site = g.gameBase + siteRva;
    if (!IsReadable(site, 5u) || site[0] != expectedOpcode) {
        return false;
    }
    std::int32_t disp = 0;
    std::memcpy(&disp, site + 1, sizeof(disp));
    const std::int64_t targetRva = static_cast<std::int64_t>(siteRva) + 5LL + static_cast<std::int64_t>(disp);
    return targetRva == static_cast<std::int64_t>(expectedTargetRva);
}

bool VerifyBuild() {
    std::uint32_t stamp = 0;
    std::uint32_t size = 0;
    if (ReadPeIdentity(g.gameBase, stamp, size) &&
        stamp == kExpectedTimeDateStamp &&
        size == kExpectedSizeOfImage)
    {
        if (!Matches(g.gameBase + kCopyrightTickRva, kTickPrefix) ||
            !Matches(g.gameBase + kVisualEndRva, kVisualEndBytes) ||
            !Matches(g.gameBase + kLoaderWaitRva, kLoaderWaitBytes) ||
            !VerifyRel32Branch(kLoaderWaitRva - 5u, 0xE8u, kCopyrightSetPageRva) ||
            !VerifyRel32Branch(kLoaderWaitRva + 16u, 0xE8u, kGameInstanceIsPreloadingRva) ||
            !VerifyRel32Branch(kGameInstanceIsPreloadingRva + 7u, 0xE9u, kLevelMgrIsPreloadingRva) ||
            !Matches(g.gameBase + kLevelMgrIsPreloadingRva + 0x1Cu, kIsPreloadingStateBytes))
        {
            CopyStatus("native logo-sequence signatures do not match");
            Log(g.status, true);
            return false;
        }
        g.usingPortableFallback = false;
        g.onInitRva             = kCopyrightOnInitRva;
        g.tickRva               = kCopyrightTickRva;
        g.setPageRva            = kCopyrightSetPageRva;
        g.isPreloadingRva       = kLevelMgrIsPreloadingRva;
        g.timerSourceOff        = kTimerSource;
        g.isActiveOff           = kIsActive;
        g.isFinishedOff         = kIsFinished;
        g.endWaitFlagsOff       = kEndWaitFlags;
        g.sequenceTimerOff      = kSequenceTimer;
        g.preloaderPtrOff       = kPreloaderPtrOff;
        g.preloaderStateOff     = kPreloaderStateOff;
        g.preloaderPendingOff   = kPreloaderPendingOff;
        g.minWidgetSize         = kCopyrightWidgetSize;
        Log("Verified Ace7Game.exe Nov 2022 fast-path (TimeDateStamp=0x6362748E, SizeOfImage=0x0441A000)", true);
        return true;
    }

#ifdef AC7_ENABLE_PORTABLE
    ac7p::PeImageInfo pe;
    if (!ac7p::ParsePeImage(g.gameBase, 0, pe)) {
        CopyStatus("unsupported host executable (invalid 64-bit PE)");
        Log(g.status, true);
        return false;
    }
    const skip_intro::ResolvedLayout resolved = skip_intro::ResolvePortableLayout(pe);
    if (!resolved.valid) {
        char msg[160]{};
        std::snprintf(msg, sizeof(msg), "portable resolver refused (%s)",
            resolved.failReason ? resolved.failReason : "unknown");
        CopyStatus(msg);
        Log(g.status, true);
        return false;
    }
    g.usingPortableFallback = true;
    g.onInitRva             = resolved.copyrightOnInitRva;
    g.tickRva               = resolved.copyrightTickRva;
    g.setPageRva            = resolved.copyrightSetPageRva;
    g.isPreloadingRva       = resolved.isPreloadingRva;
    g.timerSourceOff        = resolved.timerSourceOff;
    g.isActiveOff           = resolved.isActiveOff;
    g.isFinishedOff         = resolved.isFinishedOff;
    g.endWaitFlagsOff       = resolved.endWaitFlagsOff;
    g.sequenceTimerOff      = resolved.sequenceTimerOff;
    g.preloaderPtrOff       = resolved.preloaderPtrOff;
    g.preloaderStateOff     = resolved.preloaderStateOff;
    g.preloaderPendingOff   = resolved.preloaderPendingOff;
    g.minWidgetSize         = resolved.minWidgetSize;
    char msg[320]{};
    std::snprintf(
        msg, sizeof(msg),
        "Portable resolver matched Ace7Game.exe (TDS=0x%08X Size=0x%08X): OnInit=0x%08X Tick=0x%08X SetPage=0x%08X IsPreloading=0x%08X plOffs=(0x%X,0x%X,0x%X)",
        static_cast<unsigned>(pe.timeDateStamp),
        static_cast<unsigned>(pe.sizeOfImage),
        static_cast<unsigned>(resolved.copyrightOnInitRva),
        static_cast<unsigned>(resolved.copyrightTickRva),
        static_cast<unsigned>(resolved.copyrightSetPageRva),
        static_cast<unsigned>(resolved.isPreloadingRva),
        static_cast<unsigned>(resolved.preloaderPtrOff),
        static_cast<unsigned>(resolved.preloaderStateOff),
        static_cast<unsigned>(resolved.preloaderPendingOff));
    Log(msg, true);
    return true;
#else
    CopyStatus("unsupported Ace7Game.exe build");
    Log(g.status, true);
    return false;
#endif
}

void __fastcall Detour_CopyrightOnInit(void* self) {
    const FnCopyrightOnInit orig = g.onInitDetour.Original<FnCopyrightOnInit>();
    if (orig) {
        orig(self);
    }

    if (!g.enabled || g.applied.load(std::memory_order_acquire) || !self) {
        return;
    }

    auto* widget = static_cast<unsigned char*>(self);
    if (!IsReadable(widget, g.minWidgetSize)) {
        return;
    }

    const skip_intro::WidgetApplyStatus st = skip_intro::ApplyCopyrightSkipFields(
        widget, g.timerSourceOff, g.isFinishedOff, g.endWaitFlagsOff, g.sequenceTimerOff);
    if (st == skip_intro::WidgetApplyStatus::Applied) {
        if (g.setPageRva != 0u) {
            const FnCopyrightSetPage setPage =
                reinterpret_cast<FnCopyrightSetPage>(g.gameBase + g.setPageRva);
            setPage(self, 7u);
        }
        g.applied.store(true, std::memory_order_release);
        CopyStatus("startup logos skipped on CopyrightWidget::OnInit");
        Log("STARTUP_LOGOS_SKIPPED_ON_INIT", true);
    } else if (st == skip_intro::WidgetApplyStatus::AlreadyArmed) {
        g.applied.store(true, std::memory_order_release);
        CopyStatus("startup logos already armed for native loader-wait state");
    }
}

std::uint8_t __fastcall Detour_IsPreloading(void* levelManager) {
    const FnIsPreloading orig = g.isPreloadingDetour.Original<FnIsPreloading>();
    const std::uint8_t busy = orig ? orig(levelManager) : 0u;
    if (busy != 0u || !g.enabled || !levelManager) {
        return busy;
    }

    // Fix AC7's 1-frame preloader race: OnOpen queues MainMenu into
    // preloader->pendingLevel (+0x80) while preloader->state (+0x9C) is still
    // 0 (Idle) or 0xB (Complete) until ULevelManager::Tick runs Preloader::Tick.
    // Treating that pending request as busy keeps CopyrightWidget on solid-black
    // FadeImage until MainMenu finishes preloading, skipping the SPW-tip loading screen.
    const auto* lm = static_cast<const unsigned char*>(levelManager);
    if (!IsReadable(lm + g.preloaderPtrOff, sizeof(void*))) {
        return 0u;
    }
    const unsigned char* preloader = nullptr;
    std::memcpy(&preloader, lm + g.preloaderPtrOff, sizeof(preloader));
    const std::size_t reqSize =
        (g.preloaderStateOff + 4u > g.preloaderPendingOff + 8u)
            ? (g.preloaderStateOff + 4u)
            : (g.preloaderPendingOff + 8u);
    if (!preloader || !IsReadable(preloader, reqSize)) {
        return 0u;
    }
    std::uint32_t state = 0u;
    std::uint64_t pendingLevel = 0u;
    std::memcpy(&state, preloader + g.preloaderStateOff, sizeof(state));
    std::memcpy(&pendingLevel, preloader + g.preloaderPendingOff, sizeof(pendingLevel));
    if ((state == 0u || state == 0xBu) && pendingLevel != 0u) {
        if (!g.preloaderRaceHeld.exchange(true, std::memory_order_acq_rel)) {
            char msg[128]{};
            std::snprintf(
                msg, sizeof(msg),
                "PRELOADER_RACE_HELD (state=%u, waiting for MainMenu preload before transition)",
                static_cast<unsigned>(state));
            Log(msg, true);
        }
        return 1u;
    }
    return 0u;
}

bool InstallHooks() {
    if (g.onInitDetour.IsInstalled() && g.isPreloadingDetour.IsInstalled()) {
        return true;
    }
    if (!g.trampolinePool.InitNear(g.gameBase, 4u)) {
        CopyStatus("failed allocating near-trampoline pool");
        Log(g.status, true);
        return false;
    }

    std::uint8_t* onInitTarget       = g.gameBase + g.onInitRva;
    std::uint8_t* isPreloadingTarget = g.gameBase + g.isPreloadingRva;
    bool prepOnInit = false;
    bool prepIsPreloading = false;

    if (!g.usingPortableFallback) {
        prepOnInit = g.onInitDetour.PrepareVerified(
            g.trampolinePool,
            onInitTarget,
            reinterpret_cast<void*>(&Detour_CopyrightOnInit),
            kOnInitPrologue,
            sizeof(kOnInitPrologue),
            true);
        if (prepOnInit) {
            prepIsPreloading = g.isPreloadingDetour.PrepareVerified(
                g.trampolinePool,
                isPreloadingTarget,
                reinterpret_cast<void*>(&Detour_IsPreloading),
                kIsPreloadingPrologue,
                sizeof(kIsPreloadingPrologue),
                true);
        }
    } else {
        prepOnInit = g.onInitDetour.PrepareDynamic(
            g.trampolinePool,
            onInitTarget,
            reinterpret_cast<void*>(&Detour_CopyrightOnInit),
            true,
            false);
        if (prepOnInit) {
            prepIsPreloading = g.isPreloadingDetour.PrepareDynamic(
                g.trampolinePool,
                isPreloadingTarget,
                reinterpret_cast<void*>(&Detour_IsPreloading),
                true,
                false);
        }
    }

    if (!prepOnInit || !prepIsPreloading) {
        g.isPreloadingDetour.DiscardPrepared();
        g.onInitDetour.DiscardPrepared();
        g.trampolinePool.Destroy();
        CopyStatus(!prepOnInit
            ? "CopyrightWidget::OnInit prologue verification failed (0 hooks installed)"
            : "ULevelManager::IsPreloading prologue verification failed (0 hooks installed)");
        Log(g.status, true);
        return false;
    }

    if (!g.trampolinePool.LockReadExec()) {
        g.isPreloadingDetour.DiscardPrepared();
        g.onInitDetour.DiscardPrepared();
        g.trampolinePool.Destroy();
        CopyStatus("failed locking trampoline pool PAGE_EXECUTE_READ");
        Log(g.status, true);
        return false;
    }

    if (!g.onInitDetour.Commit()) {
        g.isPreloadingDetour.DiscardPrepared();
        g.onInitDetour.DiscardPrepared();
        g.trampolinePool.Destroy();
        CopyStatus("failed committing CopyrightWidget::OnInit detour");
        Log(g.status, true);
        return false;
    }

    if (!g.isPreloadingDetour.Commit()) {
        g.onInitDetour.Uninstall();
        g.isPreloadingDetour.DiscardPrepared();
        g.trampolinePool.Destroy();
        CopyStatus("failed committing ULevelManager::IsPreloading detour (rolled back)");
        Log(g.status, true);
        return false;
    }

    char msg[240]{};
    std::snprintf(
        msg, sizeof(msg),
        "Installed 2 hooks: CopyrightWidget::OnInit (0x%08X, %s, %uB, SetPage=0x%08X) + ULevelManager::IsPreloading (0x%08X, %s, %uB)",
        static_cast<unsigned>(g.onInitRva),
        g.onInitDetour.ModeString(),
        static_cast<unsigned>(g.onInitDetour.StolenLen()),
        static_cast<unsigned>(g.setPageRva),
        static_cast<unsigned>(g.isPreloadingRva),
        g.isPreloadingDetour.ModeString(),
        static_cast<unsigned>(g.isPreloadingDetour.StolenLen()));
    Log(msg, true);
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
        return g.buildVerified && g.enabled &&
               g.onInitDetour.IsInstalled() && g.isPreloadingDetour.IsInstalled();
    }
    g.initialized = true;
    g.gameBase = reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr));
    ResolvePathsAndConfig();
    Log("SkipIntro v1.2.0 initializing", true);
    if (g.hasOutdatedIni) {
        const std::string warn =
            "WARN: Outdated SkipIntro.ini detected (" + g.outdatedDetail +
            ") — please replace SkipIntro.ini with v1.2.0 (use [General], SkipLogos, VerboseLog).";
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
    if (!InstallHooks()) {
        g.permanentFailure = true;
        return false;
    }
    CopyStatus("ready (OnInit + IsPreloading hooks active)");
    Log(g.status);
    return true;
}

void Shutdown() {
    bool canDestroyPool = true;
    if (g.isPreloadingDetour.IsInstalled()) {
        std::uint64_t currentDest = 0u;
        const bool stillHead =
            g.gameBase != nullptr &&
            ac7p::TryReadAbsJump(g.gameBase + g.isPreloadingRva, &currentDest) &&
            currentDest == reinterpret_cast<std::uint64_t>(&Detour_IsPreloading);
        g.isPreloadingDetour.Uninstall();
        if (!stillHead) {
            canDestroyPool = false;
        }
    }
    if (g.onInitDetour.IsInstalled()) {
        std::uint64_t currentDest = 0u;
        const bool stillHead =
            g.gameBase != nullptr &&
            ac7p::TryReadAbsJump(g.gameBase + g.onInitRva, &currentDest) &&
            currentDest == reinterpret_cast<std::uint64_t>(&Detour_CopyrightOnInit);
        g.onInitDetour.Uninstall();
        if (!stillHead) {
            canDestroyPool = false;
        }
    }
    if (canDestroyPool) {
        g.trampolinePool.Destroy();
    } else {
        Log("Skipped trampoline pool free (downstream FF 25 chain present)", true);
    }
    if (g.log != INVALID_HANDLE_VALUE) {
        CloseHandle(g.log);
        g.log = INVALID_HANDLE_VALUE;
    }
    g.initialized      = false;
    g.buildVerified    = false;
    g.permanentFailure = false;
    g.applied.store(false, std::memory_order_release);
    g.preloaderRaceHeld.store(false, std::memory_order_release);
    CopyStatus("shut down");
}

enum class ApplyResult {
    Waiting,
    Applied,
    AlreadyFinished,
    SkippedTemplate,
    InvalidWidget,
    PermanentFailure
};

// One-shot GameThread fallback in case CopyrightWidget::OnInit already ran
// before SkipIntro.dll was loaded.
ApplyResult Apply(void* rawWidget) {
    if (!Initialize()) {
        return ApplyResult::PermanentFailure;
    }
    if (g.applied.load(std::memory_order_acquire)) {
        return ApplyResult::AlreadyFinished;
    }
    auto* widget = static_cast<unsigned char*>(rawWidget);
    if (!IsReadable(widget, g.minWidgetSize)) {
        CopyStatus("invalid CopyrightWidget address");
        return ApplyResult::InvalidWidget;
    }

    // Reject CDO / archetype templates before writing any fields (non-fatal).
    std::uint32_t objectFlags = 0u;
    std::memcpy(&objectFlags, widget + skip_intro::kUObjectFlagsOffset, sizeof(objectFlags));
    if ((objectFlags & skip_intro::kTemplateObjectFlags) != 0u) {
        CopyStatus("skipped CopyrightWidget CDO/archetype template");
        return ApplyResult::SkippedTemplate;
    }

    auto** vtable = *reinterpret_cast<void***>(widget);
    bool tickMatched =
        IsReadable(vtable, kVtableCopyrightTick + sizeof(void*)) &&
        vtable[kVtableCopyrightTick / sizeof(void*)] == g.gameBase + g.tickRva;
    if (!tickMatched && g.usingPortableFallback && IsReadable(vtable, 0x0580u)) {
        for (std::size_t slotOff = 0x0300u; slotOff + sizeof(void*) <= 0x0580u; slotOff += sizeof(void*)) {
            if (vtable[slotOff / sizeof(void*)] == g.gameBase + g.tickRva) {
                tickMatched = true;
                break;
            }
        }
    }
    if (!tickMatched) {
        CopyStatus("widget identity mismatch (CopyrightWidget tick slot)");
        Log(g.status, true);
        g.permanentFailure = true;
        return ApplyResult::PermanentFailure;
    }

    const skip_intro::WidgetApplyStatus status = skip_intro::ApplyCopyrightSkipFields(
        widget, g.timerSourceOff, g.isFinishedOff, g.endWaitFlagsOff, g.sequenceTimerOff);
    if (status == skip_intro::WidgetApplyStatus::SkippedTemplate) {
        CopyStatus("skipped CopyrightWidget CDO/archetype template");
        return ApplyResult::SkippedTemplate;
    }
    if (status == skip_intro::WidgetApplyStatus::AlreadyFinished) {
        CopyStatus("native logo sequence already finished");
        return ApplyResult::AlreadyFinished;
    }
    if (status == skip_intro::WidgetApplyStatus::AlreadyArmed) {
        g.applied.store(true, std::memory_order_release);
        CopyStatus("startup logos already armed for native loader-wait state");
        return ApplyResult::AlreadyFinished;
    }

    if (g.setPageRva != 0u) {
        const FnCopyrightSetPage setPage =
            reinterpret_cast<FnCopyrightSetPage>(g.gameBase + g.setPageRva);
        setPage(widget, 7u);
    }
    g.applied.store(true, std::memory_order_release);
    CopyStatus("startup logos advanced to native loader-wait state (fallback)");
    Log("STARTUP_LOGOS_SKIPPED_FALLBACK", true);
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

extern "C" int __cdecl SkipIntro_Init() {
    return Initialize() ? 1 : 0;
}

extern "C" void __cdecl SkipIntro_Shutdown() {
    Shutdown();
}

extern "C" const char* __cdecl SkipIntro_GetStatus() {
    return g.status;
}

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
    return ReturnStatus(luaState, g.applied.load(std::memory_order_acquire), g.status);
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID reserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        g.self = instance;
        DisableThreadLibraryCalls(instance);
    } else if (reason == DLL_PROCESS_DETACH) {
        if (reserved == nullptr) {
            Shutdown();
        } else if (g.log != INVALID_HANDLE_VALUE) {
            CloseHandle(g.log);
            g.log = INVALID_HANDLE_VALUE;
        }
    }
    return TRUE;
}
