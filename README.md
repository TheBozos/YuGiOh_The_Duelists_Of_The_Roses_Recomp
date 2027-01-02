<img src="docs/branding/dotr_banner.png" alt="Yu-Gi-Oh! The Duelists of the Roses, native PC port by The Bozos" width="100%">

<div align="center">

# YuGiOh_The_Duelists_Of_The_Roses_Recomp

**A native PC port of *Yu-Gi-Oh! The Duelists of the Roses* (NTSC-U, `SLUS-20515`), made by statically recompiling the game's PlayStation 2 code to C++. For Windows and Linux.**<br>
Built on [BozoEngine](https://github.com/TheBozos/BozoEngine), The Bozos' own toolchain: the game's EE code recompiled to C++, every library and kernel call it makes answered by native code. No PS2 hardware model at any level: no GS, VU, VIF/GIF, DMA, IOP or SPU2.

![Platform](https://img.shields.io/badge/platform-Windows%20%7C%20Linux-1b8cff)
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
| Sound: Konami's driver compiled, libspu2 on native libsd; the title music sounds right, the menus' and text's sound effects play on each press (in a recording) | ✅ |
| Title screen and main menu (VU1 meshes, text), matching PCSX2 | ✅ |
| Route bot: boot through the first duel (the practice duel, to its end), headless (`scripts/route_first_duel.sh`) | ✅ |
| Route bot: into the campaign, its first two duels (Weevil Underwood, Keith) won with a test cheat, back on the map (`scripts/route_campaign_first.sh`) | ✅ |
| Route bot: the whole campaign to the ending movie, the credits and the save, both sides (Lancastrian `EDMV_A5`, Yorkist `EDMV_C5`), headless, duels won with test cheats (`scripts/route_campaign_end.sh`, `scripts/route_campaign_york.sh`) | ✅ |
| Gameplay (dueling, the campaign), the stages' sky and far ground (VU1's clipper) | ✅ |
| Save states (command line and window) | ✅ |
| Memory-card saves (the save after the ending written to a card folder, Continue loads it) | ✅ |
| Player release: Duelists Launcher, the offline build kit, `tools/dotr_build.py`, `tools/make_release.py`; 0.2.5 published (Windows and Linux) | ✅ |
| Linux build and release (`-linux.tar.gz`): prepared from the disc and played headless in a container; the same game RAM as Windows, byte for byte | ✅ |

## Play (the release)

1. Download `YuGiOh_The_Duelists_Of_The_Roses_Recomp-<version>-bozo.zip` from the
   [releases](https://github.com/TheBozos/YuGiOh_The_Duelists_Of_The_Roses_Recomp/releases) and check its SHA-256
   against the release page (`Get-FileHash` in PowerShell).
2. Unzip it anywhere except Program Files (about 10 GB free) and start **Duelists Launcher.exe**.
3. Select your disc image of the North American release (`SLUS-20515`: a .iso, or a .bin with its .cue), **Prepare
   the game** (once: the game is built on your PC from your disc with the bundled tools, offline), then **Play**.

Nothing of the game is in the download. Saves (the memory cards) and settings stay in
`%APPDATA%\YuGiOh_The_Duelists_Of_The_Roses_Recomp`. The launcher offers updates.

**Keyboard.** The whole game plays on the keyboard, as well as on a gamepad. The keys, all changeable in the settings
window (F2, controls):

| Key | PS2 button | | Key | PS2 button |
|---|---|---|---|---|
| Arrows, or W A S D | D-pad, left stick | | Q / E | L1 / R1 |
| X or Space | ✕ | | Left / right Shift | L2 / R2 |
| C or Esc | ○ | | F / G | L3 / R3 |
| Z or keypad 0 | □ | | Enter | START |
| V or keypad 1 | △ | | Tab | SELECT |
| I J K L | Right stick | | `` ` `` (held) | Fast forward |

They are named by their place on a US keyboard: on an AZERTY one, W A S D are Z Q S D. On **NAME ENTRY**, type the name:
Backspace takes a letter back, Enter ends. F2 opens the settings, F5 / F7 save and load a save state, F11 or Alt+Enter
is full screen, F12 a screenshot.

**Mouse.** Point and click: the left button confirms, the right one cancels (○), the wheel goes up and down, the middle one
shows a card's detail (△).

| Where | What the mouse does |
|---|---|
| Title, NAME ENTRY, OPTION, HELP, questions | The row, letter or answer pointed at is the chosen one; click to take it |
| Map | The game's hand follows the mouse; the map scrolls at the picture's edges; the SYSTEM icons can be clicked |
| Build Deck | Point at a card, click to move it; MOVE, DETAIL, LEADER, the order's arrows and EXIT can be clicked |
| Duel, the hand | Point at a card, click to play it |
| Duel, the field | Click a square to go there, click it again to confirm |
| Duel, the buttons' list | Each line at the bottom of the screen can be clicked |
| Slot machine | Click a reel to stop it |

A mouse button or movement given to a PS2 button in the settings window (F2, controls) turns this off.

**Options.** On the map, the SYSTEM panel's **OPTION** window has the port's rows under the game's own:
**Widescreen** (On: a 16:9 picture, the menus kept at its edges), **Frame Rate** (Smooth: the monitor's refresh, the
frames between the game's drawn in between; experimental) and **Quit Game**. ✕ applies them, ○ leaves them as they
were. The same video settings, and more, are in the settings window (F2, Video).

**Mods.** Fan patches that change the game's data (card pictures, 3D models, text), such as the original Japanese
artwork restoration, go in the launcher's **Mods** tab: **Add a patch…** (a `.ppf` made for the North American
`.iso`), then **Apply**. The launcher makes a patched copy of your disc in the game folder (about a minute and 2 GB)
and the game plays it; your own disc image is never changed, and removing the patch puts the game back as it was.
Patches that change the game's code are refused (the port is compiled from the original code). From the command
line: `python tools/dotr_build.py ... --patch <file.ppf>`.

**Linux.** Download `YuGiOh_The_Duelists_Of_The_Roses_Recomp-<version>-linux.tar.gz` and check it (`sha256sum`). It
holds the same launcher (`duelists-launcher`), the code and the SDL3 and Dear ImGui sources, but no compiler: the game
is built with your system's. Install GCC, CMake, Ninja, pkg-config, Python 3, FFmpeg (`libavcodec`, `libavutil`), and
the X11 or Wayland, OpenGL and audio development files; on Debian or Ubuntu:

```bash
sudo apt install build-essential cmake ninja-build pkg-config python3 libavcodec-dev libavutil-dev libx11-dev \
  libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev libxtst-dev libxfixes-dev libxkbcommon-dev \
  libwayland-dev libdecor-0-dev libegl-dev libgl-dev libpipewire-0.3-dev libpulse-dev libasound2-dev libudev-dev
```

On Fedora, Arch or openSUSE, **Prepare the game** names the packages when one is missing. Then `tar xzf` it anywhere
with about 10 GB free, run `YuGiOh_The_Duelists_Of_The_Roses_Recomp_Bozo/duelists-launcher`, select your disc image,
**Prepare the game**, then **Play**. Preparing needs about 3 GB of memory per compiler job: it runs as many as the free
memory allows (`--jobs` overrides it). The disc picker is your desktop's file dialog (xdg-desktop-portal) or zenity.
Saves and settings are in `~/.local/share/dotr-recomp`; Update installs the next Linux release.

[RecompLauncher](https://recomplauncher.com) can install the download too (`recomplauncher.json`). What changed in
each release: [CHANGELOG.md](CHANGELOG.md). How a release is made: `tools/make_release.py`, `tools/make_build_kit.py`,
`.github/workflows/release.yml` and [docs/RELEASE_CHECKLIST.md](docs/RELEASE_CHECKLIST.md) (Shinobido_WOTN_Recomp's
scheme, from TMB_Recomp and Onimusha_Recomp; the launcher in `launcher/`, the build driver `tools/dotr_build.py`).

## Building

You need your own disc image. On Windows, from an MSYS2 UCRT64 shell with GCC, CMake and Ninja:

```bash
git clone https://github.com/TheBozos/YuGiOh_The_Duelists_Of_The_Roses_Recomp.git
cd YuGiOh_The_Duelists_Of_The_Roses_Recomp
scripts/extract_iso.sh "/path/to/your/disc.iso"   # the disc's files into game/ (checks the executable's SHA-1)
scripts/build_runtime.sh                           # builds dotr-headless and duelists
scripts/run.sh --frames 600                        # the headless runner
```

The release's way, from the disc image to a game folder in one command (verify, extract, configure, recompile,
compile, stage; the same steps as the two scripts, resumable):

```bash
python tools/dotr_build.py --disc "/path/to/your/disc.iso" --out /path/to/work   # the game in /path/to/work/Duelists
```

On Linux the same commands run with the system's GCC, CMake, Ninja and FFmpeg (the packages above).

The launcher is a project of its own: `cmake -S launcher -B build/launcher -G Ninja && cmake --build build/launcher`.

See [docs/RECOMP_NOTES.md](docs/RECOMP_NOTES.md) for how the port is made and what each stage found.

## Credits

Made by The Bozos (boubou666, Arzaroth) on [BozoEngine](https://github.com/TheBozos/BozoEngine). *Yu-Gi-Oh! The Duelists of the Roses* belongs to its
publisher and developer; this project contains none of their files.

## License

MIT, for the files in this repository (see [LICENSE](LICENSE)). The game is not included.
