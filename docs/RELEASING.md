# Releasing

A GitHub release holds **every** package, even when a single mod changed. This way
`releases/latest/download/mods.json` always describes everything, and its links point to the exact tag of that release.

The tag (`v1.2.0`) is the version of the whole set. Each mod keeps its own version.

## Publish a new version of a mod

1. **Change the version in two places:** `mods/<mod-id>/mod.json` and `src/main.cpp` (`info->version`, plus the line it
   writes to its log). The release script stops if `mod.json` and `main.cpp` do not match.
   - `0.0.X`: fix. `0.X.0`: new feature or changed setting. `X.0.0`: big change.
2. **Update the texts:** `CHANGELOG.md`, the mod's `README.md`, and the status in `mod.json` and in the main README.
   The status depends on what was tested in the game.
3. **Test:**

   ```powershell
   .\scripts\build.ps1
   .\scripts\test.ps1
   ```

   Then install the DLL from `build\bin\Release` and try it in the game.
4. **Check the repository:** `.\scripts\check-repo.ps1`
5. **Commit and push.** Everything in the release must come from the commit that gets the tag.
6. **Prepare `dist\`:**

   ```powershell
   .\scripts\release.ps1 -Tag v1.1.0
   ```

   It rebuilds everything, writes the zips and `mods.json`, then installs each zip in a fake game folder and checks the
   SHA-256 values.
7. **Publish.** Put the release notes, taken from the changelog, in a file such as `build\notes.md`:

   ```powershell
   gh release create v1.1.0 (Get-ChildItem dist).FullName --title v1.1.0 --notes-file build\notes.md --target main
   ```

   Do not mark it as a draft or a pre-release: `releases/latest` ignores those.
8. **Check what players get.** This downloads everything without signing in:

   ```powershell
   .\scripts\test-release.ps1 -Tag v1.1.0 -Download
   ```

## Rules

- Never replace a file of a published release: its SHA-256 would no longer match. Publish a new tag instead.
- A mod whose status is `not ready` is left out of the release.
- If a DLL is renamed, list the old path in `obsoleteFiles`.
- After a game update, test again, then update `scripts/game.json`.
- New loader version: change `loader/loader.json` and `loader/README.md`.
