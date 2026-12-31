# Changelog

One section per release. Each mod has its own version.

## v1.9.1

- **Better Movement 0.2.0**: the dodge key of the game's own settings now also works while sprinting. The mod no longer needs
  a dodge key of its own: this setting is now optional, and empty by default. Your other settings are kept.

## v1.9.0

- **PK Quick Slots 0.1.0** (new): two extra slots, always on screen, for potions and scrolls. Drag an item onto a slot, then use it
  with `H` or `G`. When your potions run out, the next ones of the same kind take their place. The items stay in your backpack, so
  your hotbar is free for the rest. Keys, position, size and layout are in the Mods tab.

## v1.8.0

- **PK Graphics 0.6.0**: new bloom, in place of the game's own. Light spreads around what is really bright, in its own color, and
  god rays glow too. `F4` switches between this bloom and the game's. Its settings are in the Mods tab: strength, threshold,
  size, color, and how much of the game's bloom to keep. Your other settings are kept.

## v1.7.0

- **PK Graphics 0.5.0**: auto exposure. The image adapts to brightness like the eye: dazzled for a moment when you leave a cave,
  details appear little by little when you enter one. Nights and caves stay dark, but readable. `F11` turns only this effect on
  and off, and its settings are in the Mods tab. It is on by default, also after an update. Your other settings are kept.

## v1.6.0

- **PK Relief 0.6.0** (new): real-looking depth on the ground of every biome and on nearly every block. Stones stick out of the
  ground, bricks have deep joints, sand has waves. The first time you enter a world, the mod prepares its blocks from your own copy
  of the game: a few seconds, once. Strength, distance and quality are in the Mods tab.

## v1.5.0

- **PK Compass 0.6.0**: each NPC now has the same icon as above their head in the game: figure, shopping bag, or the colored
  glow of a quest. NPCs without an icon above their head are no longer on the compass. Other players use the same figure,
  each in their own color (blue for the first one).

## v1.4.0

- **Better Movement 0.1.0** (new): hold a key to sprint, and Space jumps instead of dodging while locked on an enemy. Keys and
  speed are in the Mods tab. The lock key also locks the enemy with the arrow, without aiming exactly at it.
- **Loader 1.1.0-raevv.4**: in the Mods tab, a mod can now let you choose any key or mouse button, like in the game's own key
  bindings. See `docs/MOD-SETTINGS.md`.

## v1.3.1

- **Loader 1.1.0-raevv.3**: the console window no longer opens with the game. The logs are still in `mods\logs`. The
  mods have not changed.

## v1.3.0

- **Loader 1.1.0-raevv.2**: the **Mods** tab is now part of the loader, so it is always there. It starts empty, and each
  installed mod adds its own entry. Any mod can use it: see `docs/MOD-SETTINGS.md`.
- **PK Menu** is gone: the loader replaces it and ignores the old `PK_Menu.dll`.
- **PK Compass 0.5.0**, **PK Graphics 0.4.0**, **PK Stash 1.2.0**, **PK Craft 0.8.0**, **PK Sort 0.9.0**: they add their
  settings to the tab. Nothing else changes, and your settings are kept. The tab needs the new loader.

## v1.2.0

- **PK Menu 0.1.1** (new): a Mods tab in the game settings, to change the settings of the other mods while
  playing.
  The mod manager now installs it with any other mod. The other mods have not changed.

## v1.1.0

- **PK Graphics 0.3.1**: god rays are stronger and show up in more places. New `Threshold` setting in `[GodRays]`:
  lower values give more rays.
  Fixed: god rays went through trees and blocks, which also missed their occlusion and bounced light.

## v1.0.0

First public release.

- **Loader 1.1.0-raevv.1**: PK-ModLoader 1.1.0 without the forced US keyboard layout, with an English settings file.
- **PK Compass 0.4.0**: settings, log, file names and compass letters in English.
- **PK Graphics 0.2.1**: first public version.
- **PK Stash 1.1.0**: the `Keep` setting now takes item numbers instead of names.
- **PK Craft 0.7.0**: settings, log and file names in English. Items are shown by number.
- **PK Sort 0.8.0**: settings, log and file names in English. Categories now come from the game itself. Inside a
  category, items are ordered by the game's item numbers instead of by name. The button no longer hides the message of PK Stash.

The older test versions used other file names. See "Install" in the README before updating from them.
