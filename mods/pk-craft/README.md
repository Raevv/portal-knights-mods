# PK Craft

Craft with the items stored in nearby chests. The crafting menu counts them, and **Craft** fetches what is missing before
the game crafts as usual.

- Works with chests up to 30 blocks away.
- `F7`, with the crafting menu open: take the ingredients of the selected recipe without crafting.
- If the craft fails, the items go back to their chest.
- Crafting station upgrades do not count the chests: use `F7`.
- Unique items are never taken.
- In split screen, only player 1 benefits.

**Settings:** `mods\config\pk_craft.ini`

| Setting | Meaning |
| --- | --- |
| `Enabled` | 1 = on, 0 = off |
| `Distance` | Maximum chest distance, in blocks |
| `Ignore` | Storage types to ignore, by name or model |
| `Automatic` | 1 = the menu counts the chests, 0 = only the key works |
| `Key` | Key that fetches the ingredients |
| `[Names]` | Your names for storage models |

**Logs:** `mods\logs\pk_craft.log`, and `pk_craft_result.txt` for the last action.

## Tested in the game

- Alone (0.5.0) and as a guest in co-op (0.6.0), before the texts were translated.

Not tested: as a co-op host, items returned after a failed craft, treasure chests on other islands.
