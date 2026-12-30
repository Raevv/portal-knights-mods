# PK Relief

Gives the blocks a real-looking depth: stones stick out of the ground and hide what is behind them, bricks have deep joints, sand has
waves. The blocks stay the same for the game.

It works on the ground of every biome and on nearly every block that can be placed. Carpets stay flat, and ores are 3D models already.

- **Settings:** the **Mods** tab, or `mods\config\pk_relief.ini`: on/off, strength, distance, quality
- **Log:** `mods\logs\pk_relief.log`

## The first visit of a world

The mod comes without any picture. The first time you enter a world, it makes the relief of its blocks from your own copy of the game:
a few seconds, with a message on the screen. Until then the blocks are flat. The result is kept in `mods\config\pk_relief\heights.bin`
(about 15 MB for all the worlds): you can delete it, it is made again when needed.

## Adjust a block

Turn on *Text and keys* in the Mods tab, or press the `.` key of the keypad. Then aim at a block:

| Key (keypad with Num Lock, or `Ctrl` + digit) | |
| --- | --- |
| `+` `-` (`9`, `8`) | More or less depth for this block, up to half a block. Kept in `pk_relief.ini`, `[Depth]` |
| `3` | Its usual depth again |
| `1` | Relief on/off |
| `4`, `5` | Show the heights; show the blocks with relief in red and the flat ones in blue |
| `0` | Measure the GPU cost for 3 seconds |
| `.` (`7`) | Show or hide the text. The other keys only work while it is shown |

## Good to know

- Co-op: only you see it, and the other players do not need it.
- Cost: about 0.4 ms per image at 1080p on a laptop RTX 5060 (measured outside the game).
- It needs a graphics card with at least 1 GB of memory: with less, the game uses smaller textures and the mod turns itself off.
- Feet, grass and objects still stand on the flat block, so they can float a little over deep places. Lower the strength if it bothers you.

## How it works

The game asks DirectX for one of its terrain shaders. The mod gives it a copy where one more piece (`src/shaders/relief.hlsl`, parallax
occlusion mapping) is inserted: all the instructions of the game stay, and a flat block gives the same picture to the last bit. The
heights come from the normal maps of the game: most of them were made from a sculpture, and integrating them gives it back
(`src/sculpt.cpp`). Game files are never changed. If something fails, the game's own shader is used and the log says why.

To try changes while the game runs, put a `relief.hlsl`, `blocks.txt` or `worlds.txt` in `mods\config\pk_relief`: it is used instead of
the one in the DLL.

## Tested in the game

- Alone, with PK Graphics and the other mods: two forests, the desert and a moon. First visit of a world, then relief at once.

Not tested in the game: the other worlds (checked outside the game), co-op, graphics cards other than NVIDIA.
