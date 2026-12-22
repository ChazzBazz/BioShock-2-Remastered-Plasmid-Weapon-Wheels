# WheelMouseHD - mouse-controlled plasmid and weapon wheels for BioShock 2 Remastered

The PC version of BioShock 2 Remastered only lets you use the plasmid wheel and the weapon wheel with a controller.
WheelMouseHD is an ASI plugin that lets you open either wheel with a key and pick a slice with the **mouse**:

- **Hold** the wheel key to open the wheel.
- **Move the mouse** towards the slice you want.
- **Release** the key to choose it.

Does not replace any game files. It works by running the game's own wheel commands usually reserved for a controller.

Playing the original 2010 version? Use [WheelMouse](https://github.com/ChazzBazz/BioShock-2-Plasmid-Weapon-Wheels) instead.
The two are not interchangeable.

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

Pick wheel keys that are not already used for something in the game's controls, or unbind them there first.

## Compatibility

Tested together with:

- [Visual Fixes for BioShock 2 Remastered](https://www.nexusmods.com/bioshock2/mods/34) 1.7 and its Extended Fixes 1.1
- [Speargun Physics Fix](https://www.nexusmods.com/bioshock2/mods/80) 1.2
- Luma (HDR) and ReShade

## Building from source

You only need this if you want to build `WheelMouseHD.asi` yourself instead of using the release.

1. Click the green **Code** button on this page, then **Download ZIP**, and unzip it.
2. Install [Visual Studio Community](https://visualstudio.microsoft.com/vs/community/)
