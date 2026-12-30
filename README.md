| [PK Quick Slots](mods/pk-quick-slots) | Two extra slots, always on screen, to use potions and scrolls with one key | `H` and `G` | beta |
# Portal Knights Mods

Quality-of-life and graphics mods for the Windows PC (Steam) version of **Portal Knights**.

> **Unofficial project.** It is not affiliated with, endorsed by or supported by Keen Games or 505 Games.
> Portal Knights belongs to its owners. This repository contains no game files.

> **Back up your saves before using any mod.** In co-op, the host should back up theirs too.

## The mods

| Mod | What it does | Key | Status |
| --- | --- | --- | --- |
| [PK Compass](mods/pk-compass) | Compass at the top of the screen, with the icons of NPCs, merchants, quests and players | | beta |
| [PK Graphics](mods/pk-graphics) | Ambient occlusion, bounced light, tinted shadows, god rays, fog, distant blur, bloom, auto exposure | `F9` on/off, `F4` bloom, `F11` auto exposure | beta |
| [PK Relief](mods/pk-relief) | Real-looking depth on the ground and the blocks: stones, bricks, wood, sand | | beta |
| [PK Stash](mods/pk-stash) | One click moves backpack items into nearby chests that already hold them | `F6` | beta |
| [PK Craft](mods/pk-craft) | Craft with the items stored in nearby chests | `F7` fetch only | beta |
| [PK Sort](mods/pk-sort) | Sort your backpack by category | `F8` | beta |
| [Better Movement](mods/better-movement) | Hold a key to sprint, jump while locked on an enemy, and lock enemies more easily | `R` sprint | beta |

- **stable**: tested in the game, no known problem.
- **beta**: works, but some situations have not been tested in the game yet. Each mod's page lists them.
- **not ready**: in development, not part of the releases.

Each mod works on its own. All of them need the loader (`dinput8.dll`), which also adds a **Mods** tab to the
settings of the game. Each installed mod has its own entry there.

## Requirements

- Windows PC, Steam version of the game. No other platform is supported.
- A DirectX 11 graphics card.
- Made for game version 1.7.2 (Steam build 4775482). If a mod does not recognize the game, it turns itself off.

## Install

1. Close the game and **back up your saves**. Steam keeps them in
   `Steam\userdata\<your id>\374040\remote`.
2. Open the [latest release](https://github.com/Raevv/portal-knights-mods/releases/latest).
3. Download `all-mods.zip`, or `loader.zip` and the zip of each mod you want.
4. Open the game folder. In Steam: right-click Portal Knights > Manage > Browse local files.
5. Extract the zips there. `dinput8.dll` must be next to `portal_knights_x64.exe`:

```text
Portal Knights/
├── portal_knights_x64.exe
├── dinput8.dll
└── mods/
    ├── plugins/     the mods
    ├── config/      their settings, created on first launch
    ├── logs/        their logs, created on first launch
    └── licenses/
```

6. Start the game, then open its settings: the **Mods** tab is on the right.

**Did you use an older test version?** Delete these files from `mods\plugins` first, or the same mod would load
twice: `PK_HUD.dll`, `PK_Sac.dll`, `PK_Coffres.dll`, `PK_Ranger.dll`. Their settings are not carried over.

## Update

Close the game and extract the new zips over the old files. Your settings are kept.

## Uninstall

- One mod: close the game and delete its DLL from `mods\plugins`.
- Everything: delete `dinput8.dll` and the `mods` folder.

## Settings

Open the settings of the game and click the **Mods** tab, on the right. Choose a mod at the top, then change its settings:
they apply after about half a second.

The same settings are in text files, in `mods\config`. You can also edit them with Notepad: changes apply as
soon as you save, even while playing. Delete the file to get the default values back.

## FAQ

**Do the mods work in co-op?**
Yes, as host or guest, and the other players do not need them. Some combinations still need testing: see each mod's page.

**Can I lose items?**
PK Sort, PK Stash and PK Craft never write to your inventory. They ask the game to move items, one move at a time, and
check the totals after each one. If a total does not match, the mod turns itself off. Backups are still a good idea.

**A mod turned itself off. What now?**
Look at its log in `mods\logs`, then set `Enabled=1` in its settings file. Picking up an item at the wrong moment is
enough to trigger this protection.

**Nothing happens in the game.**
Check that `dinput8.dll` is next to `portal_knights_x64.exe`, then open `mods\logs\pk_mod_loader.log`.

**My antivirus complains.**
The mods load inside the game and intercept some of its functions, which can look suspicious. The full source code is
here, and you can [build it yourself](docs/CONTRIBUTING.md). The SHA-256 of every file is in `mods.json`.

**Does it work with ReShade?**
Yes, but turn off ReShade's own occlusion, fog and blur if you use PK Graphics.

**How do I report a problem?**
Open an issue with the mod's log from `mods\logs`. The log contains the path of your game folder: remove it if you
prefer.

## Made with AI

These mods were created with the help of Claude, an AI made by Anthropic. The PK Sort button image was generated with
ChatGPT.

## Build

See [docs/CONTRIBUTING.md](docs/CONTRIBUTING.md). For tools that read the releases, see
[docs/MODS-JSON.md](docs/MODS-JSON.md).

## Credits and license

- The loader is a modified version of [PK-ModLoader](https://github.com/JipZeonGit/PK-ModLoader) by JipZeonGit (MIT).
- [MinHook](https://github.com/TsudaKageyu/minhook) (BSD 2-Clause) and
  [Dear ImGui](https://github.com/ocornut/imgui) (MIT).
- Everything else is under the [MIT license](LICENSE). Details: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
