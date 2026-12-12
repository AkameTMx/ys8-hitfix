"""Summarize Ys VIII HP logs written by ys8_hplog.lua.

Usage:  python analyze_logs.py log_dir_or_csv [...] [--gap MS]
Hits closer together than --gap ms (default 1500) count as one skill use ("cast").
"""
import csv, glob, os, statistics, struct, sys
from collections import Counter

def load(path):
    rows = []
    with open(path, newline="") as fh:
        raw = fh.readlines()
    # HP is really a float. Early logs read it as a 4-byte int: reinterpret those.
    as_int = any(l.startswith("#") and "type=4 Bytes" in l for l in raw)
    f = (lambda x: struct.unpack("<f", struct.pack("<i", int(x)))[0]) if as_int else float
    for r in csv.DictReader(l for l in raw if not l.startswith("#")):
        rows.append((int(r["t_ms"]), f(r["old"]) - f(r["new"]), r["writer"]))
    return rows

def casts_of(rows, gap):
    casts, cur = [], []
    for t, dmg, w in rows:
        if dmg <= 0:
            continue  # heals / resets
        if cur and t - cur[-1][0] > gap:
            casts.append(cur); cur = []
        cur.append((t, dmg, w))
    if cur:
        casts.append(cur)
    return casts

def fmt(xs):
    if not xs:
        return "-"
    m = statistics.mean(xs)
    return f"{m:.1f}" if len(xs) < 2 else f"{m:.1f} +-{statistics.stdev(xs):.1f}"

def main():
    args, gap = [], 1500
    it = iter(sys.argv[1:])
    for a in it:
        if a == "--gap":
            gap = int(next(it))
        else:
            args.append(a)
    if not args:
        args = [os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "logs")]
    files = []
    for a in args:
        files += [p for p in sorted(glob.glob(os.path.join(a, "*.csv"))) if not p.endswith("_calls.csv")] if os.path.isdir(a) else [a]

    print(f"| Log | Casts | Hits/cast | Damage/cast | Active ms/cast | Damage/hit (median) | Outlier hits | Max burst | Writers |")
    print(f"|---|---|---|---|---|---|---|---|---|")
    for path in files:
        rows = load(path)
        casts = casts_of(rows, gap)
        hits = [len(c) for c in casts]
        dmg = [sum(d for _, d, _ in c) for c in casts]
        active = [c[-1][0] - c[0][0] for c in casts]
        per_hit = [d for c in casts for _, d, _ in c]
        med = statistics.median(per_hit) if per_hit else 0
        outliers = sum(1 for d in per_hit if med and d > 1.8 * med)  # possible crit / Bleed
        times = [t for c in casts for t, _, _ in c]
        burst = max((sum(1 for u in times if 0 <= u - t <= 16) for t in times), default=0)  # hits within one ~16 ms timer tick
        writers = Counter(w for c in casts for _, _, w in c)
        wtxt = ", ".join(f"{w}x{n}" for w, n in writers.most_common(3))
        print(f"| {os.path.basename(path)} | {len(casts)} | {fmt(hits)} | {fmt(dmg)} | {fmt(active)} "
              f"| {med:.2f} | {outliers} | {burst} | {wtxt} |")

if __name__ == "__main__":
    main()
