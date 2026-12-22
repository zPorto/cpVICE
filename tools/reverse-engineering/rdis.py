# Capstone disassembler with objdump-like output (Intel syntax, "# 0xTARGET" for rip-relative).
# usage:
#   python dis.py full <pe> <out.asm>            whole .text, function by function (.pdata)
#   python dis.py range <dll|game|pe> <va> [bytes]   disassemble a range (va in hex)
#   python dis.py fn <dll|game|pe> <va>          disassemble one .pdata function containing va
import sys, re, bisect, pefile
from capstone import Cs, CS_ARCH_X86, CS_MODE_64
from capstone.x86 import X86_OP_MEM, X86_REG_RIP

DLL = r"C:/Users/caiop/OneDrive/Desktop/Jogos/GTA VI (Claude Port)/Trainer/cpVICE/reference/trainer/GTA6.dll"
GAME = r"D:/Games/Grand Theft Auto VI/game/game_scarlett_master.exe"

_cache = {}
def load(which):
    path = {"dll": DLL, "game": GAME}.get(which, which)
    if path in _cache: return _cache[path]
    pe = pefile.PE(path, fast_load=True)
    pe.parse_data_directories(directories=[pefile.DIRECTORY_ENTRY['IMAGE_DIRECTORY_ENTRY_EXCEPTION']])
    data = open(path, "rb").read()
    base = pe.OPTIONAL_HEADER.ImageBase
    secs = [(s.VirtualAddress, max(s.Misc_VirtualSize, s.SizeOfRawData), s.PointerToRawData, s.SizeOfRawData, s.Name.rstrip(b"\0").decode()) for s in pe.sections]
    funcs = []
    for e in getattr(pe, "DIRECTORY_ENTRY_EXCEPTION", []) or []:
        funcs.append((e.struct.BeginAddress, e.struct.EndAddress))
    funcs.sort()
    r = dict(pe=pe, data=data, base=base, secs=secs, funcs=funcs, starts=[f[0] for f in funcs])
    _cache[path] = r
    return r

def off(m, rva):
    for va, vs, raw, rs, _ in m["secs"]:
        if va <= rva < va + vs:
            o = rva - va
            return raw + o if o < rs else -1
    return -1

md = Cs(CS_ARCH_X86, CS_MODE_64)
md.detail = True
SIZE = re.compile(r"\b(byte|word|dword|qword|xmmword|ymmword|zmmword|tbyte) ptr\b")

def fmt(i):
    ops = i.op_str.replace(", ", ",")
    ops = SIZE.sub(lambda m: m.group(1).upper() + " PTR", ops)
    ops = ops.replace(" + ", "+").replace(" - ", "-").replace(" * ", "*")
    cmt = ""
    try:
        for o in i.operands:
            if o.type == X86_OP_MEM and o.mem.base == X86_REG_RIP:
                cmt = "        # 0x%x" % (i.address + i.size + o.mem.disp)
    except Exception:
        pass
    return "  %x:\t%s %s%s" % (i.address, i.mnemonic, ops, cmt)

def dis_range(m, va, n, out):
    rva = va - m["base"]; o = off(m, rva)
    if o < 0: out.write("bad va\n"); return
    code = m["data"][o:o + n]
    pos = 0
    while pos < len(code):
        got = False
        for i in md.disasm(code[pos:], va + pos):
            out.write(fmt(i) + "\n"); pos += i.size; got = True
        if pos < len(code):
            out.write("  %x:\t(bad)\n" % (va + pos)); pos += 1
        if not got and pos >= len(code): break

def main():
    cmd = sys.argv[1]
    if cmd == "full":
        m = load(sys.argv[2]); out = open(sys.argv[3], "w", newline="\n")
        last = 0
        for b, e in m["funcs"]:
            if b < last: b = last
            if e <= b: continue
            dis_range(m, m["base"] + b, e - b, out); last = e
        out.close()
    elif cmd == "range":
        m = load(sys.argv[2]); va = int(sys.argv[3], 16); n = int(sys.argv[4], 0) if len(sys.argv) > 4 else 0x100
        if va < m["base"]: va += m["base"]
        dis_range(m, va, n, sys.stdout)
    elif cmd == "fn":
        m = load(sys.argv[2]); va = int(sys.argv[3], 16)
        if va < m["base"]: va += m["base"]
        rva = va - m["base"]; k = bisect.bisect_right(m["starts"], rva) - 1
        b, e = m["funcs"][k]
        sys.stdout.write("== fn %x-%x\n" % (m["base"] + b, m["base"] + e))
        dis_range(m, m["base"] + b, min(e - b, 0x4000), sys.stdout)

if __name__ == "__main__":
    main()
