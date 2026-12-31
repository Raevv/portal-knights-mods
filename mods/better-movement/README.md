# Better Movement

- **Sprint**: hold a key to move faster. There is no special animation.
- **Jump while locked on an enemy**: in the normal game, Space dodges when an enemy is locked. With this mod it always
  jumps, and the dodge key of the game's settings dodges.
- **Dodge while sprinting**: with the dodge key of the game's settings. There is nothing to choose in the mod.
- **Easier locking**: the game shows an arrow above the enemy nearest to the middle of your view, but only locks an enemy
  exactly under the cursor. With this mod, if there is none there, the lock key locks the enemy with the arrow.

| Setting | Default |
| --- | --- |
| Sprint key | `R` |
| Sprint speed | 150 % |
| Jump key jumps instead of dodging | on |
| Lock the enemy with the arrow | on |
| Extra dodge key (optional) | none |

Change them in the settings of the game, in the **Mods** tab. Keys are chosen like in the game's own key bindings: click,
then press a key or a mouse button. Backspace removes the key, Esc cancels. This needs the loader 1.1.0-raevv.4 or later.

- Want to sprint with Shift? In the game, Shift already dodges: first choose another dodge key in the game's own key
  bindings. A key that sprints does not dodge.
- With a gamepad, the jump button also jumps while locked. Turn the setting off to dodge with it.
- **Settings file:** `mods\config\better_movement.ini`
- **Log:** `mods\logs\better_movement.log`

## Co-op

The sprint is a longer movement sent to the host, who should accept it without having the mod. This comes from reading
the game's code: it has not been tested with two players yet.

## Tested in the game

- 0.2.0, with keyboard and mouse: dodging while sprinting with the dodge key of the game's settings, a mouse button then `R`,
  with no dodge key in the mod.
- 0.1.0, with keyboard and mouse: sprint, dodging again and again while the key is held, dodging while sprinting, jumping
  while locked, locking the enemy with the arrow.

Not tested: co-op as host or guest, split screen, gamepad, mounts, swimming.
