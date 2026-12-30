# Third-party notices

This repository includes code by other authors. Each release zip carries the full license texts in `mods/licenses`.

| Component | Author | License | Where | Changes |
| --- | --- | --- | --- | --- |
| [PK-ModLoader](https://github.com/JipZeonGit/PK-ModLoader) 1.1.0 | Zeongit J. (JipZeonGit) | [MIT](loader/LICENSE) | `loader/src`, `shared/sdk` | Yes, see [loader/README.md](loader/README.md) |
| [MinHook](https://github.com/TsudaKageyu/minhook) | Tsuda Kageyu, with Hacker Disassembler Engine by Vyacheslav Patkov | [BSD 2-Clause](shared/minhook/LICENSE.txt) | `shared/minhook` | None |
| [Dear ImGui](https://github.com/ocornut/imgui) 1.93.1 | Omar Cornut and contributors | [MIT](shared/imgui/LICENSE.txt) | `shared/imgui` | None |

## Methods

The PK Graphics shaders were written for this project. They follow published methods: visibility bitmask (Therrien,
Levesque and Gilet, 2023) and slice-based occlusion (Jimenez et al., 2016).

PK Relief was also written for this project, from published methods: parallax occlusion mapping (Tatarchuk, 2006), total
variation noise removal (Chambolle, 2004) and integration of normal maps with a Fourier transform (Frankot and Chellappa, 1988).

## Image

`mods/pk-sort/config/pk_sort_button.png` was generated with ChatGPT for this project.

## Portal Knights

Portal Knights is a game by Keen Games, published by 505 Games. This project is unofficial. The repository contains no
game code, data, text or images.
