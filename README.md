# SkipIntro (`since_SkipIntro`)

Hybrid UE4SS v3 Lua/native startup-logo skipper for **Ace Combat 7: Skies Unknown**, by **sincerity2103**.

This first candidate skips AC7's timed startup logo presentation while preserving the game's own loading and handoff logic. It does **not** delete or replace cooked assets, movie files, configuration files, or save data.

## What it skips

| Startup stage | Status |
|---|---|
| BNE logo | Skipped by advancing the native logo sequence |
| BNS / Project ACES logo | Skipped by advancing the native logo sequence |
| Unreal Engine logo | Skipped by advancing the native logo sequence |
| CRIWARE / Wwise logo | Skipped by advancing the native logo sequence |
| Copyright / warning presentation in the same widget | Expected to be skipped with the sequence; needs in-game confirmation |
| Loading needed before title | **Not bypassed**; AC7 continues its native loader wait |
| “Press any button” title screen | **Not skipped in v1.1.0** |
| Campaign briefings, mission intros, IGCs, replays | Not affected |

## Why this mechanism

AC7's launch path is not simply a list of generic Unreal `StartupMovies`.

Confirmed from the workspace:

- `EMenuIDs` explicitly contains `Boot = 1`, `Copyright = 2`, and `MainTitle = 3`.
- The startup world contains `/Game/UI/Menu/Boot/Boot`, `/Game/UI/Menu/Boot/COPYRIGHT`, a live `Copyright_C_0`, and then `MainTitle_C_0`.
- `UCopyrightWidget` owns `UmgBNEImage`, `UmgBNSImage`, `UmgUEImage`, `UmgCRIWareImage`, copyright/warning controls, and the loading icon.
- Its native tick is at confirmed RVA `0x00656FC0`.
- The stock “visual sequence ended” assignment at `0x0065724D` copies the timer at widget `+0x280` to `+0x4CC` and writes the end/wait state at `+0x4C9`.
- The following native branch at `0x00657096` checks that wait state before continuing. This means the loader and normal transition remain in charge.
- `UMoviePlayerSettings` and CRI settings expose `StartupMovies`, but nothing found proves `-NoMovies`, `bMoviesAreSkippable`, or clearing those arrays skips these widget-driven logos.

The mod therefore uses:

1. A small Lua shim to wait for the active `CopyrightWidget` on the UE game thread.
2. A KERNEL32-only native DLL to verify the exact AC7 build, three known instruction signatures, and the widget's native tick vtable slot.
3. The same two field updates used by AC7 when the visual sequence ends naturally.

There is no code detour and no permanent executable patch. The DLL writes only the live startup widget once.

## Evidence sources

No RVAs were guessed. The implementation is based on:

- `..\AC7MultiSP\src\quick_mission.hpp` — existing validated `dualsp_startup_logos_v1` implementation and exact signatures.
- `..\AC7MultiSP\docs\engineering\quick-mission-launch.md` — documented Boot-world/logo analysis and candidate-test boundary.
- `..\ac7-surface-map\out\ue4ss_dumps\20261121-020320\ue4ss\CXXHeaderDump\Nimbus.hpp` — `UCopyrightWidget`, `UBootWidget`, `UMainTitleWidget`, and `UMenuSequenceManager` layouts.
- `..\ac7-surface-map\out\ue4ss_dumps\20261121-020320\ue4ss\CXXHeaderDump\Nimbus_enums.hpp` — boot/title menu IDs and sequence groups.
- `..\ac7-surface-map\out\ue4ss_dumps\20261121-020320\ue4ss\CXXHeaderDump\MoviePlayer.hpp` and `CriWareRuntime.hpp` — generic startup-movie settings.
- `..\ac7-surface-map\tools\Ac7HangarTraceProbe\widgets_output.tsv` — observed Boot/Copyright at startup and `MainTitle_C_0` later.

The AC7 UE4SS skill references `ac7-knowledge\INDEX.md`, but that path is not present in the current workspace. No replacement claims were inferred from the missing index.

## Supported build

The DLL currently accepts only the confirmed Steam executable identity used by sibling `since_*` mods:

- PE timestamp: `0x6362748E`
- `SizeOfImage`: `0x0441A000`
- Steam build date used by sibling documentation: `2022-11-02T13:45:50Z`

It also verifies the native bytes at all three logo-sequence RVAs. On a mismatch, it fails closed and leaves the stock startup flow untouched.

## Installation

Requires the [UE4SS custom build for Ace Combat 7 (Nexus Mods #2474)](https://www.nexusmods.com/acecombat7skiesunknown/mods/2474).

Build the project, then copy:

```text
dist\SkipIntro\
```

to:

```text
<ACE COMBAT 7>\ue4ss\Mods\SkipIntro\
  enabled.txt
  SkipIntro.dll
  SkipIntro.ini
  Scripts\
    main.lua
```

`SkipLogos = 1` and `VerboseLog = 1` under `[General]` are enabled by default in `SkipIntro.ini` (upgrading from v1.0? Replace `SkipIntro.ini` — `[SkipIntro]` and `VerboseLogging` were renamed to `[General]` and `VerboseLog` in v1.1.0).

## Building

Run:

```bat
build.bat
```

The script follows sibling project conventions: MSVC x64, static CRT (`/MT`), staged `dist\SkipIntro\`, offline unit + optional `ac7_image.bin` signature tests (`tests\test_core.cpp`), and an optional dependency report when `dumpbin.exe` is on `PATH`.

## Diagnostics

- UE4SS console output is prefixed with `[SkipIntro]`.
- Native details are written to `SkipIntro.log`.
- UE4SS console command: `skipintro_status`
- Success marker: `STARTUP_LOGOS_SKIPPED_NATIVE_WAIT`

## Confidence and required in-game test

**Confidence: medium-high for the logo-state transition; medium for complete visible coverage until this standalone build is tested.**

The same native transition already exists in the workspace's AC7MultiSP implementation and is backed by exact code signatures. However, the standalone packaging and startup timing still require an actual cold-launch test.

Test from a fully closed game:

1. Launch with the mod enabled.
2. Confirm BNE, BNS/ACES, Unreal, CRI/Wwise, and copyright/warning visuals are absent or reduced to at most an early flash.
3. Confirm the game still reaches the title screen and save/profile loading works.
4. Confirm the title still waits for player input (expected in v1.1.0).
5. Check `SkipIntro.log` for `STARTUP_LOGOS_SKIPPED_NATIVE_WAIT`.
6. Restart once with `SkipLogos=0` and confirm normal startup returns.

Possible remaining issue: UE4SS may initialize after the first Boot frame, so a very short flash can occur before the active widget is found. The poll interval is 50 ms.

## Confirmed vs speculative

Confirmed:

- Startup logos are presented by `CopyrightWidget` in the Boot world.
- The native completion/wait state and instruction signatures used here.
- Main title is a separate `MainTitleWidget` / `MainTitle_C` stage.

Not yet confirmed:

- A safe callable UFunction that performs the title-screen accept action with all profile/platform checks intact.
- A command-line or console-variable-only skip for AC7's widget-driven logos.
- Whether every regional warning variant disappears before one visible frame.

For those reasons v1.1.0 deliberately does not synthesize title input, call Blueprint `ExecuteUbergraph`, or jump directly to `MainMenu`.

## License

MIT.
