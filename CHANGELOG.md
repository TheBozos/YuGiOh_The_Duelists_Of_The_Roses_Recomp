# Changelog

All notable changes for players. The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and versions follow [Semantic Versioning](https://semver.org/).

## [Unreleased]

## [0.2.6] - 2027-01-02

### Fixed
- Battles: some monsters had long thin lines running from their feet, jaws or riders to the edge of the screen. They are
  drawn whole.
- Duels: the camera dropped into the board when a battle started, and large pink, orange or blue shapes filled the screen.
- Windows: preparing the game no longer stops at "Compiling" when the PC runs out of memory. It needs about a third of
  the memory it did, starts no more compiler jobs than the free memory allows, and goes on with fewer if it still runs short.

## [0.2.5] - 2027-01-02

### Added
- The mouse plays the game: point at a menu's row, a letter, a card of the hand or of a deck, and click. On the map the
  game's hand follows the mouse, in a duel a click on a square goes there. The right button cancels, the wheel goes up and down.

## [0.2.4] - 2027-01-02

### Added
- NAME ENTRY: type your name on the keyboard. Backspace takes a letter back, Enter ends. A gamepad and the arrows pick
  letters as before.
- The keyboard's keys are listed in the launcher's Settings and the README.

## [0.2.3] - 2027-01-01

### Fixed
- The 3D view of a monster (Build Deck, a card's detail) tore the model into long spikes seen close. Monsters are whole
  at every distance.
- "Select initial deck": the decks' cards were hidden behind Simon. They are in front of him, as on a PS2.
- The launcher spoke of cheats in the game's settings, which have none.

## [0.2.2] - 2026-12-08

### Fixed
- The music skipped a little every few seconds, each time the game read the next part of the song from the disc. It
  now plays through without a break.
- On NAME ENTRY the music skipped and sounded garbled while you typed. It now plays through as on a PS2.

## [0.2.1] - 2026-12-07

### Fixed
- Widescreen: the clouds behind the story's pictures shimmered at the sides of the screen, outside the 4:3 picture,
  with a seam at its edges. They now stretch across the whole width in one piece.

## [0.2.0] - 2026-12-07

### Added
- Widescreen: a 16:9 picture with more of the map and the field at the sides, the menus and panels kept at the
  picture's edges (settings window, Video, or the game's OPTION window).
- A smooth frame rate (experimental): the monitor's refresh, with frames drawn between the game's.
- The game's OPTION window (on the map, SYSTEM panel) has Widescreen, Frame Rate and Quit Game rows under its own.

## [0.1.6] - 2026-12-06

### Fixed
- After an update, the game could still be the previous version's: Duelists Launcher's Play started the game built
  before the update until you pressed Rebuild now, and RecompLauncher did not build it again at all. That kept the
  fixes out (such as the hand's cards in 0.1.4). Play now builds the game again first (only what changed), and
  RecompLauncher rebuilds it after each update.

## [0.1.5] - 2026-12-06

### Fixed
- Battles in a duel slowed down on some PCs (the cards' fight over the pink background), and their picture and sound
  stuttered with it. The game's 3D work there now takes about a third less time.
- The field's cursor (the white frame around the chosen square) and the frames around a chosen card were missing.

## [0.1.4] - 2026-12-05

### Fixed
- The cards in your hand during a duel: their pictures were missing or smeared, and their ATK/DEF did not show. They
  now look as on the PS2.

## [0.1.3] - 2026-12-05

### Added
- **Mods**: a new tab in Duelists Launcher for fan patches that change the game's pictures, models or text, such as
  the restoration of the original Japanese card artwork. Add the `.ppf` file, press **Apply**: the launcher makes a
  patched copy of your disc and the game plays it (about a minute; your own disc image is never changed). Remove it
  the same way. Patches that change the game's code are refused, with the reason.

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
