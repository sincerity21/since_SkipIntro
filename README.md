# SkipIntro (`since_SkipIntro`) — Native Startup-Logo Skipper for Ace Combat 7

Self-contained Win64 C++ runtime mod (with thin UE4SS v3 Lua loader) for *Ace Combat 7: Skies Unknown* supporting **any Post-Top Gun build** (May 2022 `TimeDateStamp = 0x625D5729` onward, including the latest November 2022 Steam build: `TimeDateStamp = 0x6362748E`, `SizeOfImage = 0x0441A000`, PDB GUID `BFEE1AE9FC774087834E9CCE6D7D07CA-1`).

**SkipIntro v1.2.0** skips Ace Combat 7's timed startup logo presentation (BNE, BNS / Project ACES, Unreal Engine, CRIWARE / Wwise, and copyright notices) cleanly before Frame 0 renders — with **zero logo flash** and **zero intermediate loading-screen/tip flash** — while preserving AC7's native Main Menu preloader and *Press Any Button* handoff.

- **2 W^X code detours** (`UCopyrightWidget::OnInit` + `ULevelManager::IsPreloading`) with `FF 25` chaining support and `±2 GB` near-trampoline allocation — no movie-file deletion, and no `.pak`, `Engine.ini`, or save-file edits.
- **Hybrid Nov 2022 Fast-Path + Fail-Closed Post-Top Gun Resolver** — instant 0 ms verification on November 2022, SSE2-accelerated AoB + `.pdata` + `.rdata` vtable + operand-offset resolution on earlier Post-Top Gun builds (~5 ms), zero DRM/Steam checks.
- Static CRT (`/MT`), imports **only `KERNEL32.dll`**, and fails closed with `0` hooks installed on any build or signature mismatch.
- **Zero overlap** with `TrueOrdnance`, `UniversalPSM`, `UnifiedTargetMnK`, `RuntimeAudioLoader`, or `VrHmcs`.

---

## Features

| Startup stage | Status |
| --- | --- |
| BNE / BNS-ACES / Unreal / CRIWARE logos & copyright widget | Skipped before Frame 0 via `UCopyrightWidget::OnInit` + `SetPage(7)` |
| Native Main Menu preloading before title | **Preserved** — fixes AC7's 1-frame `IsPreloading` race so `MainMenu` finishes preloading behind black `FadeImage` (no SPW-tip loading screen) |
| *Press Any Button* title screen | **Preserved** (not auto-accepted) |
| Campaign briefings, mission intros, IGCs, replays | Untouched |

- **Zero-dependency INI parser:** Reads `[General]` settings (`SkipLogos`, `VerboseLog`) with UTF-8 BOM and inline comment support, logging a warning if an older v1.0 `SkipIntro.ini` (`[SkipIntro]` / `VerboseLogging`) is detected.
- **Atomic fail-closed verification:** Confirms the host 64-bit PE header (`TimeDateStamp`, `SizeOfImage`), exact `UCopyrightWidget::OnInit` and `ULevelManager::IsPreloading` prologues (or `FF 25` chains), `SetPage` call target, and `Tick` / visual-end / loader-wait signatures before committing either hook.

---

## Requirements

- *Ace Combat 7: Skies Unknown* (any Post-Top Gun build from May 2022 `TimeDateStamp = 0x625D5729` onward, including the latest November 2022 build `0x6362748E` / `SizeOfImage = 0x0441A000`; verified via 64-bit PE header + instruction-signature checks, with zero DRM/Steam checks).
- [Unreal Engine 4 Scripting System (UE4SS)](https://www.nexusmods.com/acecombat7skiesunknown/mods/2474) by **kosnag, glgen & Rythus** (uploaded by **kosnagspb**)

---

## Installation (UE4SS v3)

> **Upgrading from v1.0:** Replace **`SkipIntro.ini`** along with `SkipIntro.dll` and `Scripts\main.lua` (`[SkipIntro]` and `VerboseLogging` were renamed to `[General]` and `VerboseLog` in v1.1.0).

1. Build from source (or extract a release archive) and copy `SkipIntro\` into your game's UE4SS `Mods` folder:
   ```text
   <SteamLibrary>\steamapps\common\ACE COMBAT 7\ue4ss\Mods\SkipIntro\
     enabled.txt
     SkipIntro.dll
     SkipIntro.ini
     Scripts\
       main.lua
   ```
   *(Keep your existing `dwmapi.dll` untouched.)*
2. Launch the game and inspect `ue4ss\Mods\SkipIntro\SkipIntro.log`:
   - Expect `SkipIntro v1.2.0 initializing`, `Installed 2 hooks: CopyrightWidget::OnInit (...) + ULevelManager::IsPreloading (...)`, and `STARTUP_LOGOS_SKIPPED_ON_INIT`.

---

## Configuration (`SkipIntro.ini`)

Restart Ace Combat 7 after editing `SkipIntro.ini`:

```ini
[General]
SkipLogos  = 1  ; Advance BNE / BNS-ACES / Unreal / CRIWARE logos to AC7's native loader wait (0 = vanilla)
VerboseLog = 1  ; Write native initialization and widget-state details to SkipIntro.log
```

### Console Commands (UE4SS Console)

| Command | Description |
| --- | --- |
| `skipintro_status` | Prints whether startup logos were skipped and the current native status string. |

---

## How It Works

AC7 presents its startup logos inside `UCopyrightWidget` in the Boot world rather than through generic Unreal `StartupMovies`. During stock initialization, `UCopyrightWidget::OnInit` binds all 10 child widgets and leaves `FadeImage` transparent (`0.0` opacity) while setting `CopyrightText` visible; `UCopyrightWidget::OnOpen` then queues `MainMenu` into `ULevelPreloader::PendingLevelName` (`+0x80`) while `ULevelPreloader::State` (`+0x9C`) remains `0` (`Idle`) until `ULevelManager::Tick` runs `Preloader::Tick`.

1. `Scripts\main.lua` calls `luaopen_SkipIntro()` once on startup (with no background timers or `LoopAsync` polling) to install two atomic two-phase W^X (`PAGE_READWRITE` → `PAGE_EXECUTE_READ`) detours, plus a single one-shot GameThread fallback check in case the widget already existed before UE4SS loaded.
2. **`UCopyrightWidget::OnInit` detour (`0x00656A30`):** Runs stock `OnInit` to bind all child widgets, rejects any CDO/archetype template (`RF_ClassDefaultObject | RF_ArchetypeObject`), copies `+0x0280` → `+0x04CC` and sets `+0x04C9 = 1` (the exact two fields AC7 writes at `0x0065724D` when the visual sequence finishes naturally), and immediately calls `UCopyrightWidget::SetPage(self, 7)` (`0x00657330`) before `OnInit` returns — collapsing all 8 logo/copyright/warning widgets and painting `FadeImage` solid black `(0, 0, 0, 1)` at `1.0` opacity before Frame 0 renders.
3. **`ULevelManager::IsPreloading` detour (`0x003D8CD0`):** Only called by `UCopyrightWidget::Tick` (`0x006570A6` via `0x003CE550`). Fixes AC7's 1-frame preloader race by reporting busy while `(state == 0 || state == 0xB) && pendingLevel (+0x80) != 0`, keeping `UCopyrightWidget` behind solid-black `FadeImage` until `MainMenu` finishes preloading (`state == 0xB`) so `ULevelManager` transitions straight to `MainTitleWidget` with zero loading-screen/tip flash.

| Target / Verified Site | RVA (Nov 2022) | Bytes | Role |
| --- | --- | --- | --- |
| `UCopyrightWidget::OnInit` | `0x00656A30` | `20` B | **Hooked** (vtable slot `+0x408`, `-0x18` before `Tick`); arms completion state & calls `SetPage(7)` |
| `ULevelManager::IsPreloading` | `0x003D8CD0` | `16` B | **Hooked** (leaf fn, sole caller `UCopyrightWidget::Tick`); holds transition while `pendingLevel (+0x80) != 0` |
| `UCopyrightWidget::NativeTick` | `0x00656FC0` | `9` B | Vtable slot `+0x420` identity & prefix verification |
| `UCopyrightWidget::SetPage` call | `0x00657091` → `0x00657330` | `5` B (`E8`) | Invoked with `page = 7` to collapse all logo/copyright widgets & black out `FadeImage` |
| Loader-wait check & `IsPreloading` call | `0x00657096` / `0x006570A6` | `9` B + `5` B | Confirms `+0x04C9` loader-wait handoff & `0x003CE550` → `0x003D8CD0` chain |
| Visual sequence end assignment | `0x0065724D` | `21` B | Confirms `+0x0280` → `+0x04CC` and `+0x04C9 = 1` layout |

---

## Building from Source

Requires MSVC 14.0 (VS 2015) x64 `cl.exe` and Windows 10 SDK (`10.0.22621.0`). Compiles the Post-Top Gun version-safe DLL (`/DAC7_ENABLE_PORTABLE /O2 /MT /W4 /WX`, zero warnings, static CRT, imports **only `KERNEL32.dll`**), stages `dist\SkipIntro\`, runs the offline test suite (`tests\test_core.cpp`), and reports PE dependencies via `dumpbin.exe` when available:

```bat
build.bat
```

Developers can optionally pass a path to their own locally dumped November 2022 `Ace7Game.exe` memory image (`build.bat <path>`) to run offline PE identity, prologue/signature byte, HDE64 relocation, forced portable-parity, and simulated `FF 25` chain checks.

### Exports (`src/SkipIntro.def`)
- `SkipIntro_Init()` — C entry point; initializes config, build verification, and both detours (returns `1` on success, `0` on refusal/disabled).
- `SkipIntro_Shutdown()` — cleanly uninstalls both detours (chain-safe), frees the trampoline pool, and closes the log handle.
- `SkipIntro_GetStatus()` — returns the latest null-terminated native status string.
- `luaopen_SkipIntro(void*)` — Lua entry point for initialization and hook install.
- `lua_SkipIntro_Apply(void*)` — one-shot fallback to arm a live `CopyrightWidget` pointer and call `SetPage(7)`.
- `lua_SkipIntro_Status(void*)` — returns whether the skip has been applied and the latest status message.

---

## AI Usage & Collaboration

Developed collaboratively by **Fawwaz Shahrom (`sincerity21` / `sincerity2103`)** with **Grok** (initial v1.0 release) and **Antigravity (Google DeepMind)** (v1.1.0 INI standardization, custom C++14 config parser, v1.2.0 Post-Top Gun portable resolver, `UCopyrightWidget::OnInit` + `SetPage(7)` zero-flash hook, `ULevelManager::IsPreloading` preloader-race fix, offline tests, and documentation).

## Credits & Acknowledgments
- **sincerity21 / sincerity2103 (Fawwaz Shahrom)** — Author / Maintainer.
- **Grok** — AI collaborator (initial release).
- **Antigravity (Google DeepMind)** — AI collaborator (v1.1.0–v1.2.0 updates).
- **kosnag, glgen & Rythus** (uploaded by **kosnagspb**) — [Unreal Engine 4 Scripting System (UE4SS)](https://www.nexusmods.com/acecombat7skiesunknown/mods/2474) for Ace Combat 7.
- **RE-UE4SS Contributors** — Upstream [RE-UE4SS](https://github.com/UE4SS-RE/RE-UE4SS) scripting framework.
- **Gametism** — [No-Intro (Skip Startup - Splash Screens)](https://www.nexusmods.com/acecombat7skiesunknown/mods/3411) (alternative intro-skip mod).

## Disclaimer & License

This is an unofficial, fan-made community mod containing **no game assets, executables, memory dumps, or decryption keys**. *Ace Combat 7: Skies Unknown* is a trademark of Bandai Namco Entertainment Inc. / Project Aces.

Licensed under the [MIT + No Capture License (MITNC-1.1)](LICENSE) (`LicenseRef-MITNC-1.1`, [the-shop/mitnc](https://github.com/the-shop/mitnc)).
