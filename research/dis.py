"""Static disassembly of ys8.exe (reads the file on disk, never the running game).

  dis.py func RVA          whole function containing RVA (bounds from .pdata)
  dis.py at RVA [N]        N instructions starting at RVA
  dis.py callers RVA       direct calls/jmps to the function containing RVA
  dis.py xref VALUE        instructions whose operand mentions VALUE (e.g. 0x1088)

RVA = offset from the module base, hex (the 'ys8.exe+XXXX' numbers in the logs).
Reads ys8.exe from the path in the YS8_EXE environment variable (default: ./ys8.exe).
Needs: pip install capstone
"""
import bisect, os, struct, sys
import capstone

EXE = os.environ.get("YS8_EXE", "ys8.exe")
BASE = 0x140000000
data = open(EXE, "rb").read()
pe = struct.unpack_from("<I", data, 0x3C)[0]
nsec = struct.unpack_from("<H", data, pe + 6)[0]
optsz = struct.unpack_from("<H", data, pe + 20)[0]
secs = {}
for i in range(nsec):
    o = pe + 24 + optsz + i * 40
    name = data[o:o + 8].rstrip(b"\0").decode()
    vsz, va, rsz, rptr = struct.unpack_from("<IIII", data, o + 8)
    secs[name] = (va, vsz, rptr)

def off(rva):
    for va, vsz, rptr in secs.values():
        if va <= rva < va + vsz:
            return rva - va + rptr
    raise ValueError(hex(rva))

# .pdata: RUNTIME_FUNCTION {begin, end, unwind}
pva, psz, _ = secs[".pdata"]
funcs = []
for i in range(psz // 12):
    b, e, u = struct.unpack_from("<III", data, off(pva) + i * 12)
    if b:
        funcs.append((b, e))
funcs.sort()
starts = [b for b, _ in funcs]

def func_of(rva):
    i = bisect.bisect_right(starts, rva) - 1
    if i >= 0 and funcs[i][0] <= rva < funcs[i][1]:
        b, e = funcs[i]
        # chained unwind info can split one function; merge directly adjacent chunks
        return b, e
    return None

md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
md.detail = False

def dis(rva, end=None, count=None, mark=None):
    code = data[off(rva):off(rva) + ((end - rva) if end else 16 * (count or 40))]
    n = 0
    for ins in md.disasm(code, BASE + rva):
        r = ins.address - BASE
        tag = "=>" if mark is not None and r <= mark < r + ins.size else "  "
        print(f"{tag}{r:8X}  {ins.bytes.hex():<22} {ins.mnemonic} {ins.op_str}")
        n += 1
        if count and n >= count:
            break

def text_insns():
    va, vsz, _ = secs[".text"]
    code = data[off(va):off(va) + vsz]
    md.skipdata = True
    return md.disasm(code, BASE + va)

cmd, arg = sys.argv[1], int(sys.argv[2], 16)
if cmd == "func":
    f = func_of(arg)
    if not f:
        sys.exit("no .pdata entry for %X" % arg)
    print(f"function {f[0]:X}-{f[1]:X} ({f[1]-f[0]} bytes)")
    dis(f[0], end=f[1], mark=arg)
elif cmd == "at":
    dis(arg, count=int(sys.argv[3]) if len(sys.argv) > 3 else 40)
elif cmd == "callers":
    f = func_of(arg)
    target = BASE + (f[0] if f else arg)
    print(f"callers of {target-BASE:X}:")
    for ins in text_insns():
        if ins.mnemonic in ("call", "jmp") and ins.op_str == hex(target):
            r = ins.address - BASE
            g = func_of(r)
            print(f"  {r:8X} {ins.mnemonic}  in function {g[0]:X}" if g else f"  {r:8X}")
elif cmd == "xref":
    needle = hex(arg)
    for ins in text_insns():
        if needle in ins.op_str:
            r = ins.address - BASE
            print(f"  {r:8X}  {ins.mnemonic} {ins.op_str}")
