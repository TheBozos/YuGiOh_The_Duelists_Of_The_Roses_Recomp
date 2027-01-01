"""dotr_vu1_gen.py <dotr.elf> <out.cpp>: Duelists of the Roses' VU1 microprogram as native C++.

(From Breath_Of_Fire_Dragon_Quarter_Recomp's tools/bofdq_vu1_gen.py, itself from Onimusha_Recomp's oni_vu1_gen.py: the
same translation. DOTR's executable has no symbols: no labels.)

The game's VU1 code is in .vutext (0x286980..0x28a800 of the image tools/dotr_prepare.py writes): DMA packets whose VIF
codes upload microcode with MPG. Their 13 uploads land at disjoint micro addresses (0..2, 8..31, 48..2015): together one
image, the micro memory the game loads at boot. It is translated as one program, recognised at run time by the hash of
the micro memory from address 0 (gaps as zeros).

Natively the image becomes dotr_vu1_<name>(ctx, io, pc), run on a VU1 state (an R5900Context holding VU1's registers)
from pc to the pair after the next E bit; it returns where an MSCNT continues. Its entries are micro address 0, every
pair after an E bit, and EXTRA_ENTRIES (MSCAL targets inside a block, as the runtime reports them: "no translation at").
XGKICK calls io.kick with the packet's address (runtime/dotr_vu1.cpp turns the packet into draws).

The pair model is tools/dotr_vu0_pairs.py's: in a pair the lower instruction reads its operands before the upper
writes, Q lands 7 cycles after DIV (13 after RSQRT), FMAND sees the MAC flags and FSAND the status flags 4 pairs back, a branch's next pair is its
delay slot. VU1's lower instructions are added here: LQ / LQI / LQD / SQ / SQI / SQD / ILW / ILWR / ISW / ISWR on its
16 KB data memory, MTIR, XTOP / XITOP, XGKICK, the clip flag tests, and the EFU (ESADD ... EEXP) writing P with its
latency, read by MFP and waited for by WAITP. Anything else is refused, so a different image cannot be translated
silently.
"""
import os
import re
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import dotr_vu0_pairs as vu0  # noqa: E402

CODE = (0x286980, 0x28a800)  # .vutext: the VU1 packets and their microcode
EXTRA_ENTRIES = {0x40, 0x2090, 0x3088}  # micro byte addresses MSCAL (0x40, 0x3088) or a JR (0x2090) starts at besides 0 and the pairs after E bits
STARTS = set()  # each upload's first pair: a routine the dispatcher at 0 (ILW vi1, 0(vi0); JR vi1) may jump to
FILLED = set()  # micro pairs added as zeros (delay slots past an upload's end): not part of the uploaded image

# The EFU: sub-op -> (name, latency in cycles, C++ expression of P's new bits from the source register).
EFU = {
    0x70: ("ESADD", 11, "efuSadd({s})"), 0x71: ("ERSADD", 18, "efuRsadd({s})"),
    0x72: ("ELENG", 18, "efuLeng({s})"), 0x73: ("ERLENG", 24, "efuRleng({s})"),
    0x74: ("EATANxy", 54, "efuAtanXy({s})"), 0x75: ("EATANxz", 54, "efuAtanXz({s})"),
    0x76: ("ESUM", 12, "efuSum({s})"),
    0x78: ("ESQRT", 12, "efuSqrt({f})"), 0x79: ("ERSQRT", 18, "efuRsqrt({f})"), 0x7A: ("ERCPR", 12, "efuRcpr({f})"),
    0x7C: ("ESIN", 29, "efuSin({f})"), 0x7D: ("EATAN", 54, "efuAtan({f})"), 0x7E: ("EEXP", 44, "efuExp({f})"),
}


def elf(path):
    """The word reader of the prepared image (tools/dotr_prepare.py: one PT_LOAD)."""
    d = open(path, "rb").read()
    phoff = struct.unpack_from("<I", d, 0x1C)[0]
    _, offset, vaddr, _, filesz, _, _, _ = struct.unpack_from("<8I", d, phoff)
    return lambda a: struct.unpack_from("<I", d, offset + a - vaddr)[0]


def images(word):
    """Every MPG upload in .vutext into one micro memory: [(name, {pair index: (lower, upper)}, {})]. Refuses
    uploads that overlap (then the game's micro memory changes over time and is not one image)."""
    mem, a = {}, CODE[0]
    while a < CODE[1]:
        code = word(a)
        if (code >> 24) & 0x7F == 0x4A and (a + 4) % 8 == 0:
            num, addr = (code >> 16) & 0xFF or 256, code & 0xFFFF
            data = a + 4
            STARTS.add(addr * 8)
            for k in range(num):
                if addr + k in mem:
                    raise SystemExit(f"dotr_vu1_gen: MPG at 0x{a:x} overwrites micro pair {addr + k}")
                mem[addr + k] = (word(data + 8 * k), word(data + 8 * k + 4))
            a = data + 8 * num
            continue
        a += 4
    # An upload's last pair with the E bit: its delay slot is the next micro pair, never uploaded (zero words in the
    # booted micro memory: no effect). Zeros there, as the hash already counts them.
    for k, (lo, up) in list(mem.items()):
        if up >> 30 & 1 and k + 1 not in mem:
            mem[k + 1] = (0, 0)
            FILLED.add(k + 1)
    return [("main", mem, {pc: "" for pc in EXTRA_ENTRIES | STARTS})]


def uploaded_pairs(mem):
    """The pairs the game uploads, from micro address 0 to the last (the runtime's count of the micro memory)."""
    return max(k for k in mem if k not in FILLED) + 1


def program_hash(mem):
    """FNV-1a 64 over the program's words (lower, upper per pair, from micro address 0 up to its last uploaded pair)."""
    h = 0xCBF29CE484222325
    for k in range(uploaded_pairs(mem)):
        for w in mem.get(k, (0, 0)):
            for b in struct.pack("<I", w):
                h = ((h ^ b) * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
    return h


def lower_vu1(p):
    """VU1's lower instructions besides the VU0 translator's; False when it is not one of them."""
    w = p.lo
    if p.up >> 31 & 1:
        return False
    op = (w >> 25) & 0x7F
    it, is_, imm11 = (w >> 16) & 31, (w >> 11) & 31, w & 0x7FF
    simm11 = imm11 - 0x800 if imm11 & 0x400 else imm11
    dest = vu0.dest_of(w)
    if op == 0x00:  # LQ.dest ft, imm(is)
        if it:
            p.lbody.append(f"Vec l = vf[{it}]; vu1Lq(io, l, vi[{is_}] + {simm11}, {dest});")
            p.lwrites.add(it)
            p.commit.insert(0, f"vf[{it}] = l;")
        return True
    if op == 0x01:  # SQ.dest fs, imm(it)
        p.lbody.append(f"vu1Sq(io, vf[{is_}], vi[{it}] + {simm11}, {dest});")
        return True
    if op == 0x04:  # ILW.dest it, imm(is): the field's low 16 bits
        if it:
            p.lbody.append(f"const uint32_t iNext = vu1Ilw(io, vi[{is_}] + {simm11}, {dest});")
            p.commit.insert(0, f"vi[{it}] = iNext;")
        return True
    if op == 0x05:  # ISW.dest it, imm(is)
        p.lbody.append(f"vu1Isw(io, vi[{it}], vi[{is_}] + {simm11}, {dest});")
        return True
    if op == 0x10:  # FCEQ: vi1 = 1 when the clip flags equal the 24-bit value
        p.lbody.append(f"const uint32_t iNext = ((ctx->vu0_clip_flags & 0xFFFFFFu) == 0x{w & 0xFFFFFF:06x}u) ? 1u : 0u;")
        p.commit.insert(0, "vi[1] = iNext;")
        return True
    if op == 0x13:  # FCOR: vi1 = 1 when the clip flags or'ed with the value are all set
        p.lbody.append(f"const uint32_t iNext = (((ctx->vu0_clip_flags | 0x{w & 0xFFFFFF:06x}u) & 0xFFFFFFu) == 0xFFFFFFu) ? 1u : 0u;")
        p.commit.insert(0, "vi[1] = iNext;")
        return True
    if op == 0x16:  # FSAND it, imm12: the status flags and'ed with the value (DOTR tests S, the sign flag)
        # The status flags, as the MAC flags, are seen 4 cycles after the instruction that sets them: the routine at
        # 0xd20 reads S at 0xf28 for the near plane test (SUB vf31z at 0xf08), past three MADDs that set it again.
        # Read at once, the latest MADD's sign culled every vertex there (Stonehenge's sky).
        imm12 = ((w >> 10) & 0x800) | (w & 0x7FF)
        if it:
            p.lbody.append(f"const uint32_t iNext = statusSeen & 0x{imm12:x}u;")
            p.commit.insert(0, f"vi[{it}] = iNext;")
        # (as FMAND: the pairs before it take the exact arithmetic, which sets the status flags)
        p.reads_mac = True
        return True
    if op == 0x11:  # FCSET: the clip flags set to the value
        p.commit.append(f"ctx->vu0_clip_flags = 0x{w & 0xFFFFFF:06x}u;")
        return True
    if op == 0x1C:  # FCGET it: the last two clip judgements (12 bits)
        if it:
            p.lbody.append("const uint32_t iNext = ctx->vu0_clip_flags & 0xFFFu;")
            p.commit.insert(0, f"vi[{it}] = iNext;")
        return True
    if op in (0x2C, 0x2D, 0x2E, 0x2F):  # IBLTZ, IBGTZ, IBLEZ, IBGEZ: vi[is] as a signed 16-bit value
        rel = {0x2C: "<", 0x2D: ">", 0x2E: "<=", 0x2F: ">="}[op]
        p.branch = (f"static_cast<int16_t>(vi[{is_}]) {rel} 0", p.pc + 8 + simm11 * 8)
        return True
    if op in (0x24, 0x25):  # JR is / JALR it, is: to vi[is] (in pairs); JALR's return address past the delay slot
        if op == 0x25 and it:
            p.lbody.append(f"const uint32_t iNext = 0x{(p.pc + 16) // 8:x}u;")
            p.commit.insert(0, f"vi[{it}] = iNext;")
        p.lbody.append(f"const uint32_t jumpTo = (vi[{is_}] * 8u) & 0x3FFFu;")
        p.branch = ("true", "jumpTo")
        p.returns = op == 0x25
        return True
    if op == 0x21:  # BAL it, target: the return address (in pairs) past the delay slot
        if it:
            p.lbody.append(f"const uint32_t iNext = 0x{(p.pc + 16) // 8:x}u;")
            p.commit.insert(0, f"vi[{it}] = iNext;")
        p.branch = ("true", p.pc + 8 + simm11 * 8)
        p.returns = True
        return True
    if op != 0x40 or (w & 0x3F) < 0x3C:
        return False
    sp = ((w >> 4) & 0x7C) | (w & 3)
    fsf = (w >> 21) & 3
    if sp == 0x34:  # LQI.dest ft, (is++)
        if it:
            p.lbody.append(f"Vec l = vf[{it}]; vu1Lq(io, l, vi[{is_}], {dest});")
            p.lwrites.add(it)
            p.commit.insert(0, f"vf[{it}] = l;")
        if is_:
            p.lbody.append(f"const uint32_t incNext = (vi[{is_}] + 1u) & 0xFFFFu;")
            p.commit.insert(0, f"vi[{is_}] = incNext;")
        return True
    if sp == 0x35:  # SQI.dest fs, (it++)
        p.lbody.append(f"vu1Sq(io, vf[{is_}], vi[{it}], {dest});")
        if it:
            p.lbody.append(f"const uint32_t incNext = (vi[{it}] + 1u) & 0xFFFFu;")
            p.commit.insert(0, f"vi[{it}] = incNext;")
        return True
    if sp == 0x36:  # LQD.dest ft, (--is)
        p.lbody.append(f"const uint32_t decNext = (vi[{is_}] - 1u) & 0xFFFFu;")
        if it:
            p.lbody.append(f"Vec l = vf[{it}]; vu1Lq(io, l, decNext, {dest});")
            p.lwrites.add(it)
            p.commit.insert(0, f"vf[{it}] = l;")
        if is_:
            p.commit.insert(0, f"vi[{is_}] = decNext;")
        return True
    if sp == 0x37:  # SQD.dest fs, (--it)
        p.lbody.append(f"const uint32_t decNext = (vi[{it}] - 1u) & 0xFFFFu;")
        p.lbody.append(f"vu1Sq(io, vf[{is_}], decNext, {dest});")
        if it:
            p.commit.insert(0, f"vi[{it}] = decNext;")
        return True
    if sp == 0x3C:  # MTIR it, fs.fsf: the field's low 16 bits
        if it:
            p.lbody.append(f"const uint32_t iNext = vf[{is_}].u[{fsf}] & 0xFFFFu;")
            p.commit.insert(0, f"vi[{it}] = iNext;")
        return True
    if sp == 0x3E:  # ILWR.dest it, (is)
        if it:
            p.lbody.append(f"const uint32_t iNext = vu1Ilw(io, vi[{is_}], {dest});")
            p.commit.insert(0, f"vi[{it}] = iNext;")
        return True
    if sp == 0x3F:  # ISWR.dest it, (is)
        p.lbody.append(f"vu1Isw(io, vi[{it}], vi[{is_}], {dest});")
        return True
    if sp == 0x64:  # MFP.dest ft, P
        p.reads_p = True
        if it:
            p.lbody.append(f"Vec l = vf[{it}]; for (int k = 0; k < 4; ++k) if (fieldOn({dest}, k)) l.u[k] = pBits;")
            p.lwrites.add(it)
            p.commit.insert(0, f"vf[{it}] = l;")
        return True
    if sp == 0x68:  # XTOP it
        if it:
            p.lbody.append("const uint32_t iNext = io.top & 0x3FFu;")
            p.commit.insert(0, f"vi[{it}] = iNext;")
        return True
    if sp == 0x69:  # XITOP it
        if it:
            p.lbody.append("const uint32_t iNext = io.itop & 0x3FFu;")
            p.commit.insert(0, f"vi[{it}] = iNext;")
        return True
    if sp == 0x6C:  # XGKICK is: the GIF packet at that address (sent now: the program has written it)
        p.lbody.append(f"io.kick(io, vi[{is_}] & 0x3FFu);")
        return True
    if sp == 0x7B:  # WAITP
        p.waitp = True
        return True
    if sp in EFU:
        _name, latency, expr = EFU[sp]
        p.lbody.append(f"const uint32_t pNext = {expr.format(s=f'vf[{is_}]', f=f'vf[{is_}].u[{fsf}]')};")
        p.p_issue = latency
        return True
    return False


def translate(mem, entries):
    """Every pair reachable from the entries (byte addresses)."""
    pairs, todo = {}, list(entries)
    finals = {idx * 8 + 8 for idx, (lo, up) in mem.items() if up >> 30 & 1}
    while todo:
        pc = todo.pop()
        stop_at = None  # an unconditional branch's delay slot: the last pair of this run
        while pc not in pairs:
            idx = pc // 8
            if idx not in mem:
                if idx > max(mem):
                    break  # the padding after a program's last E bit runs off its end (Vu1mp_drawtris): a fault there
                raise ValueError(f"pc 0x{pc:x} outside the image")
            lo, up = mem[idx]
            p = vu0.Pair(pc, lo, up)
            vu0.upper_insn(p)
            if not lower_vu1(p):
                vu0.lower_insn(p)
            if p.uwrites & p.lwrites:
                raise ValueError(f"pair 0x{pc:x}: upper and lower write the same register")
            pairs[pc] = p
            if p.branch:
                if isinstance(p.branch[1], int):
                    todo.append(p.branch[1])
                if getattr(p, "returns", False):
                    todo.append(pc + 16)  # where the subroutine returns (JR)
                if p.branch[0] == "true":
                    stop_at = pc + 8
                else:
                    todo.append(pc + 16)
            if p.end:
                todo.append(pc + 8)
                break
            if pc in finals or pc == stop_at:
                break
            pc += 8
    return pairs


def emit_program(name, mem, labels, lines):
    """One program as straight-line C++: a label per pair, jumps only at branches (after their delay slot), Q's and P's
    latencies checked where they are read. Programs that never read the MAC flags use the flag-free arithmetic
    (dotr_vu1.h, fast_*)."""
    size = (max(mem) + 1) * 8
    # An E bit's delay slot holding an unconditional B (DOTR's idiom: `NOP[E]; B start; NOP`): the branch is taken as the
    # program ends, MSCNT goes on at its target, not past the slot. Otherwise MSCNT goes on past the delay slot. (An E
    # bit at an upload's end has no pair after its delay slot: DOTR's uploads leave gaps.)
    def slot_branch(idx):
        lo, up = mem.get(idx, (0, 0))
        if up >> 31 & 1 or (lo >> 25) & 0x7F != 0x20:
            return None
        imm11 = lo & 0x7FF
        return idx * 8 + 8 + (imm11 - 0x800 if imm11 & 0x400 else imm11) * 8
    resume = {idx * 8 + 16 for idx, (lo, up) in mem.items() if up >> 30 & 1 and slot_branch(idx + 1) is None}
    entries = sorted(pc for pc in {0} | resume | {pc for pc in labels if pc < size} if pc // 8 in mem)
    pairs = translate(mem, entries)
    uses_mac = any(p.reads_mac for p in pairs.values())
    uses_p = any(getattr(p, "reads_p", False) or getattr(p, "p_issue", None) or getattr(p, "waitp", False)
                 for p in pairs.values())
    dynamic = any(p.branch and isinstance(p.branch[1], str) for p in pairs.values())
    finals = {pc + 8 for pc, p in pairs.items() if p.end}
    # The MAC flags are read only by FMAND / FMEQ / FMOR, from the pair 4 cycles back: only the pairs up to 5 before a
    # read need the exact (flag-setting) arithmetic, the rest take the fast path. Where a branch, an entry or a
    # subroutine's return lands inside such a window, which pair ran 4 cycles back is not known here: the whole
    # program stays exact. (A JR's target is a subroutine's return, past a BAL / JALR, counted as a target: BoF's
    # programs jump through vi1 only, set by BAL vi1.) A target exactly 4 pairs back is known, though: whatever jumped
    # there, the pair 4 cycles back is that target; when it sets the flags itself (an FMAC operation), its own flags
    # are the ones read. DOTR's three loops that test a sign with FSAND start that way (`SUB.y vf31, ...` at 0x1248,
    # 0x1948 and 0x3ce0, read at 0x1268, 0x1968 and 0x3d00); held to exact for that, the whole program was exact, and
    # its flags were half of the game thread in a duel's battle scenes.
    sets_flags = re.compile(r"\b(add|sub|mul|madd|msub)\(ctx, ")
    exact = set()
    if uses_mac:
        targets = set(entries)
        for q in pairs.values():
            if q.branch and isinstance(q.branch[1], int):
                targets.add(q.branch[1])
            if getattr(q, "returns", False):
                targets.add(q.pc + 16)
        for pc, q in pairs.items():
            if q.reads_mac:
                window = {pc - 8 * k for k in range(0, 6)}
                inside = (window - {pc - 40}) & targets
                back = pairs.get(pc - 32)
                if inside == {pc - 32} and back is not None and any(sets_flags.search(b) for b in back.ubody):
                    inside = set()
                if inside:
                    exact = set(pairs)
                    break
                exact |= window
    fast = re.compile(r"\b(add|sub|mul|madd|msub)\(ctx, ")
    convert = re.compile(r"\b(itof|ftoi)\(")  # (dotr_vu1.h's fast_itof / fast_ftoi)
    lines += [f"    uint32_t dotr_vu1_{name}(R5900Context *ctx, Vu1Io &io, uint32_t pc)", "    {",
              "        Vec *vf = ctx->vu0_vf;", "        Vec &acc = ctx->vu0_acc;", "        uint32_t *vi = ctx->vi;",
              "        uint32_t q = ctx->vu0_q_bits, qPending = 0, qReadyAt = 0;", "        bool qWaiting = false;",
              "        uint32_t cycle = 0, branchTo = 0, next = 0;", "        bool branchSet = false, ending = false;"]
    if uses_p:
        lines += ["        uint32_t pBits = ctx->vu0_p_bits, pPending = 0, pReadyAt = 0;", "        bool pWaiting = false;"]
    if uses_mac:
        lines += ["        uint32_t macPipe[4] = {ctx->vu0_mac, ctx->vu0_mac, ctx->vu0_mac, ctx->vu0_mac};",
                  "        uint32_t statusPipe[4] = {ctx->vu0_status, ctx->vu0_status, ctx->vu0_status, ctx->vu0_status};"]
    lines += ["        switch (pc)", "        {"]
    for e in entries:
        if e in pairs:
            lines.append(f"        case 0x{e:x}u: goto L_{e:x};")
    lines += ["        default: io.fault = pc; return pc;", "        }"]
    if dynamic:
        lines += ["    dispatch:", "        switch (branchTo)", "        {"]
        for pc in sorted(pairs):
            lines.append(f"        case 0x{pc:x}u: goto L_{pc:x};")
        lines += ["        default: io.fault = branchTo; next = branchTo; goto finish;", "        }"]
    commit_in_upper = lambda c: c.startswith("acc") or "= u;" in c or c.startswith("ctx->vu0_clip_flags")
    order = sorted(pairs)
    for k, pc in enumerate(order):
        p = pairs[pc]
        lines.append(f"    L_{pc:x}:")
        lines.append("    {")
        # A DIV / SQRT / RSQRT issued while the divider is busy holds its pair until the earlier result lands: that
        # result is in Q from this pair on, not lost. The skinned models' loops count on it (1/w at 0x34b0 and 0x3d88,
        # the next DIV 6 cycles later): without it each vertex was projected with the 1/w of the one before, models
        # sheared across the screen seen close (the deck builder's 3D view, issue 4).
        if p.waitq or p.q_issue:
            lines.append("        if (qWaiting) { q = qPending; qWaiting = false; }")
        elif p.reads_q:
            lines.append("        if (qWaiting && cycle >= qReadyAt) { q = qPending; qWaiting = false; }")
        if getattr(p, "waitp", False) or getattr(p, "p_issue", None):  # (the EFU, as the divider)
            lines.append("        if (pWaiting) { pBits = pPending; pWaiting = false; }")
        elif getattr(p, "reads_p", False):
            lines.append("        if (pWaiting && cycle >= pReadyAt) { pBits = pPending; pWaiting = false; }")
        if p.reads_mac:
            lines.append("        const uint32_t macSeen = macPipe[cycle & 3] & 0xFFFFu;")
            lines.append("        const uint32_t statusSeen = statusPipe[cycle & 3];")
        for b in p.lbody:
            lines.append("        " + b)
        if p.ubody:
            lines.append("        {")
            for b in p.ubody:
                if pc not in exact:
                    b = convert.sub(lambda m: f"fast_{m.group(1)}(", fast.sub(lambda m: f"fast_{m.group(1)}(", b))
                lines.append("            " + b)
            for c in p.commit:
                if commit_in_upper(c):
                    lines.append("            " + c)
            lines.append("        }")
        for c in p.commit:
            if not commit_in_upper(c):
                lines.append("        " + c)
        if p.q_issue:
            lines.append(f"        qPending = qNext; qWaiting = true; qReadyAt = cycle + {p.q_issue};")
        if getattr(p, "p_issue", None):
            lines.append(f"        pPending = pNext; pWaiting = true; pReadyAt = cycle + {p.p_issue};")
        if uses_mac:
            lines.append("        macPipe[cycle & 3] = ctx->vu0_mac;")
            lines.append("        statusPipe[cycle & 3] = ctx->vu0_status;")
        lines.append("        ++cycle;")
        # This pair is the delay slot of the one before: its branch goes now.
        prev = pairs.get(pc - 8)
        if prev is not None and prev.branch:
            target = prev.branch[1]
            go = "goto dispatch;" if isinstance(target, str) else f"goto L_{target:x};"
            # (a program that never reaches its E bit on the game's data: given up after a budget no frame needs, the
            # pc reported, instead of a host that hangs)
            lines.append(f"        if (branchSet) {{ branchSet = false; if (cycle > 2000000u) {{ io.fault = 0x{pc:x}u; next = 0x{pc:x}u; goto finish; }} {go} }}")
        if p.branch:
            cond, target = p.branch
            to = target if isinstance(target, str) else f"0x{target:x}u"
            lines.append(f"        branchSet = {cond}; branchTo = {to};" if cond != "true" else f"        branchSet = true; branchTo = {to};")
        if p.end:
            lines.append("        ending = true;")
        if pc in finals:
            # The E bit's delay slot ends the program only when the E bit ran: a branch can land on the slot past it
            # (0xd20's routine: BNE to 0x1078 when triangles wait for the clipper, whose JR there goes on to 0x1ae0;
            # falling through, the E bit at 0x1070 ends it). Taken as the end always, every clipped triangle was lost
            # (Stonehenge's sky).
            to = slot_branch(pc // 8)
            lines.append(f"        if (ending) {{ next = 0x{pc + 8 if to is None else to:x}u; goto finish; }}")
        if pc in finals and pc + 8 not in pairs:
            lines.append(f"        io.fault = 0x{pc + 8:x}u; next = 0x{pc + 8:x}u; goto finish;")
        elif k + 1 >= len(order) or order[k + 1] != pc + 8:
            if pc + 8 in pairs:
                lines.append(f"        goto L_{pc + 8:x};")
            else:
                lines.append(f"        io.fault = 0x{pc + 8:x}u; next = 0x{pc + 8:x}u; goto finish;")
        lines.append("    }")
    lines += ["    finish:",
              "        if (qWaiting) q = qPending;",
              "        ctx->vu0_q_bits = q;"]
    if uses_p:
        lines += ["        if (pWaiting) pBits = pPending;", "        ctx->vu0_p_bits = pBits;"]
    lines += ["        io.cycles += cycle;",
              "        return next & 0x3FFFu;",
              "    }", ""]


def main():
    if len(sys.argv) != 3:
        print(__doc__, file=sys.stderr)
        return 2
    word = elf(sys.argv[1])
    lines = [
        "// Generated by tools/dotr_vu1_gen.py from SLUS_205.15 (the player's disc): do not edit, never commit.",
        '#include "dotr_vu1.h"',
        '#include "bozo/ops_vu0.h"',
        "",
        "namespace dotr::vu1",
        "{",
        "    using namespace bozo::vu0;",
        "",
    ]
    table, used, refused = [], {}, []
    for name, mem, entries in images(word):
        if name in used:
            used[name] += 1
            name = f"{name}_{used[name]}"
        else:
            used[name] = 0
        try:
            body = []
            emit_program(name, mem, entries, body)
        except ValueError as e:
            refused.append(f"{name}: {e}")
            continue
        lines += body
        table.append(f"        {{{uploaded_pairs(mem)}u, 0x{program_hash(mem):016x}ull, \"{name}\", dotr_vu1_{name}}},")
    for r in refused:
        print(f"dotr_vu1_gen: not translated: {r}", file=sys.stderr)
    lines += ["    const Program kPrograms[] = {"] + table + ["    };",
              "    const size_t kProgramCount = sizeof(kPrograms) / sizeof(kPrograms[0]);", "}", ""]
    open(sys.argv[2], "w", newline="\n").write("\n".join(lines))
    print(f"dotr_vu1_gen: {len(table)} programs translated, {len(refused)} refused")
    return 0


if __name__ == "__main__":
    sys.exit(main())
