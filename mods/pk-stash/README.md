# PK Stash

Adds a **Stash** button to your inventory. One click moves your backpack items into nearby chests that already hold the
same items.

1. Stand near your chests (30 blocks) and open your backpack.
2. Click **Stash** or press `F6`. Keep the inventory open until the message appears.
3. Click again to stop.

- The nearest chest comes first. Existing stacks are filled, then empty slots of the same chest, then the next chest.
- Never moved: the hotbar (optional), your equipment, and unique items such as upgraded weapons.
- In split screen, only player 1 can use it.

**Settings:** `mods\config\pk_stash.ini`. You can add your own button image: `mods\config\pk_stash_button.png`.
`Keep=` takes item numbers. The number of an item is in `mods\logs\pk_stash.log` after it has been stashed, for example
`item #922`.

## Tested in the game

- As a guest in co-op (1.0.0, before the item names were replaced by numbers).

Not tested: alone, as a co-op host, with full chests.
