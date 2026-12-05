# Changelog

All notable changes for players. The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and versions follow [Semantic Versioning](https://semver.org/).

## [Unreleased]

## [0.1.2] - 2026-12-05

### Added
- Linux: `YuGiOh_The_Duelists_Of_The_Roses_Recomp-<version>-linux.tar.gz`, the same launcher; the game is built with
  the system's compiler and libraries (see the README for the packages).

### Fixed
- The opening movie took up to 12 GB of memory while it played (and kept 4 GB after it): a PC with 8 GB could slow
  down or close during the intro. It now stays under 1 GB.

## [0.1.1] - 2026-12-04

### Fixed
- Marks under the message boxes' text, between its words and after its last word, and a thin line above the portraits.
- The picture's first column and row, which showed the scene through the black bands.

## [0.1.0] - 2026-12-04

The first release: Yu-Gi-Oh! The Duelists of the Roses (USA, SLUS-20515) as a native PC game, built on your PC from your own disc by **Duelists Launcher**. Nothing of the game is in the download.

### Added
- **The game, natively on PC**: the game's code and its code overlays recompiled, its sound modules recompiled, its 3D drawn by BozoEngine's renderer. The opening movie with its sound, the title, the campaign and its duels.
- The window's settings (F2): display mode, render scale, anti-aliasing, texture smoothing, controls, save states (F5 / F7).
- The game's own saves (its memory cards) kept in `%APPDATA%\YuGiOh_The_Duelists_Of_The_Roses_Recomp`.
- **Duelists Launcher**: checks your disc image (.iso, or .bin with its .cue) against the North American release, prepares the game with the bundled build kit (offline: no MSYS2, git or Python to install), starts it, offers updates. English and French.
- RecompLauncher support: the release carries a `recomplauncher.json` (the disc checked by its executable and serial, the video settings, the memory cards backed up).

### Known limits
- The campaign was played through by scripted test runs (duels won with test cheats), not by hand with a controller.
- Windows only (Linux later).
