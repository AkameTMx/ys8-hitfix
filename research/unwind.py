"""Offline x64 stack unwinding of the stacks saved by ys8_hplog.lua, using ys8.exe's .pdata/unwind info.

  unwind.py LOG_stacks.txt [--rows a-b] [--depth N]   print the call chain for each logged HP change
  unwind.py LOG_stacks.txt --summary                  group rows by call chain and count them

Needs dis.py next to it (and capstone); set YS8_EXE to the path of ys8.exe.
Stack files come from research/ys8_hplog.lua with DUMP_STACKS = true.
"""
import struct, sys, os, collections
sys.argv, _args = [sys.argv[0], "at", "0"], sys.argv[1:]
exec(open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "dis.py")).read().split("cmd, arg =")[0])

HP_STORE_NEXT = 0x212B69        # instruction after the HP store; a code cave may sit in between
REG = {0: "rax", 1: "rcx", 2: "rdx", 3: "rbx", 4: "rsp", 5: "rbp", 6: "rsi", 7: "rdi",
       8: "r8", 9: "r9", 10: "r10", 11: "r11", 12: "r12", 13: "r13", 14: "r14", 15: "r15"}

def rf_entry(rva):
    i = bisect.bisect_right(starts, rva) - 1
    if i < 0:
        return None
    b, e = funcs[i]
    if not (b <= rva < e):
        return None
    pva, _, _ = secs[".pdata"]
    # find the raw unwind RVA for this entry
    lo, hi = 0, secs[".pdata"][1] // 12
    base_off = off(pva)
    while lo < hi:  # entries are sorted by begin
        mid = (lo + hi) // 2
        bb, ee, uu = struct.unpack_from("<III", data, base_off + mid * 12)
        if bb < b: lo = mid + 1
        elif bb > b: hi = mid
        else: return bb, ee, uu
    return None

def unwind_frame(rip_rva, regs, mem):
    """Undo one frame. regs: dict name->int (absolute). Returns caller rip (absolute) or None."""
    ent = rf_entry(rip_rva)
    if ent is None:            # leaf: return address at [rsp]
        ra = mem(regs["rsp"]); regs["rsp"] += 8; return ra
    begin, _, unw = ent
    primary = True
    while True:
        o = off(unw)
        verflags, prolog_size, count, fr = data[o], data[o + 1], data[o + 2], data[o + 3]
        flags = verflags >> 3
        frame_reg, frame_off = fr & 0xF, fr >> 4
        prolog_off = rip_rva - begin if primary else 0xFFFF
        codes = [struct.unpack_from("<BB", data, o + 4 + 2 * i) for i in range(count)]
        i = 0
        while i < count:
            code_off, opb = codes[i]
            op, info = opb & 0xF, opb >> 4
            nslots = {0: 1, 1: 2 if info == 0 else 3, 2: 1, 3: 1, 4: 2, 5: 3, 8: 2, 9: 3, 10: 1}.get(op, 1)
            if code_off <= prolog_off or not primary or prolog_off >= prolog_size:
                if op == 0:
                    regs[REG[info]] = mem(regs["rsp"]); regs["rsp"] += 8
                elif op == 1:
                    sz = codes[i + 1][0] | codes[i + 1][1] << 8
                    sz = sz * 8 if info == 0 else sz | (codes[i + 2][0] | codes[i + 2][1] << 8) << 16
                    regs["rsp"] += sz
                elif op == 2:
                    regs["rsp"] += info * 8 + 8
                elif op == 3:
                    regs["rsp"] = regs[REG[frame_reg]] - frame_off * 16
                elif op == 4:
                    so = (codes[i + 1][0] | codes[i + 1][1] << 8) * 8
                    regs[REG[info]] = mem(regs["rsp"] + so)
                elif op == 5:
                    so = codes[i + 1][0] | codes[i + 1][1] << 8 | (codes[i + 2][0] | codes[i + 2][1] << 8) << 16
                    regs[REG[info]] = mem(regs["rsp"] + so)
                elif op == 10:
                    raise ValueError("machine frame")
            i += nslots
        if flags & 4:  # UNW_FLAG_CHAININFO
            co = o + 4 + 2 * (count + (count & 1))
            begin, _, unw = struct.unpack_from("<III", data, co)
            primary = False
            continue
        break
    ra = mem(regs["rsp"]); regs["rsp"] += 8
    return ra

def chain(line, depth=16):
    idx, regtxt, sttxt = line.rstrip("\n").split(",", 2)
    rip, rsp, rbx, rbp, rsi, rdi, r12, r13, r14, r15, mbase = (int(x, 16) for x in regtxt.split())
    stack = [int(x, 16) for x in sttxt.split()]
    rsp0 = rsp
    def mem(a):
        k = (a - rsp0) // 8
        if (a - rsp0) % 8 or not 0 <= k < len(stack):
            raise IndexError("stack read out of dump at %X" % a)
        return stack[k]
    regs = dict(rsp=rsp, rbx=rbx, rbp=rbp, rsi=rsi, rdi=rdi, r12=r12, r13=r13, r14=r14, r15=r15)
    out = []
    if not mbase <= rip < mbase + 0x800000:   # in a code cave: continue as if at the original store
        out.append("cave")
        rip = mbase + HP_STORE_NEXT
    try:
        for _ in range(depth):
            rva = rip - mbase
            if not 0 < rva < 0x800000:
                out.append("?%X" % rip); break
            out.append("%X" % rva)
            rip = unwind_frame(rva, regs, mem)
    except (IndexError, ValueError) as e:
        out.append("[%s]" % e)
    return int(idx), out

if __name__ == "__main__":
    path = _args[0]
    depth, rows, summary = 16, None, "--summary" in _args
    if "--depth" in _args: depth = int(_args[_args.index("--depth") + 1])
    if "--rows" in _args:
        a, b = _args[_args.index("--rows") + 1].split("-"); rows = (int(a), int(b))
    cnt = collections.Counter(); first = {}
    for line in open(path):
        i, ch = chain(line, depth)
        if rows and not rows[0] <= i <= rows[1]:
            continue
        if summary:
            key = " ".join(ch); cnt[key] += 1; first.setdefault(key, i)
        else:
            print(i, " <- ".join(ch))
    for key, n in cnt.most_common():
        print(f"{n:5d}x (first row {first[key]}): {key.replace(' ', ' <- ')}")
