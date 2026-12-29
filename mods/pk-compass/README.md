# PK Compass

A compass at the top of the screen. Each NPC has the same icon as above their head in the game: figure,
shopping bag, or glow for a quest. Other players are colored figures (blue for the first one). Icons get smaller and fainter
with distance.

The mod only reads the game's memory. It copies the icons from the running game, never changes anything and never touches the network.

- **Settings:** `mods\config\pk_compass.ini` (size, position, opacity, icons)
- **Log:** `mods\logs\pk_compass.log`

## Tested in the game

- 0.6.0, alone: icons of the game for NPCs, merchants and a quest giver.
- 0.4.0, alone: compass and NPC icons.
- 0.3.2, online: other players are detected, but their icon has not been confirmed on screen.

Not tested: exclusive full screen.
