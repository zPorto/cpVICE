# Find rip-relative references in the game's .text to given RVAs (hex), then show each site.
# usage: python gx.py <rva> [rva...] [--max N] [--ctx BYTES]
# A reference is a 4-byte displacement d at file offset o where rva(o)+4+d (+0..4 for trailing imm) == target.
import sys, mmap, struct
sys.path.insert(0, __import__("os").path.dirname(__file__))
import rdis

av=sys.argv[1:]; args=[a for i,a in enumerate(av) if not a.startswith("--") and not (i>0 and av[i-1].startswith("--"))]
opts = dict(zip(sys.argv[1:], sys.argv[2:]))
mx = int(opts.get("--max", "12")); ctx = int(opts.get("--ctx", "0"), 0)
m = rdis.load("game")
text = [s for s in m["secs"] if s[4] == ".text"][0]
va0, vs, raw, rs, _ = text
data = m["data"]
targets = [int(a, 16) for a in args]
import numpy as np
buf = np.frombuffer(data, dtype=np.uint8, count=rs, offset=raw)
d = (buf[:-3].astype(np.int64) | (buf[1:-2].astype(np.int64) << 8) | (buf[2:-1].astype(np.int64) << 16) | (buf[3:].astype(np.int64) << 24))
d = np.where(d >= 1 << 31, d - (1 << 32), d)
pos = np.arange(len(d), dtype=np.int64) + va0 + 4
for t in targets:
    hits = []
    for extra in (0, 1, 2, 4):
        idx = np.nonzero(pos + extra + d == t)[0]
        hits += [(int(i), extra) for i in idx]
    hits.sort()
    print("== %x: %d refs" % (t, len(hits)))
    shown = 0
    for i, extra in hits:
        if shown >= mx: break
        site = va0 + i  # rva of the disp32
        # find instruction start: try starts 2..7 bytes before the disp that decode to an insn covering it
        cands = []
        for back in range(1, 8):
            st = site - back
            o = raw + (st - va0)
            for ins in rdis.md.disasm(data[o:o + 16], m["base"] + st):
                if ins.address + ins.size == m["base"] + site + 4 + extra and any(q.type == rdis.X86_OP_MEM and q.mem.base == rdis.X86_REG_RIP for q in ins.operands):
                    cands.append(ins)
                break
        best = None
        for c in cands:  # shortest decode, extended by a REX/operand-size prefix right before it
            if best is None: best = c
            elif c.size == best.size + 1 and c.bytes[0] in range(0x40, 0x50): best = c
        if not best: continue
        shown += 1
        print(rdis.fmt(best))
        if ctx and best:
            rdis.dis_range(m, best.address, ctx, sys.stdout); print("  --")
