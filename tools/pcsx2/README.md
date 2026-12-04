# PCSX2 references

Tools that run the player's own disc in PCSX2 next to the port, to compare pictures and RAM. Adapted from the
Call of Duty: World at War port (which took them from the Breath of Fire: Dragon Quarter and Shinobido ports).

- `pcsx2_capture.py OUTDIR`: boots the disc in PCSX2 from its own data folder, presses a pad script once PCSX2's
  picture matches one of the port's captures (`--start-after IMAGE --script SCRIPT`, optionally `--tap START` until
  then), and captures the window every `--every` seconds. `--pine-watch ADDR:LEN,...` (hex) reads guest RAM through
  PINE at each capture into `OUTDIR/pine.txt`, from `--pine-from FRAME` on. `--pine-poke FILE --pine-poke-at FRAME` writes guest RAM once
  (`ADDR SIZE VALUE` lines, hex address and value).
- `pcsx2_route.py ROUTE OUTDIR`: steps through menus, each step waiting for a picture of the port's.
- `compare.py`: pairs PCSX2 captures with the port's by content and makes a side-by-side sheet.
- `vpad.py`: a ViGEm virtual pad hidden by HidHide (no focus taken, no key injection); `pad_script.py`: the port's
  pad-script form; `pine.py`: PCSX2's PINE link.

Needs:

- `DOTR_ISO`: the disc image. Default: the ISO next to the repository.
- `DOTR_PCSX2_DATA`: a PCSX2 data folder of its own (BIOS, settings, Pad 1 bound to the virtual pad, PINE enabled on
  slot 28015, or `DOTR_PINE_PORT`), so the shared PCSX2 settings are never changed.
- `VPAD_VIGEM_CLIENT`: the path of `ViGEmClient.dll`.

PCSX2 opens a window. No game data is kept here.
