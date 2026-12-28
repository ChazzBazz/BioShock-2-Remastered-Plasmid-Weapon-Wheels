# WheelMouseHD - mouse-controlled plasmid and weapon wheels for BioShock 2 Remastered

The PC version of BioShock 2 Remastered only lets you use the plasmid wheel and the weapon wheel with a controller.
WheelMouseHD is an ASI plugin that lets you open either wheel with a key and pick a slice with the **mouse**:

- **Hold** the wheel key to open the wheel.
- **Move the mouse** towards the slice you want.
- **Release** the key to choose it.

The prompts next to the open wheel show your own keys instead of blanks.

Does not replace any game files. It works by running the game's own wheel commands usually reserved for a controller.

Playing the original 2010 version? Use [WheelMouse](https://github.com/ChazzBazz/BioShock-2-Plasmid-Weapon-Wheels) instead.
The two are not interchangeable.

**Code written by Claude, directed/tested by a human**

## Requirements

- BioShock 2 Remastered, now called **BioShock 2: Legacy Edition**, **Steam version**. Tested in English. Other languages
  and regions should work but haven't been tested. The GOG and Epic versions haven't been tested either.
- The mod looks for the game code it needs at start-up and does nothing if it can't find it, so it cannot change anything
  on a build it does not recognise.
- [Ultimate ASI Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader), the **32-bit (x86)** version. The mod was tested
  using it as `dinput8.dll`.

## Install

1. Install Ultimate ASI Loader next to `Bioshock2HD.exe` in `steamapps\common\BioShock 2 Remastered\Build\Final`
2. Put `WheelMouseHD.asi` and `WheelMouseHD.ini` next to `Bioshock2HD.exe`
3. Start the game.

Uninstall: delete `WheelMouseHD.asi` and `WheelMouseHD.ini`, and the ASI Loader if nothing else uses it.

## Settings

Everything is in `WheelMouseHD.ini`, which explains each setting and lists its default. The file is read again every time a
wheel opens, so you can edit it while the game runs.

| Setting | Default | What it does |
| --- | --- | --- |
| `PlasmidWheelKey` | TAB | Key that opens the plasmid wheel |
| `WeaponWheelKey` | E | Key that opens the weapon wheel |
| `Sensitivity` | 0.005 | How far the pointer moves per mouse count |
| `Deadzone` | 0.25 | How far from the centre before a slice is highlighted |
| `SteerDelayMs` | 0 | Delay before the mouse starts steering after the wheel opens |
| `HoldDelayMs` | 0 | Hold time before the wheel opens (so a quick tap does nothing) |
| `InvertY` | 0 | 1 = push the mouse up to move the pointer down |
| `InjectBioAmmoKey` | NONE | Optional: key that injects an EVE hypo |
| `KeyPrompts` | 1 | Shows your own keys in the prompts next to an open wheel (0 = leave the game's prompts alone) |

Pick wheel keys that are not already used for something in the game's controls, or unbind them there first.

A few keys have no picture in the game, so their prompts show as text instead.

## Compatibility

Tested together with:

- [Visual Fixes for BioShock 2 Remastered](https://www.nexusmods.com/bioshock2/mods/34) 1.7 and its Extended Fixes 1.1
- [Speargun Physics Fix](https://www.nexusmods.com/bioshock2/mods/80) 1.2
- Luma (HDR) and ReShade

## Building from source

You only need this if you want to build `WheelMouseHD.asi` yourself instead of using the release.

1. Click the green **Code** button on this page, then **Download ZIP**, and unzip it.
2. Install [Visual Studio Community](https://visualstudio.microsoft.com/vs/community/) (free) and tick the
   **Desktop development with C++** workload in the installer.
3. Double-click `build_wheelmousehd.bat`. It finds Visual Studio and builds the 32-bit `WheelMouseHD.asi` in the same folder.

Your build will not have the same SHA-256 as the release file (builds embed small details such as a timestamp),
but it is built from the same source.

## What it does (for anyone who wants to check)

- At start-up it searches the game's code in memory for a few known byte patterns, instead of using fixed addresses. If a
  pattern it needs is missing or found more than once, it does nothing.
- If everything matches, it hooks one game function (`UObject::ProcessEvent`) for the wheels. It uses it to find the game's player
  controller and HUD, and to run the game's own wheel commands (`OpenAbilityMenu`, `OpenWeaponMenu`, `CloseAbilityMenu`,
  `CloseWeaponMenu`).
- For the prompts, it looks up which keys you have bound in the game and changes the text next to the open wheel. This uses
  one more hook with its own check: if that part of the game is not recognised, only the prompts are switched off.
- The wheels only open where the game would let a controller open them, so not in menus or while searching a container.
- It reads the wheel keys with `GetAsyncKeyState`, only while the game is in front.
- A low-level mouse hook adds up mouse movement, and that is used only while a wheel is open.
- While a wheel is open it writes the direction of the mouse pointer into the game's stick values, so the wheel highlights the slice.
- No keys or mouse movements are recorded, saved or sent anywhere.
- It never touches the network, the registry or any file other than its own ini and `WheelMouseHD.log`. The log is only
  written if you turn `Log` on, or if a problem stops the mod from working.

## Credits

- Code written by Claude, directed/tested by a human
- Thanks to ThirteenAG for Ultimate ASI Loader

## Antivirus

A few heuristic scanners flag the `.asi` on VirusTotal
([scan of the 1.1.0 release](https://www.virustotal.com/gui/file/14e7626d8d70d6ca6efc19bc16811e607bbc3657c6fcbf69b37f69550834440f)).
This is expected for this kind of plugin: it hooks the game, patches code in memory, reads keys and has a mouse hook, which
is also how some malware behaves. The full source is in this repository so you can read it or build the file yourself.

SHA-256 of `WheelMouseHD.asi` 1.1.0:

```
14e7626d8d70d6ca6efc19bc16811e607bbc3657c6fcbf69b37f69550834440f
```

## Licence

MIT, see `LICENSE`.

BioShock is a trademark of its owners. This project is not affiliated with or endorsed by them, and contains no game
files or game code.
