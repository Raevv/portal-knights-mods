# Add the settings of a mod to the Mods tab

The loader adds a **Mods** tab to the settings of the game. It starts empty. Each mod gives its own list of settings and
gets its own entry in the drop-down list at the top. Nothing to change in the loader or in the other mods.

## In the mod

Include `PKSettings.h` in one `.cpp` file and list the settings:

```cpp
#include "PKSettings.h"

static const PKSetting kSettings[] = {
    pk::Toggle("Enabled", "MyMod", "Enabled", "1"),
    pk::Slider("Distance (blocks)", "MyMod", "Distance", "30", 1, 200, 1),
    pk::Key("Key", "MyMod", "Key", "F5"),
    pk::Header("Button"),
    pk::Toggle("Show the button", "MyMod", "Button", "1"),
    pk::Slider("Position X", "MyMod", "ButtonX", "0.90", 0, 1, 0.005f, "MyMod.Button=1"),
};
PK_SETTINGS("My Mod", "my_mod.ini", kSettings)
```

That is all for the tab. `mods\config\my_mod.ini` will look like this:

```ini
[MyMod]
Enabled=1
Distance=45
```

The mod must **read this file again when it changes**: check its date once or twice per second. The loader writes to it
up to 10 times per second while a slider moves. Never keep the file open.

| Line | What the player sees | Written value |
| --- | --- | --- |
| `pk::Header(label)` | Title between two groups | |
| `pk::Toggle(label, section, key, default)` | On / off | `1` or `0` |
| `pk::Slider(label, section, key, default, min, max, step)` | Slider with its number | `45`, `0.25` |
| `pk::Choice(label, section, key, default, "Low\|Medium\|High")` | Drop-down list | The option |
| `pk::Key(label, section, key, default)` | F1 to F12 | `F5` |
| `pk::Binding(label, section, key, default)` | Row of the game's key bindings: any key or mouse button, and a second one | `R`, `R,MouseButton4`, `None` |
| `pk::Color(label, section, key, default)` | Red, green and blue sliders | `184,178,199` |

- The last argument is optional: the line only shows up if a condition is true, such as `"MyMod.Button=1"`. Join several
  conditions with `&`. The condition must be about a setting of the same list.
- Give the same default values as in the code of the mod. They are used when the file does not have the key.
- A value typed by hand, outside the slider or the list, is kept until the player changes it.
- Texts are in English, and short.
- `pk::Binding` needs the loader 1.1.0-raevv.4 or later: older ones leave the line out. Include `PKKeys.h` to read the value
  (`pk::ReadKeys`) and to know if the key is held (`pk::IsDown`). It lists the names of the keys.

`examples/empty-plugin` is a complete example.

## Good to know

- The loader only asks for the list if `PK_ModInit` returned `true`.
- A mod without a list works as before: it is just not in the tab. A mod with a list also works with an older loader.
- Wrong lines are ignored and written to `mods\logs\pk_mod_loader.log`.
- The file must be directly in `mods\config` and end with `.ini`.
- Without `PKSettings.h`, export `PK_GetSettings` yourself: see `PKMod.h`.
- `scripts/test.ps1` checks that the lists of the mods of this repository match their default settings files.
