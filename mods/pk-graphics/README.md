# PK Graphics

Better lighting for Portal Knights, drawn inside the game's own rendering (DirectX 11).
It does not need ReShade, and it never touches the interface.

The mod only changes your own screen. Other players do not need it, and it does not touch your saves.

## Effects

| Effect | What it does |
| --- | --- |
| Ambient occlusion | Soft darkening in corners and grass. Strong in the shade, light in full sun |
| Global illumination (SSGI) | Light bounces off nearby surfaces, several times, and carries their color |
| Tinted shadows | Shadows take the color of the sky, or a color you choose |
| God rays | Sun rays in the air, cut by trees and walls, even when the sun is off screen |
| Distance fog | Fades far objects into the color of the world you are in, follows the time of day, stays out of caves |
| Depth of field | Slight blur far behind what you aim at. The foreground stays sharp |
| Bloom | Light spreads around what is really bright, in its own color. Takes the place of the game's bloom |
| Auto exposure | The image adapts to brightness like the eye: dazzled for a moment when you leave a cave, details appear little by little when you enter one. Nights and caves stay dark |

## Use

- `F9` turns everything on and off. `F11` does it for auto exposure only. `F5` switches between this bloom and the game's.
- Settings: `mods\config\pk-graphics.ini`. Changes apply while the game is running.
- Presets: `Low`, `Medium` (default), `High`, or `Custom`. Auto exposure is the same in all of them.
- To remove the mod, close the game and delete `mods\plugins\pk-graphics.dll`.

If ReShade is installed, turn off its occlusion, fog and blur, or both will add up.

GPU cost at 1920x1080 on a GeForce RTX 5060 Laptop, measured in the stand-in program:
Low about 0.95 ms, Medium 1.25 ms, High 1.6 ms, plus about 0.15 ms for auto exposure and 0.15 ms for bloom in every preset. The log gives the cost of each effect every 20 seconds.

## Known limits

- Occlusion and bounced light only know what is on screen: they fade near the edges of the image.
- Water and particles are drawn after the lighting, so they receive fog but no occlusion.
- `PauseOnAction` reacts to mouse clicks. It does not know whether you really fight or build, and ignores gamepads.
- Auto exposure waits while a menu is open: it sees the mouse cursor appear. With a gamepad, it may go on adapting.
- With `GameBloom` above 0, the part of the game's bloom you keep is computed before fog, god rays and auto exposure.
- Not tested in the game: co-op, split screen, exclusive full screen.

## For developers

- Shaders are reloaded when a file changes in `mods\config\pk-graphics`. A broken file keeps the previous version.
  Without that folder, the shaders built into the DLL are used.
- Write `capture` or `trace` in `mods\config\pk-graphics.cmd`: a series of test images, or the list of one frame's draw calls.
- `View=` in the `[Debug]` section shows depth, normals, occlusion, bounced light, sunlight, fog, blur, sky color, god rays, bloom or auto exposure
  (`View=12`: histogram, brightness measured, exposure now and wanted in EV, GPU cost).
- `test\graphics_test.cpp` draws a block world in the same order as the game and checks the mod without it.

All shader code was written for this mod. Methods: visibility bitmask (Therrien, Levesque, Gilet, 2023),
slice-based occlusion (Jimenez et al., 2016). Hooks: MinHook, BSD 2-Clause.
