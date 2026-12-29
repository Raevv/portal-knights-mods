# Loader

This is a **modified version of [PK-ModLoader](https://github.com/JipZeonGit/PK-ModLoader) 1.1.0 by JipZeonGit**,
under the [MIT license](LICENSE). It is built as `dinput8.dll`. The game loads that file by itself, and the loader then
starts every DLL found in `mods\plugins`.

## Changes from the original

- The forced US (QWERTY) keyboard layout is removed: it broke other layouts, such as AZERTY.
- The comments of the generated `mods\config\ModLoader.ini` are in English.
- The log says that this version is modified.
- `PK_ImeFix`, the plugin shipped with the original, is not included: it also forces the US layout.
- It adds a **Mods** tab to the settings of the game, filled by the mods (`src/menu`, `PK_GetSettings` in `PKMod.h`). See
  [docs/MOD-SETTINGS.md](../docs/MOD-SETTINGS.md). To turn it off: `Enabled=false` under `[ModsTab]` in
  `mods\config\ModLoader.ini`.
- The console window is hidden. To show it: `Enabled=true` under `[Logging.Console]` in `mods\config\ModLoader.ini`.
  Older versions wrote `Enabled=true` by themselves: the loader changes it once.
- It ignores the old `PK_Menu.dll`, which this tab replaces.
- Two programs can use the loader at the same time.
- It is built with Visual Studio and CMake instead of MinGW.

Please report problems with this version here, not to JipZeonGit.

## Tested in the game

- 1.1.0-raevv.2: the Mods tab with the five mods of this repository.
- 1.1.0-raevv.4: the Mods tab with Better Movement.

Not tested: the Mods tab with a gamepad or in split screen.
