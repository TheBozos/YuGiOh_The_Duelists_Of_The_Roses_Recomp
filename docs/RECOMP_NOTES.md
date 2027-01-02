# YuGiOh_The_Duelists_Of_The_Roses_Recomp: notes

How the port of *Yu-Gi-Oh! The Duelists of the Roses* (NTSC-U, `SLUS-20515`) is made, stage by stage, and what each
stage found. Written as the work goes, so a session can pick up cold. Addresses are EE virtual addresses in
`SLUS_205.15` unless said otherwise; file offsets are said as such.

Engine: BozoEngine **0.7.16** (release pin in `cmake/bozo_engine.json`, fetched by `cmake/bozo_engine_fetch.cmake`).

## The disc (checked 2026-12-03)

- `SYSTEM.CNF`: `BOOT2 = cdrom0:\SLUS_205.15;1`, `VER = 1.00`, `VMODE = NTSC`. Executable 2,223,064 bytes, SHA-1
  `bee9fc13d12ab2818822d905d820320fc6427f23` (checked by `scripts/extract_iso.sh`, fatal on mismatch).
- SDK libraries 2.4 era: `PsIIlibkernl2430`, `graph 2400`, `dma 2400`, `ipu 2400`, `sdr 2400`, `cdvd 2420`,
  `pad 2410`, `mc 2430` (version strings at 0x28c240..0x28f780).
- `DATA/*.MRG` (Konami archives), `MOVIE/*.PSS`, `SOUND/BGM/00..04/*.PCM` + `PCMLIST.BIN`, `SOUND/MONSTER/SEGRP.MRG`,
  `SOUND/CARD/SECTL.MRG`, `CARD00.GRP`, `SOUND/SYSTEM/SYSTEM0.GRP`, `IOP/`.
- The executable names every file it opens by full path (`\DATA\CMODULE.MRG;1` ... at 0x2cfd3d..0x2d05ea): the 76 BGM
  streams by name (from 0x2cff71), the four movies, the IOP modules.

### IOP modules (SHA-1)

| File | SHA-1 | Notes |
|---|---|---|
| `IOPRP.IMG` | `11a681fa78279e0e810972eee207796c92fbc8c6` | stock SDK kernel replacement |
| `KCEJEAST.IRX` | `8aa15149bdc85105cd347202cf55cb6d76a9dc8b` | Konami's sound driver, see below |
| `LIBSD.IRX` | `7217b6c78b233d9ad72dbd379f148ad334311b8a` | |
| `SDRDRV.IRX` | `bc24ffa9d7cb1024b3861e4d78879f026fd42d26` | libsdr server (EE `sceSdRemoteInit`): probably the movie player's sound |
| `MCMAN.IRX` / `MCSERV.IRX` | `8ed56c80d17cd32d56eb048968562dec68bba44d` / `841e9481a215f08075e16b72e4792508bc663dd4` | answered natively by the engine's libmc |
| `PADMAN.IRX` / `SIO2MAN.IRX` | `96923310982155c59888a505120b04ee911634cf` / `08adcb44bda55f861183ddd132a2054ad936b34f` | answered natively by libpad |

Load list in the executable (from 0x2d05ea): `sio2man`, `padman`, `mcman`, `mcserv`, `libsd`, `sdrdrv`, `kcejeast`,
from `cdrom0:\IOP\` after rebooting the IOP with `cdrom0:\IOP\IOPRP.IMG;1`.

## The executable and its overlays

- 835 program headers, all `PT_LOAD`; 841 sections without names (only `.shstrtab`), symbol table empty (stripped).
- Segment 0: 0x100000, filesz 0x20ff00, memsz 0x251300 (the main program). Entry 0x100008.
- Segments 1..833: vaddr **0x1e00000**, filesz 0, memsz 0x100..0x7f80 (sum 0xbde580). Segment 834: 0x1fe0000, RW,
  size 0.
- **Segment *i* (1..833) is overlay number *i***, whose bytes are in the `*MODULE.MRG` archives (below). For 732 of the
  762 overlays on the disc the ELF's memsz equals the overlay header's end - 0x1e00000; 30 differ by 0x80 (295, 683,
  684, 704, 705, ...): the disc's overlay files are not exactly what the ELF's link map says. Recompile **from the
  disc's overlay bytes**, not from the ELF's sizes.

### `CMODULE.MRG`, `BMODULE.MRG`, `MMODULE.MRG`: the code overlays (`MWo3`)

Each archive is a run of overlay images, each starting on a 0x800 boundary with a 0x80-byte header, code right after:

| Offset | Field |
|---|---|
| 0x00 | magic `MWo3` |
| 0x04 | overlay number (= ELF segment index) |
| 0x08 | load address (always 0x1e00000) |
| 0x0c | size |
| 0x10 | 0 / 0x80 / 0x100 (unknown: alignment pad or bss?) |
| 0x18, 0x1c | end address (load + memsz), twice |
| 0x20 | file name, e.g. `c006.bin` |

- `CMODULE.MRG` (32,768,000 bytes): 78 overlays, numbers 1..78, `c000.bin`..`c625.bin`; slots vary (0x8000..0x48000).
- `BMODULE.MRG` (22,380,544): 683 overlays, numbers 79..832, `b000.bin`..`b853.bin`, 0x8000 slots.
- `MMODULE.MRG` (22,380,544, the same size as BMODULE): 1 overlay, number 833, `m000.bin` (0x2c0 bytes); every other
  sector is filler (a `0x30` byte, then zeros).
- 762 overlays on the disc; 71 of the ELF's 833 numbers have none (150, 394, 699, 754..~832).
- Reading (to confirm): the file numbers 000..853 match the game's card numbers (854 cards). `b*.bin` would be per-card
  code (battle / effects), `c*.bin` per-card code of another kind (78 cards), `m000.bin` one module. Every overlay
  loads at 0x1e00000, so one is resident at a time (per kind? to check: C and B cannot both be at 0x1e00000).
- For the recompiler: 762 small code images at one address. Plan: compile each overlay as its own image with
  `--symbol-prefix` and register it with `FunctionTable::addModule` (resident identity guards the shared address);
  the loader's read from `*MODULE.MRG` tells which one is resident. To find: the loader (references to 0x2cfe80
  `\DATA\CMODULE.MRG;1`), and how the main program calls into an overlay (a fixed entry at 0x1e00080? a table?).

## KCEJEAST.IRX: Konami's sound driver

"Remote SD Driver version 1.5.0327 (C)KCE Japan EAST". 433,459 bytes, **not stripped**: `.symtab` (263 named
functions and objects) and `.mdebug` (ECOFF debug info, 0x4bda8 bytes: types and source file names). `.text` 0x130c0,
`.bss` 0x2e134.

- Imports: `sysmem` 4, 5; `intrman` 4, 5, 6, 8, 9 (`RegisterIntrHandler`, `ReleaseIntrHandler`, `EnableIntr`,
  `CpuDisableIntr`, `CpuEnableIntr`); `loadcore` 5; `sifcmd` 17, 19, 22 (its own RPC server); `stdio` 4; `thbase` 4, 6,
  20; `vblank` 8 (`RegisterVblankHandler`). **No libsd import**: it statically links Sony's **libspu2** ("PsIIlibspu2
  1600": `SpuInit`, `SpuSetVoiceAttr`, `SpuSetKey`, `SpuWrite`, `SpuAutoDMAWrite`, `SpuSetReverb*`, `_spu_t`,
  `_spu_FiDMA`, `_spu_FiAutoDMA` ...), which programs the SPU2 and DMA registers itself.
- Its own code: an SMF (MIDI) sequencer (`MidiSmfMain`, `SD_Smf*`), VAB/VAG banks (`SD_vRegistProgramBank`,
  `SD_vTransferBankBody`), sound effects by group (`SD_lStopSEByGroupAndPlay`), "EVS" sequences, AutoDMA volume and
  fades (`SD_vSetAutoDMAVolume`, `SD_vFadeInAutoDMA`: the BGM stream), the RPC command handler
  `SD_pvRemoteCommandProc` and loop `iSpuRpcMainLoopProc`, and a vblank tick `SD_iCalledByEveryVSyncToDriveSoundProgram`.
- Hardware it touches (from `lui 0xbf80/0xbf90` + offsets, an approximate scan):
  - SPU2 core 0 and core 1: KON/KOFF/PMON/NON/VMIX/ENDX (0x188..0x19a, 0x588..0x59a), transfer address and data
    (0x1a8..0x1ac), **ADMA** (0x1b0), reverb work area (0x33c..0x344, 0x73c..0x744), master/effect/input volumes
    (0x760..0x76e, 0x788..0x796), SPDIF/output config (0x7c0..0x7ca), per-voice registers through computed addresses.
  - DMA channel 4 (SPU2 core 0: 0xbf8010c0 MADR, 0x10c4 BCR, 0x10c8 CHCR), DPCR 0xbf8010f0, DPCR2 0xbf801570; channel 7
    (core 1) through computed bases; SSBUS/SPU2 delay config 0xbf801014, 0xbf801404..0x1414.
  - SPU2/DMA interrupts through `RegisterIntrHandler`.

**What it needs from the engine.** The native IRX path has no device registers by design, and its sound API is libsd.
Translated as-is this module would fault in `SpuInit`. Options:
1. Translate it with `tools/native_irx` and replace its **libspu2 layer** (about 50 functions, all named) with native
   bindings (`CompiledLibraries::bindNative`) onto the engine's native libsd and mixer: voices, key on/off, ADSR,
   pitch, volumes, reverb, SPU RAM transfers, AutoDMA (the BGM stream). Konami's sequencer and SE logic stay compiled.
   Needs from the engine: a public way for a binding to drive native libsd voices and AutoDMA, `vblank` 8
   (`RegisterVblankHandler`, not in the documented subset), `intrman` 4/5/6 (handlers: answered as completions of
   native transfers), `thbase` 20.
2. A native model of the driver's whole RPC protocol (as the engine did for 989SND). More work, no compiled code.

**Done (2026-12-03): option 1.** `tools/dotr_bozo_audio.py` relocates LIBSD.IRX (0x45a00) and KCEJEAST.IRX (0x4a500)
and translates both with the engine's `tools/native_irx` (build directory only). The native library heap starts at
0x92000, past the images. `runtime/dotr_audio.cpp` binds 31 libspu2 entries (addresses from KCEJEAST's symbol table)
to calls into LIBSD's exports, which the engine routes to its native libsd. The port starts only LIBSD and KCEJEAST
through the module loader; the game binds 0x05730601 itself.
- libspu2 maps onto libsd: entries are core | voice << 1 | param << 8; `SpuSetVoiceAttr` packs AR/DR/SR/RR/SL and
  the modes into ADSR1/2 as libspu2 does; volume modes 1..7 become 0x8000 + (mode - 1) * 0x1000 with the rate.
  `SpuWrite` is `sceSdVoiceTrans` on channel 1, `SpuAutoDMAWrite` (the BGM stream, always core 0) is
  `sceSdBlockTrans` on channel 0 (loop mode), and `SpuSetReverbModeParam` is `sceSdSetEffectAttr`.
- The disc's LIBSD has no export past ordinal 30 (no `sceSdSetEffectMode`): the binding throws if an ordinal is
  missing rather than calling 0.
- `SpuGetCore` has no caller, so it is not compiled and cannot be bound.
- **Vblank tick**: `SD_vSEInitialize` calls `RegisterVblankHandler(1, 0x30, ...)` (end of the vblank). Native frames
  have only the start phase, so the generator translates a copy of KCEJEAST with that argument made 0
  (`addiu a0, zero, 1` -> `0`, matched exactly once). The tick still runs once a frame.
- **Result** (headless, START at frame 600, `--wav`): "Remote SD Driver version 1.5.0327" starts, the bank upload
  (`SpuWrite` 0x65b20 bytes to 0xd2800) and the BGM stream (`BGM/0002.pcm`, AutoDMA from 0x92000, 0x40000 bytes,
  loop) run, and `SpuSetKeyOnWithAttr` plays notes. The recording is silent to about 6 s, then music (spectral
  flatness 0.1..0.15, harmonic peaks, L/R correlation 0.89) with 12 clipped samples in 14 s.
- Listened to (2026-12-03): the title music sounds right (pitch, tempo, volume).
- Sound effects (2026-12-04, measured, not listened to): through the menus and the story text (the first route's pad
  script, `--wav`, to frame 12,000) KCEJEAST keys voices with `SpuSetKeyOnWithAttr` (52 by frame 7200, beside the
  BGM's AutoDMA stream). In the recording each press is followed, 14-18 frames later, by a burst of sound (the
  frame's energy 5-10 times the frames before; the menu's confirm sound lasts about 20 frames, the text's blip 2),
  and the frames between presses stay quiet. `--mute` turns the sound off entirely: the WAV is then empty.
- `DOTR_TRACE_SPU=1` (or 2, more) prints the bound calls.

## Other subsystems (first look)

- **Streaming**: `sceCdStRead`/`Pause`/`Resume`/`Stat` debug strings at 0x2bcdc0..; no CDVDSTM/STREAM module on the
  disc, so the game uses libcdvd's stream API over IOPRP's CDVDFSV/CDVDMAN. The engine registers `sceCdSt*`.
- **Movies**: the SDK's mpeg sample player (`run [options] pss_file`, `sceMpegGetPicture() decode error`, "type(0:PCM
  big, 1:PCM little, 2:ADPCM)"); its sound probably goes through libsdr/SDRDRV. Check against the engine's
  `docs/specs/libraries.md` 9.8. `DUMMY.PSS` (10 MB) is in the file list beside the others: purpose unknown yet.
- **Memory card icon**: `icon00.ico`, `icon01.ico`, `icon02.ico`, `/icon.sys` (0x30f300..): the game writes the icons
  itself, probably from `DATA/ICON.MRG` (176,128 bytes).

## Boot (runtime findings, 2026-12-03)

- **Guest heap**: crt0 sets up the heap (`SetupHeap(0x1fe0000, 0x20000)`); main's first call (0x217b00) grows it with
  `malloc(0x1eff0)` and `free`. A native `free` beside the guest `malloc` left the guest heap full and main returned at
  frame 1: `free` is in `recomp/dotr_guest_names.txt` with `malloc`, `_malloc_r`, `_calloc_r` and `_free_r`.
- **Own stack**: main moves `sp` to 0x912000 (its arena starts there, 0x11e800 bytes). The main thread's stack is set
  to 0x902000..0x912000 each frame (`runtime/dotr_main.cpp`), or native handlers find no owned frame.
- **SDRDRV** (0x80000701): the movie player calls `sceSdRemoteInit` and waits for the bind. SDRDRV is compiled with
  LIBSD and KCEJEAST (`tools/dotr_bozo_audio.py`); its libsd imports are the engine's native libsd.
- **Movies**: see "Movies (2026-12-04)" below.
- **Drawing**: the game kicks VIF1 itself (0x209bac..0x209be4: QWC 0, TADR = the list, CHCR 0x145: chain, TTE, STR)
  every other `sceGsSyncV`. Lists are double-buffered at 0x780000 and 0x600000, ended by tag 0x70000000 (written at
  0x209a08). The port sees the CHCR store (`port::setStorePatch`) and reads the chain at the next `sceGsSyncV`.
- **sceGsSetDefClear** returns the packet's size in qwords (6); the game advances its packet pointer by `v0 * 16`
  (0x20a9b0). The engine's native one returns 0: the port's override calls it and returns 6. With 0 the clear packet
  was overwritten and VU1 drew garbage.
- **sceGsPutDrawEnv** is native: its A+D packet (FRAME_1 FBW 10 PSMCT16S, XYOFFSET_1 1728,1824, SCISSOR 640 x 448)
  never passes the port's VIF1 reader, so the override feeds the same registers to the port's GS model. The frame is
  640 x 448 at XYOFFSET_1's origin. The display environment: two PSMCT16S buffers, FBP 0 and 0x46.
- **Text**: the game draws its text each frame into a CT16 buffer at FBP 0x118 (block 0x2300, 640 wide), then reads it
  as a texture (TEX0 1024 x 512) for the menu labels and message boxes. The port draws that buffer into the renderer's
  auxiliary image 1 and samples it there (u, v scaled to the buffer's SCISSOR). Drawn on the screen, its clear was the
  black box over the story text.
- **Reached** (2026-12-03): logos, title ("PRESS START BUTTON"), START, main menu (NEW GAME, CONTINUE, CUSTOM DUEL,
  TRADE) at about frame 880 with START at frame 600; the earlier START / CROSS script ran on into the story's opening.
- **VU1**: 13 MPG uploads at disjoint micro addresses join into one image (2016 pairs, hash 0x7d35e2ef09447169),
  translated by `tools/dotr_vu1_gen.py`. Pair 0 is a dispatcher (`ILW.x vi1, 0(vi0)`, `JR vi1`); the boot MSCAL 0x40
  stores 48 into mem[0].x. Entries: every upload's first pair plus 0x40, 0x2090, 0x3088. E-bit delay slots may hold
  `B target` (MSCNT resumes at the target). FSAND is used.

## Movies (2026-12-04)

The player (0x242470, called by the game's wrapper 0x1a83e0 for `OPMV_US.PSS`, `EDMV_A5.PSS`, `EDMV_C5.PSS`) is Sony's
sample, as in Steambot Chronicles and Shinobido: the main loop reads (`sceCdStRead`), demuxes (`sceMpegDemuxPssRing`)
and sends the PCM to the IOP, a thread (0x2452e0) decodes with `sceMpegGetPicture`, and an idle thread (0x242cd0)
rotates the ready queue. BozoEngine's native libmpeg (FFmpeg) decodes, with the SDK's layout and callbacks
(`runtime/dotr_main.cpp`: `sdkDemux`, `sdkNodata`, `callbacksOnCaller`, `picturesAhead` 32).

- **Pictures**: the player's vblank handler (0x242190..0x242394) shows each picture over two fields: on an even field
  (GS CSR FIELD) a buffer in state 2 is flipped with the game's compiled `sceGsSwapDBuff`, then `sceGsSyncPath` and
  the first field's GIF DMA, state 1; on the odd field the same, state 0, and the buffer is given back. The player's
  loop never calls `sceGsSyncV`, so the port's frame never ended there: the game stalled with the decoder's two output
  buffers full. `runtime/dotr_movie.cpp` answers the `sceGsSyncPath` after each flip (return addresses 0x242300,
  0x242350): libmpeg's latest picture (`setMoviePictureHook`, 640 x 448) over the whole screen, and the frame ends.
  `sceGsSwapDBuff` is compiled game code, not the engine's, so it cannot be overridden and called.
- **Sound**: SDRDRV runs `sceSdInit` (resetting the SPU under KCEJEAST), master volumes 0x3fff, input volume 0x7fff on
  core 0, and a looping block transfer of the 0x6000-byte IOP buffer at 0x92000. The player fills it from a 0xc000-byte
  EE ring through `sceSdRemote` (`sceSdBlockTransStatus` 0x8100 gives the play position). `OPMV_US.PSS`'s soundtrack
  is silent for its first 18 s (checked in the file's PCM); the recording has it from 18 s into the movie to its end.
- **Result** (headless): the opening movie plays to its end (about 114 s, 30 pictures a second), then the title with
  its music: KCEJEAST plays again after the player's `sceSdInit`. START during the movie skips it to the title.
- `DOTR_TRACE_MOVIES=1` prints every 60th flip, `DOTR_SKIP_MOVIES=1` skips the movies, `DOTR_THREADS_END=1` prints each
  thread's contexts at the end (where a stall waits).
- **Memory (fixed 2026-12-05):** the opening movie took 12.3 GB by its end and 4.1 GB stayed after it (found running
  the Linux build in a 6 GB container; Windows the same). Heaptrack: `dotr::tex::decode` from the player's vblank
  handler (0x242190), which draws each picture through the GS too (a sprite, a new 2-4 MB texture per picture). The
  frame's draws (`g_pending`) were emptied only by `publish()` at sceGsSyncV, which the movies never call: every
  picture stayed pending to the movie's end. The movie's flips now drop them (`dotr::gs::dropFrame`, the movie's own
  picture is what is shown), and `g_byContent` (decoded textures by content) is capped at 512 MB as well as 2048
  textures. Now 285-752 MB through the movie, 506 MB at the title.
- The ending movies: `EDMV_A5` (the Lancastrian side) and `EDMV_C5` (the Yorkist side) play through the route bots
  (below), to their end and the title screen; `EDMV_C5` is 121 s (48 kHz stereo PCM), the credits in it.

## Route bot: the first duel (2026-12-04)

`scripts/route_first_duel.sh` plays a pad script from boot through Simon McMooran's practice duel (the game's first
duel, its tutorial), headless, fresh memory cards, no cheats: START skips the opening movie and opens the menu, NEW
GAME, the story text (CROSS every 40 frames), the name entry ("A", then START: Edt), Simon's text, "Play a Practice
Duel" (that menu enters with START), and the tutorial from about frame 7600. The tutorial is a series of lessons, each
a short duel of its own (summoning, battles, magic cards, Spellbound, terrains, the deck leader's abilities), all
driven by CROSS; it ends at about frame 49,000 and Simon talks on (more CROSS: "Select initial deck", the campaign's
start, at about frame 51,000). 52,600 frames, about 15 minutes; nine checkpoints captured. No cheats were needed.
Seen on the way, drawn right: the story's portraits over the clouds, Stonehenge and Simon, the name entry, the duel
board, the monsters' models, card art and the card details panel. Seen and not yet looked into: a few frames during the
lessons that are black or one large cyan and purple triangle (transitions between the field and a card's close-up).

## Save states and test cheats (2026-12-04)

Save states work, from the command line (`--save-state FILE --save-state-at N`, `--load-state FILE`, also with
`--hidden`) and from the window. The engine saves the EE, the IOP, memory and the libraries; the port adds a section
"dotr" (`runtime/dotr_state.cpp`): the sound (the SPU2 and Konami's driver), the texture cache's state (TEXA, the CLUT
buffer address and its slots: without them, portraits load with grey boxes behind them), VU1, and the GS writer's
registers, its pending VIF1 kick and the GIF paths. A save waits while a movie plays: the game links no
`sceMpegDelete`, so the port releases the decoder itself when the movie's caller returns (`sceGsSyncV` called from
0x1a84b8). A run loaded from a state draws the same frames as the run from boot.

Test cheats (`runtime/dotr_cheats.cpp`, off unless asked for): `DOTR_POKE=addr=value[/bytes][@first[-last]],...` writes
into RAM at each frame's end; `DOTR_DUMP_AT=frame,...` dumps the 32 MB into `DOTR_DUMP_DIR`, to diff two dumps.

Found that way, in a duel: the enemy's life points are a 16-bit word at 0x317b1a (4000, 0x0fa0, at the start), with
the enemy's deck count at 0x317a10 (40 at the start). `DOTR_POKE=317b1a=0/2@<from>-<to>` during a duel ends it: YOU
WIN, as if the LP had run out, and the win counts (the map shows 1 WIN).

## Route bot: the campaign's first duels (2026-12-04)

`scripts/route_campaign_first.sh` goes on from the practice duel: Simon's words, "Select initial deck" (START at frame
51,600: that menu, too, ignores CROSS), the story to the choice of side (CROSS every 40 frames to about frame 56,700), "Side with Lancastrians" (CROSS and START alternately
every 20 frames: START at the wrong moment opens the deck builder), the campaign map at about 61,800, UP then CROSS:
Chester, Weevil Underwood's words, and the duel from about frame 64,200 (forest terrain; our deck leader Fairy King
Truesdale). The win is the cheat above: enemy LP to 0 from frame 64,405, YOU WIN at about 64,650. After the duel, the
Graveyards Slot Machine (its reels stop with SQUARE, TRIANGLE and CIRCLE), then the map again: "Master! Choose a
destination.", 1 WIN 0 LOSS. The map then offers Lancashire (Pegasus) and Towton (Keith): RIGHT then CROSS, Keith's
words, his duel from about frame 68,100 (wasteland terrain), won the same way (the enemy LP word is at the same
address in this duel), the slot machine, the map again: 2 WIN 0 LOSS. 72,000 frames, about 21 minutes. Played by hand (START to end turns, CROSS), the duel ran
past turn 5 with no LP lost on either side: our hand and attacks need a real strategy, which the bot does not have.

## The campaign bot: to the end of the game (2026-12-04)

`runtime/dotr_bot.cpp` (`DOTR_BOT=1`, a test tool, off otherwise) is a pad input that plays the campaign from the map
on, reading the game's RAM:

| Address | Size | What |
|---|---|---|
| 0x299ed4 | byte | the map place the cursor is on (it stays on the last one when the cursor leaves it) |
| 0x299ed6 | byte | that place's index into the place names (pointers at 0x29aef0, names at 0x30f133: Brest 0, Milford Haven 1, Chester 2, Lancashire 3, Newcastle 4, Towton 5, St Albans 6, Bosworth 7, Tewkesbury 8, Exeter 9, Isle of Man 10, Stonehenge 11, Windsor 12, London 13, Canterbury 14, Dover 15, Strait of Dover 16, Boulogne 17, Amiens 18, Paris 19, Le Mans 20, Rennes 21) |
| 0x299e52 | u16[] | a duel won (1), by duel id |
| 0x299e4e | u16 | the wins count |
| 0x32a3a0, 0x32a3a8 | float | the map cursor's x and z (copies: writing them does not move it) |
| 0x317b1a | u16 | the enemy's life points in a duel |
| 0x33f576 | u16 | our deck's cost (DC): a duelist refuses a deck over his limit ("Exceeded DC Level!": the Necromancer's 795 against the starting deck's 822) |

Two modes. Advance: a 40-frame cycle of CROSS (words, menus), SQUARE / TRIANGLE / CIRCLE (the slot machine's reels),
and two short d-pad probes (right, then left just before CROSS): when the map cursor moves the way it was pushed, and
only that way, the map is up. Map: the cursor sweeps a square spiral out from where it is and the same legs back (it ends where it
began; each empty sweep twice as wide, 32 legs up to 128; a leg the map's edge stops ends at once) until it comes onto
a place whose duel is not won and was not tried, then CROSS. A place that gave no win (one that only talks, or not open yet)
is not tried again until the next win. The game reads the pad every other frame (30 a second): the bot's phases are
frame ranges. When no new place comes under the cursor for 12,000 frames, the story has gone on by itself (Seto's
scene at Stonehenge after 10 wins): back to advancing. Test cheats: `DOTR_BOT_WIN=1` holds the enemy LP at 0 (every
duel won at once, the win counts), `DOTR_BOT_DC=<n>` holds the deck cost. `DOTR_BOT_FROM=<frame>` starts it after a
pad script. Fast forward (`PS2X_FAST_FORWARD=0 PS2X_FAST_FORWARD_AT=<from>-<to>`, about 85–120 game frames a second
hidden) gives the same results.

The Lancastrian campaign as the bot played it: Weevil (Chester), Keith (Towton), Pegasus (Lancashire), Ishtar (Isle
of Man), Newcastle, Rex (Tewkesbury), the Necromancer (Exeter, with the DC cheat), duel 10, then duel 1: Seto (10 wins,
"Obtained a Rose Card"), his scene at Stonehenge, and the last duel, id 20 (11 wins: about frame 133,300 in the scripted run, 194,600 in the first one, which lost time stuck on the map). (The bot
logs duel ids, the byte at 0x299ed4, not place names.) The game then saves to
the memory card, plays the ending movie (`EDMV_A5.PSS`) and the credits, and returns to the title screen (the credits about
frames 136,000-140,000, the title by 144,000 in the scripted run). Continue on the title menu loads that save: the post-game scene at Stonehenge (Seto and Simon, the two
roses). `scripts/route_campaign_end.sh` plays it all from boot, with the memory card in a folder.

### The Yorkist side (2026-12-05)

The choice of side comes at about frame 56,700 in the same pad script ("Which side will you choose?", the menu at about
57,450, "Side with Yorkists" on top): `57500:UP/4`, `57540:START/4` ("A wise choice... Welcome to the Rose
Crusaders"). The Yorkist side's duels put the enemy in the other duelist block: its life points at 0x3177ca (0x350
before 0x317b1a); `DOTR_BOT_WIN=york` holds that one. The map opens at Stonehenge (duel id 19); the bot won Tea
(Windsor, 11), London (12), then 13, 14, 0, 16, 17, 18, 19 (Seto, 9 wins, about frame 164,700) and the last duel, 21
(Manawyddan fab Llyr, 10 wins, about 185,400). The game saves, plays `EDMV_C5.PSS` (frames 189,300-196,500: Seto's
scene before it, the credits in the movie) and returns to the title by 200,000. Two runs from the choice's state gave
the same frames. `scripts/route_campaign_york.sh` plays it from boot.

The first York runs stalled at 2 wins: the spiral only went out, so the cursor was left far out at sea and the next
spiral began there; then a long leg against the map's edge read as "the cursor does not move: not the map", with the
tried places still barred. The sweep now comes back, an edge ends the leg, and leaving the map clears the tried places.

## The player release (2026-12-04)

Shinobido_WOTN_Recomp's scheme (from TMB_Recomp and Onimusha_Recomp), adapted:

- `YuGiOh_The_Duelists_Of_The_Roses_Recomp-<version>-bozo.zip` (`tools/make_release.py`): the committed source, the
  pinned BozoEngine release, an offline build kit (`tools/make_build_kit.py`: GCC, CMake and Ninja from pinned MSYS2
  packages, `tools/build_kit_packages.json`; an embeddable Python; the SDL3 and Dear ImGui sources; a static FFmpeg
  with the MPEG-2 decoder only) and Duelists Launcher. Nothing of the game: the zip is audited for ELF, IRX, ISO9660
  content, the disc's archive and stream extensions (.mrg, .pss, .pcm, .grp...) and disc file names.
- `tools/dotr_build.py`, the build driver: verify (the image's boot executable is `SLUS_205.15`, SHA-1 checked; .iso,
  or .bin/.cue through the engine's disc reader), extract (only what the build reads: the ELF, `DATA/CMODULE.MRG`,
  `BMODULE.MRG`, `MMODULE.MRG` and `IOP/*.IRX`, 12 files, 80 MB), configure, tools, recompile, compile, stage. The
  same steps as `scripts/extract_iso.sh` and `scripts/build_runtime.sh`, resumable, with a line protocol the launcher
  and RecompLauncher (`recomplauncher.json`) read. The staged folder holds `duelists.exe`, `dotr.elf`,
  `dotr_symbols.txt`, `disc.iso` (a hard link to the player's image on the same drive, else a copy) and
  `dotr_build.json`.
- `runtime/dotr_main.cpp`: a folder with `dotr_build.json` takes `dotr.elf`, `disc.iso` and `dotr_symbols.txt` from
  beside the exe (the folder can move); `--symbols FILE`. A played game (a window shown, no pad script, no
  `--card-dir`) keeps its memory cards in the user folder (`%APPDATA%\YuGiOh_The_Duelists_Of_The_Roses_Recomp`, or
  `PS2X_USER_DIR`); `DOTR_MEMORY_CARDS=1` keeps them in memory.
- CMake: `DOTR_GUI_SUBSYSTEM` (no console, the release's build), `DOTR_FFMPEG_ROOT` (the kit's static FFmpeg, else
  `build/ffmpeg` from `scripts/build_ffmpeg.sh`, else the system's through pkg-config, as before). The movies do need
  FFmpeg: libmpeg's decoder is FFmpeg's; the release's build requires it (`BOZO_REQUIRE_FFMPEG`).
- The launcher (`launcher/`, a CMake project of its own): Shinobido Launcher without its Textures tab (the port has no
  texture packs). Windows only; the Linux code paths are kept but not built or shipped.

Checked: `tools/dotr_build.py` from the disc with MSYS2's toolchain into a fresh folder (575 s: configure 56, tools
10, recompile 1, compile 505, stage 3); the staged `duelists.exe`, moved away with the build folder out of reach,
boots `--hidden --frames 2000` into the opening movie and ends at the frame limit.
A kit made from the pins (441 MB) and a release zip made with it (140 MB, `--verify-zip` clean): unzipped, the
launcher's `--self-check` refuses a file of zeros and accepts the disc; the kit's Python and toolchain build the game
from the disc in 518 s (the static FFmpeg: no DLL beside `duelists.exe`), which boots the same way.
The pinned engine release's `docs/` (development notes naming the machine they were written on) are left out of the
zip, and `--verify-zip` refuses them; the build never reads them. The zip remade so (138 MB) scans clean.
Since then (2026-12-04):
- 0.1.0 and 0.1.1 published by the release workflow (tag `v*`: a draft with the player zip, the toolchain's source zip
  and their checksums; checked, then published). The launcher played end to end by hand: window, preparation, play.
- **The disc**: Redump's only entry for SLUS-20515 (disc 3736, USA, 1.00) has the same size, CRC-32 (c79d9a51), MD5
  (ca838dae26ff750936c0814d1c2d33f1) and SHA-1 (68a2febf33e55a2ac7e925e219e73d3612ae2335) as the image used here.
- **.bin / .cue**: a MODE2/2352 image made from the ISO (2,426,398,464 bytes) passes the launcher's disc check as the
  .cue and as the .bin alone; the 0.1.1 kit prepares the game from the .cue (561 s), its `disc.iso` has Redump's
  SHA-1, and the game boots to a main menu identical to the development build's.
- **Update**: a copy of a 0.1.0 install (built, played) with `--update-now`: the launcher found 0.1.1 on GitHub,
  downloaded it, `apply_update.py` installed it (the running exe set aside as `.dotr-old`), the launcher started again;
  the next start deleted the old exe. Rebuilt (699 s), the game is 0.1.1 at the tag's commit and draws Simon's scene
  as the development build does (no difference).

## Linux (2026-12-05)

Built and run in Docker (Ubuntu 24.04, GCC 13: the TMB port's `tmb-linux:24.04` image, Docker's data on D:; the
Ubuntu WSL disk is on C:). The launcher (`platform_linux.cpp`), `dotr_build.py`'s Linux path and
`make_release.py --linux` came with the release scheme; the release workflow's `linux` job is Amplitude_Recomp's
(Ubuntu 22.04: the launcher runs on older glibc), its archive attached to the same draft.

- **Memory**: a compiler job on the generated code takes up to about 3 GB (the overlay units). The first build, one job
  per core (16), ran Docker's 16 GB VM out of memory: the engine died, the client hung silently. 6 jobs in 10 GB
  were killed too. `dotr_build.py` on Linux now runs no more jobs than the free memory (or a container's cgroup limit)
  allows at 3 GB each (`default_jobs`); `--jobs` overrides it. A player's 12 GB container got 4. Windows had no limit until
  after 0.2.5 (issue 6, "Compiling failed"; 4 jobs ran a 32 GB PC with other programs open out of memory here). Since then:
  the 762 overlays are in 96 batches instead of 16 (the compiler's peak 1.25 GB instead of 3.5, the time the same), both
  systems allow 1 GB a job, and a compile that still runs out of memory goes on with half the jobs (`cmake_build_targets`).
- **Same game**: headless under Xvfb (Mesa llvmpipe, 60 frames a second), the Linux and Windows builds end the opening
  movie at frame 6000 with the same 32 MB of game RAM, byte for byte, and the same picture.
- **The release as a player has it**: `make_release.py --linux` (0.1.2-test): 11.3 MB, 2426 entries, the launcher 5.9
  MB needing only libc and libm; audited, no personal strings. In a fresh container, unpacked under `Jérôme Games`: the
  workflow's smoke checks (the audit, the checksum, `--check` refusing a file of zeros, the launcher's `--version` and
  `--self-check`), then `dotr_build.py` from the disc as the launcher runs it (19.5 min, 4 jobs), and the game it made
  plays to the title screen.
- Not checked yet: the launcher's window on a real Linux desktop (the file dialog, Play), and Update on Linux
  (`apply_update.py` reads the .tar.gz).

## Mods: disc patches (2026-12-05)

Asked for in issue 1: the "JP Artwork" patch (`JP Artwork Patch.ppf`, PPF 3.0 by PPF-Studio, 79 MB, 4,798,987
records, no block check) that restores the Japanese card pictures and 3D monsters. It rewrites only
`DATA/PICTURE.MRG` (96 card pictures; the file is 18,432-byte entries, entry n is card number n) and
`DATA/MONSTER.MRG`, in place, at the same sizes; the executable and the code overlays are untouched. The game reads
both files from the disc image while it runs, so the port needs no rebuild for it.

- **In the game**: the same state and pad script on the original disc and on the patched one, each card of the
  starting deck opened in the Build Deck screen: 37 cards identical, three different, all three on the patch's list
  (Petit Angel #376 has its halo, Rose Spectre of Dunn #648, Arlownay #653 without the red cloth), and Arlownay's 3D
  view differs (the model's texture). The deck screen loads every picture when it opens: a state saved inside it
  keeps the pictures of the disc it was made on, so a comparison starts before it opens (the London map state).
- **The launcher**: a Mods tab (Add a patch..., Remove, Apply). `dotr_build.py --check-patch` answers before a patch
  joins the list; Apply runs the build with `--patch` for each, in order. Only the stage step runs again (its key has
  the patches' stamps): it copies `disc.iso` to `disc_patched.iso` and applies the patches to the copy (25 s for this
  one); without patches the copy is removed (4 s). `disc.iso` is often a hard link to the player's own image, so it is
  never written. The game (`useStagedFolder`) and the launcher (`--iso`) play `disc_patched.iso` when it is there.
- **Refused**: a patch that changes the build's inputs (the executable, `SYSTEM.CNF`, the code overlays, the IOP
  modules: the port is compiled from the original code), one that writes past the image's end or mostly outside the
  disc's files (made for a .bin), one whose PPF block check differs, and IPS, xdelta and BPS files (not read yet).
- **Tested** on a 0.1.2-test release unpacked under `Jérôme Games`: prepared (862 s), the patch applied by the build
  driver as the launcher runs it, the release's game started alone showing the three cards as the patched disc does
  (no pixel different), the patch removed and the original art back. The Mods tab's layout from `--screens`; the
  launcher compiled on Linux. Not done: clicking through Add and Apply in the window, and the patched 3D model against
  PCSX2.

## Comparisons

PCSX2 is installed on this machine and the other ports compare against it (DC, Onimusha, TMB). It opens a window:
announce it first, keep it short.

`tools/pcsx2/` (from Call_Of_Duty_World_At_War_Recomp, which took it from the BOFDQ and Shinobido ports) boots the
disc in PCSX2 from its own data folder (`DOTR_PCSX2_DATA`: BIOS and settings, Pad 1 on a ViGEm virtual pad hidden by
HidHide, PINE on slot 28015), presses a pad script once PCSX2's picture matches one of the port's captures, captures
the window with PrintWindow, and (`--pine-watch ADDR:LEN,...`, `--pine-from FRAME`) reads guest RAM through PINE at
each capture. `compare.py` pairs the two sets of pictures by content.

The opening matches (title, logos, the Simon scene's words: mean difference 2–10) except the stage's sky.
The main menu's fade-in matches too (3.5). The menu once settled has no PCSX2 picture yet (PCSX2's script pressed
earlier); by eye it is right (the four entries, NEW GAME lit, the title dimmed behind).

### The missing sky (fixed 2026-12-04: two VU1 translation bugs)

At Stonehenge (Simon's scene, the name entry behind it, Seto's scene later) PCSX2 showed a purple cloud panorama with
distant hills; the port showed black, and the ground ended in a disc. The game sends the same frame in both (PCSX2's
VIF1 list, read through PINE: the same 418 tags, the same CALL and REF targets, the same model bytes). The flat
512x512 batch first suspected is a ring of ground, flat in PCSX2 too (raised there through PINE, it moved and the
clouds stayed). PCSX2's per-draw dump (software renderer: `DumpGSData`, `SaveTexture`, `SaveInfo`; its frame numbers
count the game's 30 frames a second, the Simon scene is near frame 3,700) named the sky: a band of triangle strips
(TEX0 `2014600621312340`, 256x256 clouds) drawn by VU1's second routine (dispatch 0x1a4, code at 0xd20), the one
that culls against the view frustum and clips.

- That routine marks a vertex ADC (no triangle) when its clip flags say outside, or when `FSAND vi2, 0x2` (the
  status S flag) says it is behind the near plane: S from `SUB.z vf31, vf2, vf1` at 0xf08, read at 0xf28. The status
  flags are seen 4 cycles late, as the MAC flags are; the translation read them at once, the sign of the MADD at 0xf20,
  and culled nearly every vertex. `tools/dotr_vu1_gen.py` now keeps a status pipe beside the MAC pipe.
- The triangles that cross the frustum's sides are counted into mem[90]; after its kick the routine branches
  (`BNE vi1, vi0` at 0x1060, delay slot `vi1 = 0x35c`) to 0x1078, whose `JR vi1` goes to the clipper at 0x1ae0. The
  pair at 0x1078 is also the delay slot of the E bit at 0x1070, and the translation ended the program there on every
  path: the clipper never ran. The end is now taken only when the E bit ran (`ending`).

The ground no longer ends in a disc either (the same clipper draws the far ground). `DOTR_VU1_DUMP=<dir>` writes VU1's
data memory at each MSCAL (`call_<n>_k<kicks>.bin`) and XGKICK (`kick_<n>_<qword>.bin`), the first 200 kicks or
`DOTR_VU1_DUMP_MAX`; `DOTR_GS_TRACE=1` lists every batch closed; `tools/pcsx2/pcsx2_capture.py --pine-poke FILE
--pine-poke-at FRAME` writes guest RAM once. A first PCSX2 dump run (hardware renderer, every draw's frame buffer
saved) ended in a Windows bugcheck (0x1000007E); the software renderer with textures and draw info only was fine.

### Marks under the text, the first column and row (fixed 2026-12-04)

Seen in the released 0.1.0 (960 x 720 window): a dotted line under each line of the message boxes, marks between the
words and a bar after the last one, a thin line above the portrait's frame, and the window's first column and row
showing the 3D (or the clear) through the black bands. PCSX2 shows none of them.

- The message text is a PSMT4 texture at TBP 0x2340 (640 wide, 1024 x 512), each line 22 texel rows (22..43 for the
  first, half a texel in: v 22.5..44.5); the next line starts at row 44. Each line is drawn as a **four-vertex triangle
  strip** (PRIM 0x15c), not a sprite, so `holdToSprite` never held it to its rows: magnified 1.6 times, its last
  window rows read row 44. `pairedTriangle` now takes two triangles in a row (list, strip or fan) that make one
  axis-aligned rectangle, its texture coordinates following x and y, and holds them as a sprite. The line above the
  portrait went with it.
- The pixel-corner move (+0.5 GS pixel, `toVertex`) left the window's column and row 0 uncovered at 960 x 720 (their
  centres are a third of a GS pixel in). Sprites and those rectangles (`inSprite`) at or past the screen's left or top
  edge are not moved there; 3D triangles still are (moving only some of their corners would skew them).
- Checked against the published build over the first route (menu, story, name entry, Simon, the duel at 7700, 9000,
  11,900): besides the text, column 0 and row 0, the differences are sub-texel (the title's logo tiles, a filtered
  background: mean 3 levels).
- `DOTR_GS_TRACE` prints the PRIM register at each batch's close (the next primitive's, the one that closed it);
  `DOTR_DRAW_VERTS` prints the batch's held UV rectangle.

### The duel hand's cards (fixed 2026-12-05)

Reported on 0.1.2 (RecompLauncher feedback): the hand's cards unreadable. The port showed the frames only, or the
pictures with an empty lower panel: no ATK/DEF. PCSX2 shows the whole card.

- Each hand card is composed in GS memory at FBP 0x118 with **FBW 5** (CT16, scissor 320 x 448, Z16; the card in its top-left 120 x 180), then drawn on
  screen from it (TEX0 TBP 0x2300, TBW 5, REGION_CLAMP to 120 x 180), five times a frame. The text uses the same
  memory at FBW 10. The card buffer is now an image of its own (`kCardImage`): sharing the text's image cleared it
  at each size change, ten times a frame.
- **The cards held to one row**: REGION_CLAMP's bounds were applied raw to the sampled image, whose V is flipped
  (uvMap {1,0,-1,1}). `toSampledImage` scales them to the image and flips them, in `openBatch` and `holdToSprite`.
- **No ATK/DEF**: the labels and digits (a T4 texture at 0x2c00) are drawn at Z 0xfffffb into a 16-bit Z buffer,
  where the GS keeps 0xffff; unclamped, they failed the depth test against the clear. `toVertex` clamps Z to 0xffff
  for PSMZ16 / PSMZ16S.
- **See-through digits**: CT16 keeps one alpha bit, and FBA_1 = 1 forces it on; sampled with TEXA TA1 0x80, the
  card reads opaque. The port now keeps FBA_1/FBA_2 (0x4a/0x4b); a card buffer drawn with FBA since its last upload
  is sampled without its alpha.
- Checked against PCSX2 on the practice duel's tutorial hand (the same five cards: frames, pictures, stars, ATK/DEF
  alike; the port only sharper). The dialog, the field, the story and the map are pixel-identical to before.
- PCSX2 driven by a pnach cheat over scePadRead (0x192b38) instead of the virtual pad, which dropped most START
  presses: a port pad script plays unchanged (the reads line up with the port's frames).

### Slow battles (fixed 2026-12-06)

Reported on 0.1.4: "visual and sound bugs during battle phase" (Ryzen 7 5700X, Radeon RX 6800). The player's log has no
error, but stretches of 34-47 game frames a second: the game falls behind, and its picture and sound with it. The
battle itself matches PCSX2 (the tutorial's battles: the cards, the fades are the
game's; its pink and blue backgrounds were not, see "The camera in the board when a battle starts": PCSX2 has that bug too).

- Uncapped (`PS2X_FAST_FORWARD=unlimited PS2X_FAST_FORWARD_AT=0-100000`, `--hidden`), the tutorial runs at 100-170
  game frames a second on a Ryzen 7 7800X3D, but its battle close-ups (frames 12,485-12,753 and 13,397-13,539 of the
  practice duel's pad script) at 64-70: a slower core falls under 60 there.
- Everything is on one thread (the game, VU1, the GS writer). Sampled (a thread suspended about 500 times a second,
  its RIP against `nm`), half of it was `dotr_vu1_main`, every FMAC operation through the exact path with its MAC and
  status flags. The flags are read in six places (FSAND `& 2`, the sign, 4 pairs after a `SUB.y`), but three of those
  loops start at the SUB itself: a branch target in the reader's window, so `tools/dotr_vu1_gen.py` kept the whole
  program exact. A target exactly 4 pairs back whose pair sets the flags itself is now accepted: 30 operations stay
  exact, 1061 take the flag-free path (`fast_*`, dotr_vu1.h).
- The battle close-ups now run at 93-98 uncapped (`dotr_vu1_main` a quarter of the thread; next: the VIF unpacks, the
  GS writer, texture uploads). Over 130 captures of the tutorial's battles, 124 are identical; the other 6 are the
  same scenes a frame or two apart (a fade, the text box sliding in).

### Lines and points (fixed 2026-12-06)

A full pass of the first-duel route against PCSX2 (the port captured every 60 frames, PCSX2 every second, driven by
the same pad script through a pnach cheat; pairs found by the closest small grey picture within a window) found one
difference besides timing: the field's cursor (the white frame around the chosen square) and the red and white frames
around a chosen card were missing. `kickVertex` drew triangles, strips, fans and sprites, but not PRIM 0 (points), 1
(lines) or 2 (line strips). Each line is now two triangles one pixel wide (across its long axis), a point a one-pixel
square; flat shading takes the last vertex's colour. The dialog, story and map pictures do not change; the field and
hand gain the frames, as in PCSX2 (in the hand, the cursor's frame shows behind the cards there too).

Seen in both and taken then for the game's own: the battle backgrounds' colours changing from battle to battle, the zoomed
field tiles. It was the camera inside the board, an emulator's bug as well as the port's (see below). Not compared: the sound (PCSX2's is not recorded by the capture tool).

### The mouse (issue 2, 2027-01-02)

`runtime/dotr_mouse.cpp`, whose header lists each screen: the address its pad tests return to (every button is asked through
0x203a40), and its cursor. An SDL event watch in `dotr_main.cpp` puts the pointer on the 640 x 448 picture; once a frame the
screen's handler writes its cursor, or walks it with the d-pad, and adds presses over the pad's. Nothing happens while the mouse
rests: the pad and the keyboard keep the cursor.

- A screen must be known by a test it always makes: Build Deck asks other buttons on its DECK side, a stopped reel's is gone.
- The map's hand is tested by its fingertip (0x1ed0000), against the towns and the SYSTEM icons (boxes at 0x298260) alike.
- The duel's squares: the view's matrix at 0x32a2a0, 50 a square. The camera follows the cursor, so they are clicked, not pointed at.
- Widescreen: the 2D pieces are narrowed about an anchor (`adaptWide`); each drawn piece is noted, and the pointer over one
  is put back where the game drew it. The 3D needs nothing, its matrix is the wide one.
- `input::config()` takes the config's lock itself: call it before locking `configMutex()`.

Tests without a mouse: `DOTR_MOUSE="<frame>:<x>,<y>[L|R|M|u|d] ..."`; `DOTR_MOUSE_TRACE=1` prints each screen's tests and the
clicks. WM_MOUSEMOVE posted to the hidden window moves the pointer; a posted click lands where the real mouse is. The pad
script's d-pad also pushes the left stick, which scrolls Build Deck's other list.

### Names typed on the keyboard (issue 2, 2027-01-02)

`runtime/dotr_names.cpp`. NAME ENTRY is menu state 0x2738 of the function holding 0x2391bc; its cursor, letter in
flight, length and letters are fixed globals at 0x1ed53c3..0x1ed53f3 (the file's header lists them). Every button is asked through
0x203a40, so the port overrides that test and answers it by return address on this screen only: a typed letter moves the
cursor to its cell and answers the ✕ test. The keys come from an SDL event watch in `dotr_main.cpp`, by the player's
layout; while one is down the screen does not see the pad (X, C, V, Z... are also buttons).

Tests without a keyboard: `DOTR_TYPE=<text>` (`<` Backspace, `>` Enter), or WM_KEYDOWN posted to the hidden window with
`PS2X_INPUT_BACKGROUND=1` (a posted Shift does not hold: SDL lets go of one that is not really down).

### Models torn close up, cards behind Simon (fixed 2027-01-01: issues 4 and 5)

- **The deck builder's 3D view** (TRIANGLE on a card, twice) tore the skinned parts of a model along the screen's
  diagonal, the more the closer; the parts on one bone (the face) were right. VU1's weighted loops (0x3298, 0x3b50)
  issue `DIV` 1/w (0x34b0, 0x3d88), then a second `DIV` 6 pairs later for the attenuation (0x34e0, 0x3db8), and read Q
  for the position just after. The divider takes 7 cycles: on the PS2 the second `DIV` waits for the first, whose result
  is then in Q. The translation overwrote the pending result, and each vertex was projected with the 1/w of the one
  before: an error of 2048 * (w / w' - 1) in x and in y alike. `tools/dotr_vu1_gen.py` now puts the pending result in Q
  at a pair that issues a `DIV` / `SQRT` / `RSQRT` (and P at an EFU one); `tools/dotr_vu0_pairs.py` too.
- **"Select initial deck"** draws the cards after Simon at the same Z (0xfffff8), Z >=, but with STQ at Q 0.001 where he
  has UV (Q 1). The renderer multiplies a vertex by 1 / Q and the GPU divides it back: the cards' depth came out a step
  behind, and every pixel where something was drawn before them failed. A triangle with one Z and one Q (flat: no
  perspective, its coordinates divided already) now goes to the renderer with Q 1 (`triangle`, runtime/dotr_gs.cpp).

### The long thin lines from the monsters in battle

- The first vertex of some strips was thrown to the edge of the GS's coordinates (y 4095.94, or 0, 0). VU1's weighted
  routine (0xaa0..0xcc8) runs its first bone with a zero weight over what the last packet left in vf7 and vf11 (0xb58,
  0xb68), and counts on 0 times anything being 0. Those bits can read as a NaN in the host's floats: 0 * NaN is NaN, and
  `fastRange` made it the largest magnitude. The fast arithmetic (`fast_*`, dotr_vu1.h) now holds its operands to the
  PS2's range too (`fastOperand`), not only its results.
- Checked by running a battle frame's VIF1 chain from a save state outside the game: 17 stray triangles before, 0 after,
  the 19,720 triangles' screen positions the same as with the exact arithmetic (bozo/ops_vu0.h) everywhere.
- The operands' clamp is two integer minimums (SSE4.1, the VU1 programs' file only): as six SSE2 operations it took 10 to 20%
  of the tutorial's speed uncapped (113 game frames a second without it, 98 so, 112 now). The same for all 2^32 values.

### The camera in the board when a battle starts

- lSzDuel_LockCamera2 and Ta_GetStdTopDownView set the camera's pitch to 0x4000 (straight down), and SzDuel_Act lets the
  tilt reach it. The camera then dropped into the board. `tools/dotr_prepare.py` (`camera_fix`) makes it 0x3800 in those
  five places, as the Redux II mod does for PCSX2 (batzpup's DotrModdingToolRedux, "Emulator Camera Fix"). Likely cause:
  rounding at exactly a quarter turn; the step that goes wrong was not traced, and fixing it there would keep the
  original angle.
- Checked on the tutorial's two battles (36 captures, frames 12,440-13,555 of the practice duel's pad script): the large pink
  shapes of frames 12,725 and 13,525 are the board seen from above again, 24 captures are identical.

## Stages

1. Extract the disc (`scripts/extract_iso.sh`), check the executable. Done read-only; SHA-1 verified.
2. Code images: main ELF, 762 overlays, KCEJEAST.IRX. Mapped above; the overlay loader and call convention to find.
3. Symbol map (`scripts/symbols.sh <reference.elf>...`).
4. Recompile with bozo-recomp: main program, then the overlays as separate images.
5. Runtime: boot to a stable idle, then graphics, sound (KCEJEAST), movies, input, memory cards.
6. Headless route bot (first duel, with cheats to get through), player zip, launcher (see the player release above).
