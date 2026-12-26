# SkipIntro (`since_SkipIntro`) — Native Startup-Logo Skipper for Ace Combat 7

Self-contained Win64 C++ runtime mod (with thin UE4SS v3 Lua shim) for *Ace Combat 7: Skies Unknown* (November 2022 build: `TimeDateStamp = 0x6362748E`, `SizeOfImage = 0x0441A000`, PDB GUID `BFEE1AE9FC774087834E9CCE6D7D07CA-1`).

**SkipIntro v1.1.0** skips Ace Combat 7's timed startup logo presentation (BNE, BNS / Project ACES, Unreal Engine, CRIWARE / Wwise, and copyright notices) so you reach the title screen faster while preserving AC7's native loading wait and *Press Any Button* handoff.

- **0 code detours** — no executable patching, no movie-file deletion, and no `.pak`, `Engine.ini`, or save-file edits.
- Static CRT (`/MT`), imports **only `KERNEL32.dll`**, and fails closed on any build or signature mismatch.
- **Zero overlap** with `TrueOrdnance`, `UniversalPSM`, `UnifiedTargetMnK`, `RuntimeAudioLoader`, or `VrHmcs`.

---

## Features

| Startup stage | Status |
| --- | --- |
| BNE / BNS-ACES / Unreal / CRIWARE logos & copyright widget | Skipped by advancing `UCopyrightWidget` to its native completion state |
| Native startup loading before title | **Preserved** — AC7 continues its own loader wait cleanly |
| *Press Any Button* title screen | **Preserved** (not auto-accepted) |
| Campaign briefings, mission intros, IGCs, replays | Untouched |

- **Zero-dependency INI parser:** Reads `[General]` settings (`SkipLogos`, `VerboseLog`) with UTF-8 BOM and inline comment support, logging a warning if an older v1.0 `SkipIntro.ini` (`[SkipIntro]` / `VerboseLogging`) is detected.
- **Clean verification before write:** Confirms the host 64-bit PE header (`TimeDateStamp`, `SizeOfImage`), three native `UCopyrightWidget` instruction signatures, and the live widget's native tick vtable slot before writing.

---

## Requirements

- *Ace Combat 7: Skies Unknown* (latest November 2022 build: `TimeDateStamp = 0x6362748E`, `SizeOfImage = 0x0441A000`; verified via 64-bit PE header + instruction-signature checks, with zero DRM/Steam checks).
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
   - Expect `SkipIntro v1.1.0 initializing` followed by `STARTUP_LOGOS_SKIPPED_NATIVE_WAIT`.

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

AC7 presents its startup logos inside `UCopyrightWidget` in the Boot world rather than through generic Unreal `StartupMovies`:

1. `Scripts\main.lua` polls `UIManagerActor::MenuWidgetArray` every `50 ms` on the game thread until the live, visible `CopyrightWidget` is active, then passes its address to `lua_SkipIntro_Apply`.
2. `SkipIntro.dll` verifies the PE header, three native signatures, and the widget's vtable tick slot (`+0x0420`), then applies the exact two field updates AC7 itself performs at `0x0065724D` when the visual sequence finishes naturally: copies `+0x0280` → `+0x04CC` and sets `+0x04C9 = 1`.
3. AC7's native branch at `0x00657096` takes over from there, finishing startup loading and transitioning cleanly to `MainTitleWidget`.

| Verified Site | RVA | Bytes | Role |
| --- | --- | --- | --- |
| `UCopyrightWidget::NativeTick` | `0x00656FC0` | `9` B | Vtable slot `+0x0420` identity & prefix verification |
| Visual sequence end assignment | `0x0065724D` | `21` B | Confirms `+0x0280` → `+0x04CC` and `+0x04C9 = 1` layout |
| Loader-wait check branch | `0x00657096` | `9` B | Confirms native loader-wait handoff at `+0x04C9` |

---

## Building from Source

Requires MSVC 14.0 (VS 2015) x64 `cl.exe` and Windows 10 SDK (`10.0.22621.0`). Compiles with `/O2 /MT /W4 /WX` (zero warnings, static CRT, imports **only `KERNEL32.dll`**), stages `dist\SkipIntro\`, runs the offline test suite (`tests\test_core.cpp`), and reports PE dependencies via `dumpbin.exe` when available:

```bat
build.bat
```

*(Developers can optionally pass a path to their own locally dumped November 2022 `Ace7Game.exe` memory image — `build.bat <path>` — to also run offline PE identity and signature byte checks.)*

### Exports (`src/SkipIntro.def`)
- `luaopen_SkipIntro(void*)` — initializes config and build verification.
- `lua_SkipIntro_Apply(void*)` — validates the live `CopyrightWidget` pointer and advances it to the native loader-wait state.
- `lua_SkipIntro_Status(void*)` — returns whether the skip has been applied and the latest status message.

---

## AI Usage & Collaboration

Developed collaboratively by **Fawwaz Shahrom (`sincerity21` / `sincerity2103`)** with **Grok** (initial v1.0 release) and **Antigravity (Google DeepMind)** (v1.1.0 INI standardization, custom C++14 config parser, offline tests, and documentation).

## Credits & Acknowledgments
- **sincerity21 / sincerity2103 (Fawwaz Shahrom)** — Author / Maintainer.
- **Grok** — AI collaborator (initial release).
- **Antigravity (Google DeepMind)** — AI collaborator (v1.1.0 updates).
- **kosnag, glgen & Rythus** (uploaded by **kosnagspb**) — [Unreal Engine 4 Scripting System (UE4SS)](https://www.nexusmods.com/acecombat7skiesunknown/mods/2474) for Ace Combat 7.
- **RE-UE4SS Contributors** — Upstream [RE-UE4SS](https://github.com/UE4SS-RE/RE-UE4SS) scripting framework.
- **Gametism** — [No-Intro (Skip Startup - Splash Screens)](https://www.nexusmods.com/acecombat7skiesunknown/mods/3411) (alternative intro-skip mod).

## Disclaimer & License

This is an unofficial, fan-made community mod containing **no game assets, executables, memory dumps, or decryption keys**. *Ace Combat 7: Skies Unknown* is a trademark of Bandai Namco Entertainment Inc. / Project Aces.

Licensed under the [MIT License](LICENSE).
