# Loader

This is a **modified version of [PK-ModLoader](https://github.com/JipZeonGit/PK-ModLoader) 1.1.0 by JipZeonGit**,
under the [MIT license](LICENSE). It is built as `dinput8.dll`. The game loads that file by itself, and the loader then
starts every DLL found in `mods\plugins`.

## Changes from the original

- The forced US (QWERTY) keyboard layout is removed: it broke other layouts, such as AZERTY.
- The comments of the generated `mods\config\ModLoader.ini` are in English.
- The log says that this version is modified.
- `PK_ImeFix`, the plugin shipped with the original, is not included: it also forces the US layout.
- It is built with Visual Studio and CMake instead of MinGW.

Please report problems with this version here, not to JipZeonGit.
