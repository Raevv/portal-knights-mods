# PK Quick Slots

Two extra slots, always on screen, for your potions and scrolls. One key uses what they hold, so your hotbar stays free for
the rest.

1. Open your backpack and drag a potion or a scroll onto a slot, at the bottom right of the screen.
2. Close the backpack. `H` uses the first slot, `G` the second one.
3. To empty a slot, open the backpack and right-click it.

- **The item stays in your backpack.** The slot shows how many you have, in the backpack and the hotbar together.
- **Automatic refill:** when your minor healing potions run out, the next healing potions you have take their place: regular,
  strong, then mighty. If you have nothing stronger, the slot goes back to a weaker one. Same for mana and swiftness potions,
  and wisps in a bottle.
- **Scroll of Teleportation:** you still have to aim, so the key puts it in your hand. Click to teleport. Press the key again to
  take back what you were holding. Same for the scrolls of Experience and Rift Stability.
- Nothing is used while a menu, the chat or a conversation is open, or while you are transformed.
- In split screen, only player 1 has the slots. All your characters share the same choice of items.

**Settings:** in the game, Settings > Mods, or `mods\config\pk_quick_slots.ini`: keys, refill, position, size, and slots side by
side or one above the other. Every use is written to `mods\logs\pk_quick_slots.log`.

## In co-op

Each player decides: only those who installed the mod have the slots, and it only uses their own items. Nothing changes for the
others.

## Tested in the game

- 0.1.0: items chosen by drag and drop, other items refused without being thrown on the ground, slots emptied, mana potions used
  with the key, and the refill with a weaker kind.

Not tested: the scrolls that you hold in hand (Teleportation, Experience, Rift Stability), co-op, split screen.
