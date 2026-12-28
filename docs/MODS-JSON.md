# mods.json

This file describes a release for programs, such as the future Portal Knights Mod Manager. The latest one is always at:

`https://github.com/Raevv/portal-knights-mods/releases/latest/download/mods.json`

`scripts/release.ps1` writes it from `loader/loader.json`, `mods/<mod-id>/mod.json` and `scripts/game.json`.
Do not edit it by hand. It is UTF-8 without BOM.

## Top level

| Field | Meaning |
| --- | --- |
| `schemaVersion` | Version of this format, now `1`. It changes only if older programs could no longer read the file |
| `date` | When the release was built, in UTC (ISO 8601) |
| `release` | Tag of the release |
| `game` | Game version the mods were made for |
| `loader` | The loader, described like a mod |
| `mods` | List of mods |

`game` has `steamAppId`, `version` (shown in the game's main menu), `internalVersion` (from the
game's log), `steamBuildId` and `exeSha256` (of `portal_knights_x64.exe`).

## Loader and mods

| Field | Meaning |
| --- | --- |
| `id` | Permanent name: lower case and hyphens |
| `name`, `description` | Texts for players, in English |
| `version` | Version of this package |
| `status` | `stable`, `beta` or `not ready` (mods only) |
| `dependencies` | Ids that must be installed too (mods only). `loader` is the loader |
| `upstream` | Original project (loader only) |
| `files` | Installed files: `path`, `size` in bytes, `sha256` |
| `configFiles` | Settings created or edited while playing. They are not in the zip, unless also listed in `files` |
| `obsoleteFiles` | Files of older versions, to delete |
| `downloadUrl` | Link to the zip, for the exact tag |
| `size`, `sha256` | Size in bytes and SHA-256 of the zip |

All paths start from the game folder (the one with `portal_knights_x64.exe`) and use `/`.
SHA-256 values are in lower case.

## Advice for programs

- Reject a `schemaVersion` you do not know. Ignore fields you do not know.
- Check `size` and `sha256` of the zip before extracting it, and refuse any path that leaves the game folder.
- Do not touch the files while the game is running.
- An update is available when `version` is different from the installed one. Do not try to order loader versions.
- Install the dependencies, then delete `obsoleteFiles`.
- To uninstall, delete `files`. Ask before deleting `configFiles`.
- Remove the loader only when no mod is left.
