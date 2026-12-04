<img src="docs/branding/dotr_banner.png" alt="Yu-Gi-Oh! The Duelists of the Roses, native PC port by The Bozos" width="100%">

<div align="center">

# YuGiOh_The_Duelists_Of_The_Roses_Recomp

**A native PC port of *Yu-Gi-Oh! The Duelists of the Roses* (NTSC-U, `SLUS-20515`), made by statically recompiling the game's PlayStation 2 code to C++. Windows first; Linux later.**<br>
Built on [BozoEngine](https://github.com/TheBozos/BozoEngine), The Bozos' own toolchain: the game's EE code recompiled to C++, every library and kernel call it makes answered by native code. No PS2 hardware model at any level: no GS, VU, VIF/GIF, DMA, IOP or SPU2.

![Platform](https://img.shields.io/badge/platform-Windows%20(Linux%20later)-1b8cff)
![Compiler](https://img.shields.io/badge/compiler-GCC%20%7C%20Clang-1b8cff)
![Based on](https://img.shields.io/badge/based%20on-BozoEngine-17a35b)
![Status](https://img.shields.io/badge/status-starting-e0a100)

</div>

> [!IMPORTANT]
> No game files are included: no ELF, IRX modules, archives, audio streams, or code generated from them.
> You need **your own copy** of the North American release, PS2 ID **`SLUS-20515`**. The port is built against that
> disc's executable:
>
> | File | SHA-1 |
> |---|---|
> | `SLUS_205.15` | `bee9fc13d12ab2818822d905d820320fc6427f23` |

## Status

| Milestone | |
|---|:---:|
| Disc layout, executable sections and IOP modules mapped | ✅ |
| Whole program recompiled by bozo-recomp (main program and the code overlays) | ✅ |
| Library symbol map for the executable | ✅ |
| Port build (`dotr-headless`, `duelists`) linked against BozoEngine | ✅ |
| Boot, memory-card check, logos | ✅ |
| Opening movie (native libmpeg, its sound through SDRDRV compiled) | ✅ |
| Sound: Konami's driver compiled, libspu2 on native libsd; title music plays and sounds right (sound effects not yet checked) | 🟡 |
| Title screen and main menu (VU1 meshes, text) | 🟡 |
| Route bot: boot through the first duel (the practice duel, to its end), headless (`scripts/route_first_duel.sh`) | ✅ |
| Route bot: into the campaign, its first two duels (Weevil Underwood, Keith) won with a test cheat, back on the map (`scripts/route_campaign_first.sh`) | ✅ |
| Route bot: the whole campaign to the ending movie, the credits and the save, headless, duels won with test cheats (`scripts/route_campaign_end.sh`) | ✅ |
| Gameplay (dueling, the campaign), the stages' sky and far ground (VU1's clipper) | ✅ |
| Save states (command line and window) | ✅ |
| Memory-card saves (the save after the ending written to a card folder, Continue loads it) | ✅ |
| Linux build | ⏳ |

## Building

You need your own disc image. On Windows, from an MSYS2 UCRT64 shell with GCC, CMake and Ninja:

```bash
git clone https://github.com/TheBozos/YuGiOh_The_Duelists_Of_The_Roses_Recomp.git
cd YuGiOh_The_Duelists_Of_The_Roses_Recomp
scripts/extract_iso.sh "/path/to/your/disc.iso"   # the disc's files into game/ (checks the executable's SHA-1)
scripts/build_runtime.sh                           # builds dotr-headless and duelists
scripts/run.sh --frames 600                        # the headless runner
```

See [docs/RECOMP_NOTES.md](docs/RECOMP_NOTES.md) for how the port is made and what each stage found.

## Credits

Made by The Bozos (boubou666, Arzaroth) on [BozoEngine](https://github.com/TheBozos/BozoEngine). *Yu-Gi-Oh! The Duelists of the Roses* belongs to its
publisher and developer; this project contains none of their files.

## License

MIT, for the files in this repository (see [LICENSE](LICENSE)). The game is not included.
