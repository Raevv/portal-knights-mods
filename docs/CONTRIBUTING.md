# Contributing

## Language: English everywhere

Players from all over the world use these mods. Everything public must be in **simple, clear English**:

- the repository: description, README, changelog, docs, file and folder names, commit messages, release notes
- the mods: code, comments, settings, logs, texts in the game
- `mods.json`: names and descriptions
- the future Portal Knights Mod Manager: interface, error messages, code and docs

Discussions can happen in any language, but what lands here must be in English.

## Never commit

- Files from the game, or extracted from it: executables, data, texts, images, saves
- Ghidra or Cheat Engine projects, memory dumps, logs, screenshots
- Compiled files: they belong in the releases
- Passwords, keys, personal folders such as `C:\Users\...`
- Code or data without a clear license. "Public on GitHub" is not a license

Run `.\scripts\check-repo.ps1` before each push.

## Build and test

You need Windows and the free Visual Studio 2022 Build Tools with "Desktop development with C++".

```powershell
.\scripts\build.ps1
.\scripts\test.ps1
```

The tests do not need the game: they build a fake one in memory. Some of them open a small window for a moment.
To run a few of them: `.\scripts\test.ps1 -Only sort-*`.

If Windows blocks the scripts, start them with `powershell -ExecutionPolicy Bypass -File .\scripts\build.ps1`.

## Folders

| Folder | Content |
| --- | --- |
| `loader/` | Modified PK-ModLoader (`dinput8.dll`) |
| `mods/<mod-id>/` | `src/`, `test/`, default settings in `config/`, `README.md`, `mod.json` |
| `shared/game/` | Code used by several mods: inventory, chests, signatures, hooks |
| `shared/sdk/` | Plugin interface and logger, from PK-ModLoader, and the settings of the Mods tab |
| `shared/minhook/`, `shared/imgui/` | Third-party libraries, not modified |
| `shared/test/` | Made-up items for the tests |
| `examples/empty-plugin/` | Starting point for a new mod |

## Rules for the mods

- Never write to the inventory: ask the game to move items, then check the totals.
- If something is not recognized, turn the mod off. The game must go on.
- Think co-op from the start: host, guest, network delay.
- Two mods must not hook the same game function, unless they are made for it.
- Set the status from what was really tested **in the game**, not only by the test programs.

## Add a mod

1. Copy `examples/empty-plugin` to `mods/<mod-id>/src`. The id uses lower case and hyphens.
2. Write its `CMakeLists.txt`, `README.md`, default settings and `mod.json`. Another mod is a good model.
3. Add it to the main `CMakeLists.txt` and its tests to `scripts/test.ps1`.
4. List its settings for the Mods tab: see [MOD-SETTINGS.md](MOD-SETTINGS.md). Add it to `loader/test/mod_settings_test.cpp`.
5. Add it to the README table and to `CHANGELOG.md`.
