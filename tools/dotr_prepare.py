"""The image bozo-recomp translates and the runner loads, made from the player's SLUS_205.15.

The disc's executable has 835 program headers: the main program (0x100000, filesz 0x20ff00, memsz 0x251300), 833 empty
ones at 0x1e00000 (the code overlays' link view: their bytes are in DATA/*MODULE.MRG, see tools/dotr_overlays.py) and an
empty one at 0x1fe0000. Its 841 section headers have no names and one of them, flagged WAX, covers the whole program,
data included. The prepared image keeps the main program only, with sections that say what is code:

  .text    0x100000 .. 0x286980   EE code (the last function returns at 0x28695c, zero padding follows)
  .vutext  0x286980 .. 0x28a800   VU microcode (upper NOPs 0x2ff every pair): not R5900 code, not executable here
  .data    0x28a800 .. 0x30ff00   data (it holds the libkernel's kernel-mode patch code at 0x28c258.., run in kernel
                                  space by the BIOS, not by the game: data to us)
  .bss     0x30ff00 .. 0x351300

  python -I tools/dotr_prepare.py <game>/SLUS_205.15 <out>.elf
"""
import hashlib
import struct
import sys

SHA1 = 'bee9fc13d12ab2818822d905d820320fc6427f23'
BASE, FILESZ, MEMSZ, ENTRY = 0x100000, 0x20ff00, 0x251300, 0x100008
TEXT_END, VU_END = 0x286980, 0x28a800

EHDR = struct.Struct('<16sHHIIIIIHHHHHH')
PHDR = struct.Struct('<8I')
SHDR = struct.Struct('<10I')


# The duel's camera looks straight down (0x4000, a quarter turn) when a battle starts, in the top view and at the end of its
# tilt. At exactly that angle it dropped into the board here; the likely cause is rounding (the exact step was not traced).
# 0x3800 (78.75 degrees) avoids it: the addresses and the value are those of the "Emulator Camera Fix" in
# batzpup's DotrModdingToolRedux, which the Redux II mod uses for PCSX2.
CAMERA_FIX = [(0x1d9328, 0x24024000, 0x24023800),  # lSzDuel_LockCamera2
              (0x1d2b78, 0x28414000, 0x28413800),  # SzDuel_Act, the tilt's limit
              (0x1d2b80, 0x24034000, 0x24033800),
              (0x255ddc, 0x24034000, 0x24033800),  # Ta_GetStdTopDownView, both sides
              (0x255dfc, 0x24034000, 0x24033800)]


def camera_fix(image):
    image = bytearray(image)
    for addr, old, new in CAMERA_FIX:
        found = struct.unpack_from('<I', image, addr - BASE)[0]
        if found != old:
            raise SystemExit(f'camera fix: 0x{addr:x} holds 0x{found:08x}, expected 0x{old:08x}')
        struct.pack_into('<I', image, addr - BASE, new)
    return bytes(image)


def main(src, out):
    elf = open(src, 'rb').read()
    if hashlib.sha1(elf).hexdigest() != SHA1:
        raise SystemExit(f'{src}: SHA-1 {hashlib.sha1(elf).hexdigest()}, expected {SHA1} (another disc version?)')
    phoff = struct.unpack_from('<I', elf, 0x1c)[0]
    p_type, p_offset, p_vaddr, _, p_filesz, p_memsz, _, _ = PHDR.unpack_from(elf, phoff)
    assert (p_type, p_vaddr, p_filesz, p_memsz) == (1, BASE, FILESZ, MEMSZ)
    flags = struct.unpack_from('<I', elf, 0x24)[0]
    image = camera_fix(elf[p_offset:p_offset + FILESZ])

    image_off = 0x1000
    parts = [('.text', 1, 6, BASE, TEXT_END - BASE, 0x80),
             ('.vutext', 1, 2, TEXT_END, VU_END - TEXT_END, 0x10),
             ('.data', 1, 3, VU_END, BASE + FILESZ - VU_END, 0x10),
             ('.bss', 8, 3, BASE + FILESZ, MEMSZ - FILESZ, 0x10)]
    names = [p[0] for p in parts] + ['.shstrtab']
    shstr = b'\0' + b''.join(n.encode() + b'\0' for n in names)
    index = {n: shstr.index(b'\0' + n.encode() + b'\0') + 1 for n in names}
    shstr_off = image_off + len(image)
    shoff = (shstr_off + len(shstr) + 3) & ~3
    sections = [SHDR.pack(*[0] * 10)]
    for name, kind, sflags, addr, size, align in parts:
        offset = image_off + (addr - BASE) if kind != 8 else image_off + FILESZ
        sections.append(SHDR.pack(index[name], kind, sflags, addr, offset, size, 0, 0, align, 0))
    sections.append(SHDR.pack(index['.shstrtab'], 3, 0, 0, shstr_off, len(shstr), 0, 0, 1, 0))
    eh = EHDR.pack(b'\x7fELF\x01\x01\x01' + bytes(9), 2, 8, 1, ENTRY, EHDR.size, shoff, flags, EHDR.size, PHDR.size, 1,
                   SHDR.size, len(sections), len(sections) - 1)
    ph = PHDR.pack(1, image_off, BASE, BASE, FILESZ, MEMSZ, 7, 0x80)
    data = bytearray(eh + ph)
    data += bytes(image_off - len(data)) + image + shstr
    data += bytes(shoff - len(data)) + b''.join(sections)
    open(out, 'wb').write(bytes(data))
    print(f'{out}: .text 0x{BASE:x}..0x{TEXT_END:x}, .vutext ..0x{VU_END:x}, .data ..0x{BASE + FILESZ:x}, '
          f'.bss ..0x{BASE + MEMSZ:x}')


if __name__ == '__main__':
    main(*sys.argv[1:])
