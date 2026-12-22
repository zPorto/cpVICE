# Find direct E8 (call) / E9 (jmp) / 0F 8x (jcc) rel32 references to game RVAs.
# usage: python gcall.py <rva> [<rva>...] [--max N] [--ctx BYTES]   (prints the containing .pdata function)
import sys, bisect
sys.path.insert(0, __import__("os").path.dirname(__file__))
import rdis
import numpy as np

av = sys.argv[1:]
args = [a for i, a in enumerate(av) if not a.startswith("--") and not (i > 0 and av[i - 1].startswith("--"))]
opts = dict(zip(av, av[1:]))
mx = int(opts.get("--max", "20")); ctx = int(opts.get("--ctx", "0"), 0)
m = rdis.load("game")
va0, vs, raw, rs, _ = [s for s in m["secs"] if s[4] == ".text"][0]
data = m["data"]
buf = np.frombuffer(data, dtype=np.uint8, count=rs, offset=raw)
d = (buf[1:-3].astype(np.int64) | (buf[2:-2].astype(np.int64) << 8) | (buf[3:-1].astype(np.int64) << 16) | (buf[4:].astype(np.int64) << 24))
d = np.where(d >= 1 << 31, d - (1 << 32), d)
op = buf[:-4]
pos = np.arange(len(d), dtype=np.int64) + va0  # rva of opcode byte
for a in args:
    t = int(a, 16)
    if t >= m["base"]: t -= m["base"]
    hit = np.nonzero(((op == 0xE8) | (op == 0xE9)) & (pos + 5 + d == t))[0]
    print("== %x: %d direct call/jmp refs" % (t, len(hit)))
    for i in hit[:mx]:
        r = va0 + int(i)
        k = bisect.bisect_right(m["starts"], r) - 1
        fb = m["funcs"][k][0] if k >= 0 else 0
        kind = "call" if op[i] == 0xE8 else "jmp "
        print("  %s at %x  (fn %x +0x%x)" % (kind, m["base"] + r, m["base"] + fb, r - fb))
        if ctx:
            rdis.dis_range(m, m["base"] + r - ctx, ctx + 5, sys.stdout); print("  --")
