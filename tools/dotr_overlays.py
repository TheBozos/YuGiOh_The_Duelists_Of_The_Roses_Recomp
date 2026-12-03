"""Compiles Duelists of the Roses' code overlays for BozoEngine, offline, from the player's own disc.

SLUS_205.15's program headers 1..833 are the link view of 833 code overlays, all at 0x1e00000. Their bytes are
CodeWarrior 'MWo3' modules in DATA/CMODULE.MRG (numbers 1..78, c000..c625.bin), DATA/BMODULE.MRG (79..832,
b000..b853.bin) and DATA/MMODULE.MRG (833, m000.bin), each on a 0x800 boundary (762 on the disc; docs/RECOMP_NOTES.md).
The header, as Jade Cocoon 2's and Valkyrie Profile 2's (JC2_Recomp tools/find_overlays.py):
  +0 'MWo3', +4 the module's number, +8 load address, +0xC text size, +0x10 data size, +0x14 bss size,
  +0x18/+0x1C the constructor table (empty here), +0x20 the file name.
The code runs from +0x80 to text + 0x40 (the last function's return lies past the header's text size, as in JC2),
the data follows (data size), then the empty constructor table: the module is the first text + 0x40 + data bytes.

Each module becomes an ELF at its load address (.modhdr, .text, .data), its functions found from the code
(JC2_Recomp tools/overlay_functions.py's rules), and is compiled by bozo-recomp as an image of its own
(--symbol-prefix). The runtime calls a module's code only while the 64 bytes at its load address are its header
(FunctionTable::addModule).

  python -I tools/dotr_overlays.py <game dir> <out dir> <bozo-recomp> <externals.txt> [batches]

Writes <out>/dotr_overlays_NN.cpp (batches including the modules' generated files) and <out>/dotr_overlays.cpp (the
registration). Game-derived output: it stays in build/.
"""
from pathlib import Path
import hashlib
import struct
import subprocess
import sys

MWO3 = b'MWo3'
JR_RA = 0x03E00008
EHDR = struct.Struct('<16sHHIIIIIHHHHHH')
PHDR = struct.Struct('<8I')
SHDR = struct.Struct('<10I')
ARCHIVES = ('CMODULE.MRG', 'BMODULE.MRG', 'MMODULE.MRG')


def modules(game):
    """(number, name, image) of every module on the disc, in archive order."""
    for archive in ARCHIVES:
        data = (Path(game) / 'DATA' / archive).read_bytes()
        for off in range(0, len(data) - 0x80, 0x800):
            if data[off:off + 4] != MWO3:
                continue
            number, load, text, dsize = struct.unpack_from('<4I', data, off + 4)
            name = data[off + 0x20:off + 0x40].split(b'\0')[0].decode('latin-1')
            yield number, name, data[off:off + text + 0x40 + dsize]


def wrap(image, flags):
    """An ELF holding the module at its load address, header included, as the game loads it."""
    load, text, dsize, bss = struct.unpack_from('<4I', image, 8)
    code_end = text + 0x40
    parts = [('.modhdr', 1, 3, 0, 0x80, 0x10), ('.text', 1, 6, 0x80, code_end - 0x80, 0x80),
             ('.data', 1, 3, code_end, dsize, 0x10)]
    image_off = 0x1000
    names = [p[0] for p in parts] + ['.shstrtab']
    shstr = b'\0' + b''.join(n.encode() + b'\0' for n in names)
    index = {n: shstr.index(b'\0' + n.encode() + b'\0') + 1 for n in names}
    shstr_off = image_off + len(image)
    shoff = (shstr_off + len(shstr) + 3) & ~3
    sections = [SHDR.pack(*[0] * 10)]
    for name, kind, sflags, off, size, align in parts:
        sections.append(SHDR.pack(index[name], kind, sflags, load + off, image_off + off, size, 0, 0, align, 0))
    sections.append(SHDR.pack(index['.shstrtab'], 3, 0, 0, shstr_off, len(shstr), 0, 0, 1, 0))
    eh = EHDR.pack(b'\x7fELF\x01\x01\x01' + bytes(9), 2, 8, 1, load + 0x80, EHDR.size, shoff, flags, EHDR.size,
                   PHDR.size, 1, SHDR.size, len(sections), len(sections) - 1)
    ph = PHDR.pack(1, image_off, load, load, len(image), len(image) + bss, 7, 0x80)
    out = bytearray(eh + ph)
    out += bytes(image_off - len(out)) + image + shstr
    out += bytes(shoff - len(out)) + b''.join(sections)
    return bytes(out), load + len(image) + bss


def function_starts(image):
    """Function starts in .text (JC2_Recomp tools/overlay_functions.py): the start, JAL targets, LUI + ADDIU/ORI pairs
    and data words that point at a prologue, and the first instruction after each return and its padding."""
    load, text, dsize, _ = struct.unpack_from('<4I', image, 8)
    start, end = load + 0x80, load + text + 0x40
    word = lambda a: struct.unpack_from('<I', image, a - load)[0] if load <= a <= load + len(image) - 4 else None
    in_text = lambda a: start <= a < end and a % 4 == 0
    prologue = lambda a: (word(a) or 0) >> 16 == 0x27BD and (word(a) or 0) & 0x8000
    starts, hi = {start}, {}
    for addr in range(start, end, 4):
        w = word(addr)
        op, rs, rt, imm = w >> 26, (w >> 21) & 31, (w >> 16) & 31, w & 0xFFFF
        if op == 0x03:
            target = (addr & 0xF0000000) | ((w & 0x03FFFFFF) << 2)
            if in_text(target):
                starts.add(target)
        if op == 0x0F:
            hi[rt] = (imm << 16, addr)
        elif op in (0x09, 0x0D) and rs in hi and addr - hi[rs][1] <= 32:
            target = (hi[rs][0] + (imm - 0x10000 if op == 0x09 and imm & 0x8000 else imm)) & 0xFFFFFFFF
            if in_text(target) and prologue(target):
                starts.add(target)
        if w == JR_RA:
            nxt = addr + 8
            while nxt < end and word(nxt) == 0:
                nxt += 4
            if nxt < end:
                starts.add(nxt)
    for addr in range(end, load + len(image) - 3, 4):
        w = word(addr)
        if in_text(w) and prologue(w):
            starts.add(w)
    return sorted(starts)


def main(game, out, recomp, externals, batches='16'):
    out = Path(out)
    batches = int(batches)
    work, gen = out / 'work', out / 'gen'
    for d in (work, gen):
        d.mkdir(parents=True, exist_ok=True)
    flags = struct.unpack_from('<I', (Path(game) / 'SLUS_205.15').read_bytes(), 0x24)[0]
    ovl_externals = work / 'externals.txt'
    ovl_externals.write_text(''.join(l for l in Path(externals).read_text().splitlines(True)
                                     if not l.startswith('native')))
    # A module is compiled again when its bytes, the externals or this tool change.
    salt = hashlib.sha256(ovl_externals.read_bytes() + Path(__file__).read_bytes()).hexdigest()
    compiled, failed, seen = [], [], {}
    for number, filename, image in modules(game):
        name = f'ovl{number:03d}'
        digest = hashlib.sha256(image).hexdigest()
        if digest in seen:
            continue
        seen[digest] = name
        elf_bytes, end = wrap(image, flags)
        elf, entries, log = work / f'{name}.elf', work / f'{name}.entries', work / f'{name}.log'
        stamp = work / f'{name}.sha256'
        load = struct.unpack_from('<I', image, 8)[0]
        if not (stamp.exists() and stamp.read_text() == digest + salt and (gen / f'{name}_000.cpp').exists()):
            elf.write_bytes(elf_bytes)
            entries.write_text(''.join(f'0x{s:x}\n' for s in function_starts(image)))
            with log.open('w') as lf:
                ok = subprocess.run([recomp, str(elf), str(gen), '--prefix', name, '--symbol-prefix', f'{name}_',
                                     '--files', '1', '--no-comments', '--externals', str(ovl_externals),
                                     '--entries', str(entries)], stdout=lf, stderr=lf).returncode == 0
            if not ok:
                failed.append(name)
                continue
            stamp.write_text(digest + salt)
        compiled.append((name, filename, load, end, image[:64]))
    for b in range(batches):
        lines = ['// Generated by tools/dotr_overlays.py: overlay modules compiled for BozoEngine.',
                 '#include "bozo/recomp.h"', '#include <cstddef>']
        for name, *_ in compiled[b::batches]:
            lines += [f'namespace {name}', '{', f'#include "{name}_000.cpp"', f'#include "{name}_table.cpp"', '}']
        path = out / f'dotr_overlays_{b:02d}.cpp'
        text = '\n'.join(lines) + '\n'
        if not path.exists() or path.read_text() != text:
            path.write_text(text)
    reg = ['// Generated by tools/dotr_overlays.py: the overlay modules for FunctionTable::addModule.',
           '#include "bozo/runtime.h"', '#include "dotr_overlays.h"', '']
    for name, *_ in compiled:
        reg += [f'namespace {name}', '{', f'extern const BozoFunctionEntry {name}_function_table[];',
                f'extern const size_t {name}_function_count;', f'extern const BozoResumeEntry {name}_resume_table[];',
                f'extern const size_t {name}_resume_count;', '}']
    reg += ['', 'extern const DotrOverlay dotr_overlays[] = {']
    for name, filename, load, end, ident in compiled:
        reg.append(f'    {{"{filename}", 0x{load:x}u, 0x{end:x}u, {{{", ".join(f"0x{v:02x}" for v in ident)}}}, '
                   f'{name}::{name}_function_table, &{name}::{name}_function_count, {name}::{name}_resume_table, '
                   f'&{name}::{name}_resume_count}},')
    reg += ['};', f'extern const size_t dotr_overlay_count = {len(compiled)};']
    text = '\n'.join(reg) + '\n'
    path = out / 'dotr_overlays.cpp'
    if not path.exists() or path.read_text() != text:
        path.write_text(text)
    print(f'{len(compiled)} overlay modules compiled, {len(failed)} failed' +
          (f' ({", ".join(failed[:8])}{"..." if len(failed) > 8 else ""})' if failed else ''))
    if failed:
        sys.exit(1)


if __name__ == '__main__':
    main(*sys.argv[1:])
