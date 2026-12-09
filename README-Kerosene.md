# Kerosene v0.9.0-alpha

<img width="2560" height="1369" alt="darner v2026 12 02 03-test_5KqHjylS3Q" src="https://github.com/user-attachments/assets/b0f86cd1-7500-45b1-8f2f-5f3111240581" />

[![Watch the Kerosene 0.9.0 showcase](https://img.youtube.com/vi/8GTZNQ_laI/maxresdefault.jpg)](https://www.youtube.com/watch?v=_8GTZNQ_laI)

A story-mode menu for **GTA VI** (Xbox Series build **1.0.2.1**) running under **VIctory**, **foxhound**,
**darner**, **larp** (listed as CNF, including forks of it such as GIMZZY's build and **larp-amd**) or **Ocean Drive**, built on the **ViceHook** SDK. Offline only.

**[Download the latest release](https://github.com/ACDevkit/Kerosene/releases/latest)** · [kerosene.gg](https://kerosene.gg)

## Install

1. Download `Kerosene-<version>-victory-darner.zip` from [Releases](https://github.com/ACDevkit/Kerosene/releases/latest)
   (under larp / CNF, GIMZZY's build or larp-amd: `Kerosene-<version>-larp.zip`, see below).
2. Open your emulator's mods folder (paste the path into Explorer's address bar):
   - VIctory, foxhound or Ocean Drive: `%LOCALAPPDATA%\victory\mods` (Ocean Drive loads mods from there, not from its own folder)
   - darner: `%LOCALAPPDATA%\darner\mods`
3. Copy everything in the zip's `mods` folder into it, replacing files:
   - `ViceHook.dll`: ViceHook (the `larp-support` build, reports 0.3.2), the script hook Kerosene runs on
   - `Kerosene.asi`
   - the folder `Kerosene` (`banner.png`, the `.txt` lists, `pricedown\` and `themes\`)
4. Start the game. A notification says "Kerosene ... ready" and names the menu key: **F7** under VIctory,
   **F6** under darner (darner uses F7 itself), **F7** under larp, GIMZZY's build and larp-amd. Change keys in Menu Settings > Hotkeys. Themes: Menu Settings > Accent Color (see `themes\README.txt`).

**larp (CNF)** has no mods folder of its own, so it has its own download, `Kerosene-<version>-larp.zip`, laid out
like larp's folder. The same zip works on **GIMZZY's larp build** and on **larp-amd** (iceboerg00's AMD fork of larp), both forks of larp, tested
in game (GIMZZY's: menu, controller and keyboard; larp-amd on an NVIDIA PC):

1. Copy the zip's `bin` and `mods` folders into larp's folder (the one with `series-x.cmd`, or `play.cmd` in GIMZZY's
   build; larp-amd uses `series-x.cmd`), so you get
   `larp\bin\xinput1_4.dll` (a small loader) and `larp\mods\ViceHook.dll`, `Kerosene.asi` and `Kerosene\`.
2. Start the game as usual (`series-x.cmd`, or `play.cmd` in GIMZZY's build) and press **F7**.

Copy only the zip's files into it: copying another larp's `bin` over GIMZZY's build replaces its own `larp.exe` and
scripts (its `play.cmd` then stops with "not an option: recording_threads").

`INSTALL.txt` in each zip has the same steps, plus updating, uninstalling and what to check if the menu doesn't open. To remove Kerosene from larp, delete `bin\xinput1_4.dll` and the `mods` folder.

**Linux:** Kerosene is Windows-only, but a Linux user has run it on **larp** under Wine/Proton. larp's folder sits inside its Wine prefix, so install the larp zip there as usual: `~/.local/share/larp/pfx/drive_c/users/steamuser/AppData/Local/larp` (copy the zip's `bin` and `mods` folders into it). The other launchers are untested on Linux; the same idea should apply, with their `mods` folder inside the launcher's Wine prefix (`%LOCALAPPDATA%\victory\mods` becomes `.../drive_c/users/steamuser/AppData/Local/victory/mods`), but nobody has confirmed it.

## Features

- **Spawning:** 300+ vehicles by category and 2,319 peds, plus a player model changer (become any ped and keep control)
- **Player and weapons:** god mode, invisibility, wanted level, Noclip, First Person (even in vehicles), cash, every weapon by name, infinite ammo, explosive / incendiary rounds, one-hit kills, **Loadouts**
- **Bodyguards:** armed guards that follow you, ride with you and stay and fight
- **NPC Inspector:** scan nearby peds, then freeze, clone, arm, swap outfits, or make them flee / attack
- **Director tools:** freecam, Ghost Observer, Clean Recording Mode for OBS, slow-mo, time of day, weather, Speedometer, Visuals and Game Minimap Blips
- **World:** Clear Area, freeze traffic, riots, teleport bookmarks, 1,414 named Locations, 1,424 scenario animations
- Custom themes (`themes\*.ini`), keyboard and Xbox / PlayStation pads

Every feature, with its status, is in [docs/FEATURES.md](docs/FEATURES.md).

## Controls

| | Keyboard | Pad (Xbox / PlayStation) |
|---|---|---|
| Open / close | F7 (F6 under darner)* | RB + d-pad left (R1 + left) |
| Move | Up / Down (or Num 8 / 2) | d-pad |
| Change value / page long lists | Left / Right (Num 4 / 6) | d-pad left / right |
| Select | Enter (Num 5) | A (cross) |
| Back | Backspace (Num 0) | B (circle) |
| Ghost Observer on / off | F9 (F6 under larp and GIMZZY's build)* | |
| Noclip on / off | F11* | |
| First Person on / off | F5* | |
| Clean recording mode | F8 (F10 under darner)* | |
| Noclip | WASD (where the camera looks), Space/E up, Ctrl/Q down, Shift fast, Alt slow | left stick, triggers |
| Freecam | WASD, Space/E up, Ctrl/Q down, Shift fast, Alt slow, mouse or arrows look, Z/X zoom | left stick, triggers, right stick look |

\* Hotkeys can be changed in Menu Settings > Hotkeys (press a row, then the new key) or in `Kerosene\settings.ini`
(`menu_key`, `clean_key`, `ghost_key`, `noclip_key`, `first_person_key`: F1-F12, Home, End, Page Up, Page Down, Delete, Num * / - +, Scroll Lock,
Pause, or `auto`). darner uses F1-F3, F7 and F8 for its own menus, larp F9 and F10 (GIMZZY's build also F2); ViceHook uses ` and Insert.
Pads: Xbox pads (and anything DS4Windows or Steam shows as one) under every layer; under larp, larp-amd and GIMZZY's build
also every pad larp reads itself, PlayStation pads included. **Ocean Drive** doesn't pick up a PlayStation pad by itself:
start DS4Windows (or Steam Input) first, as under VIctory.

Text prompts (bookmark names, searches, coordinates): type, Enter saves, Esc cancels.

## Badges

- **(no badge)**: built on natives that were checked in the running game (by ViceMenu, ViceHook or ScriptHook VI).
- **EXP**: built on natives that exist in your build but whose GTA VI arguments haven't been confirmed in game.
  They're on by default; *Menu Settings > Experimental Options* locks them.
- **N/A**: no native for it exists in 1.0.2.1 yet. The row explains why and names the working alternative.

*Menu Settings > Diagnostics* checks every feature's natives live in your game.

## Known limits (alpha)

These need a native function GTA VI 1.0.2.1 doesn't have, or one nobody has found yet. The rows are in the menu,
marked **N/A**, and say what to use instead. The full list, with the reasons, is in [docs/KNOWN-LIMITS.md](docs/KNOWN-LIMITS.md).

- Custom RGB vehicle paint, liveries and part upgrades (engine power and top speed work).
- Ped clothing components (outfit variants work for any ped), and playing a single animation clip.
- Aborting a mission or skipping a checkpoint directly, hiding the game's own HUD, revealing the map.
- Cash is EXP, for game build 1.0.2.1 only, wallet up to $20,000; Set BuckMe is greyed out. See [research/cash/NOTES.md](research/cash/NOTES.md).
- World: Clear Area works; Spare Story Missions and the game's own `CLEAR_AREA` flags aren't confirmed in game, and densities, Peds Flee, No Random Police and Gravity are EXP.
- larp only: larp can stop with "GPU device removed"; the fix is the NVIDIA driver setting 0x001abc0f. See [research/larp/NOTES.md](research/larp/NOTES.md).

## Building from source

1. Install [Visual Studio](https://visualstudio.microsoft.com) 2022 or newer (Community is free) or the Build
   Tools, with the **Desktop development with C++** workload.
2. Double-click `build.bat`. It finds the compiler, builds against the ViceHook SDK in `sdk\vicehook`, and writes
   `build\Kerosene.asi`.

`release.bat` does the same, then makes the two install zips in `dist\` (`Kerosene-<version>-victory-darner.zip`, and
`Kerosene-<version>-larp.zip` laid out for larp; it prints their SHA-256, which GitHub also lists beside each file) (it expects the `ViceHook.dll` to ship at
`build\ViceHook.dll`, or `VICEHOOK_DLL`, and ViceHook's larp loader at `build\xinput1_4.dll`, or `VICEHOOK_LOADER`). To build against another ViceHook SDK, set `VICEHOOK_SDK` to the folder
with `inc\natives.h`. The version lives in `src\version.h`: bump it and add a `CHANGELOG.md` entry for every build
you hand out.

How the code is organised, the data files and the research notes are in [docs/DEVELOPING.md](docs/DEVELOPING.md).

## Credits

- [ViceHook](https://github.com/0x000NULL/vicehook) (MIT): the script hook Kerosene runs on. Its SDK headers ship in
  `sdk\vicehook` (with its licence and notices). The zip's `ViceHook.dll` and larp loader are built from the
  [`larp-support`](https://github.com/ACDevkit/vicehook/tree/larp-support) branch: upstream 0.3.2 (which merged the
  darner support, [pull request #3](https://github.com/0x000NULL/vicehook/pull/3)) plus larp support and SDL 3 pads,
  offered upstream as a pull request.
- ScriptHook VI's GTA VI NativeDB (CC BY 4.0): native names and signatures, through ViceHook's `natives.h`.
- ViceViewerVI / OpenVI-CE public name list (MIT): model names.
- vicerpf: archive tool used by the data scripts in `tools/`.
- [GTA VI Landmarks Data](https://map.gtadb.org) (CC BY 4.0) by gtadb.org and contributors: the positions in
  `locations.txt`. Changes: reformatted for Kerosene, regions and categories added, only places with a position kept.
- [KillianG/gta6-mod-sdk](https://github.com/KillianG/gta6-mod-sdk) and [letilav0/VISE](https://github.com/letilav0/VISE)
  (MIT): how to reach the wallet (Add / Set Cash, BuckMe); VISE and KillianG's gta6-cheat-menu: the weapon carry limits
  behind Loadouts; VISE: the vehicle mod component the `vmod` probe reads.
- [ChuangHoward902/first-person-native](https://github.com/ChuangHoward902/first-person-native) (MIT): the camera fields
  and call behind First Person.
- [openrage](https://github.com/ragetools/openrage) (MIT): the blip natives and names behind Game Minimap Blips.
- [oakboat/gta6master](https://github.com/oakboat/gta6master) (MIT): the `CLEAR_AREA` flags and the ambient ped density
  native used by World.

Each finding was checked against the game exe, and Kerosene's code is its own; `release\THIRD-PARTY.txt` has the details.

Not affiliated with Rockstar Games or Take-Two. Story mode only; Kerosene never touches online play. This repository
contains no game files: the scripts in `tools/` read your own copy.

## Licence

Kerosene is MIT-licensed (`LICENSE`), copyright (c) 2026 ACDevkit and the Kerosene contributors. The official source is
[github.com/ACDevkit/Kerosene](https://github.com/ACDevkit/Kerosene) and the official site is [kerosene.gg](https://kerosene.gg).
Forks and rebuilds are welcome under the MIT terms: keep the copyright and permission notice in `LICENSE`, and keep the
third-party credits above and in `release\THIRD-PARTY.txt`, which carry their own terms (the NativeDB and the landmarks
data need attribution under CC BY 4.0). Third-party parts keep their own licences.
