# Research tools

Tools used to investigate the bug. You don't need any of them to use the fix.

| File | What it is |
|---|---|
| `ys8_hplog.lua` | Cheat Engine 7.x Lua script. Logs every change to an enemy's HP (hardware write breakpoint) to CSV, with optional damage-handler call logging, raw stack dumps for offline unwinding, and a dump of the prototype's decision ring. |
| `analyze_logs.py` | Summarises the CSV logs: hits, damage, hits per cast, damage per hit, max burst. Python 3, no dependencies. |
| `dis.py` | Static disassembly of `ys8.exe` from disk: function bounds from `.pdata`, callers, operand cross-references. Needs `pip install capstone`; set `YS8_EXE`. |
| `unwind.py` | Offline x64 stack unwinder for the stack dumps saved by `ys8_hplog.lua` (`DUMP_STACKS = true`); prints the exact call chain of every logged hit. Uses `dis.py`. |
| `turnlean_fix.cea` | Cheat Engine prototype of the turn-lean fix. Two halves switchable via the `tf_flags` bytes: `tf_flags+1` (smoothing per second, what the DLL does) and `tf_flags+0` (per-frame turn normalisation, rejected: makes the lean far too large; off by default). |
| `rehit_throttle.cea` | Cheat Engine auto-assembler prototype of the fix (same rule as the DLL), with counters (`rh_allowed`, `rh_blocked`) and a 4096-entry decision ring (`rh_ring`). Toggle it only while the game is paused. |

All of them are tied to the supported Steam build (`ys8.exe` 1.0.0.1). The `.cea` script checks the
original bytes at the hook site before patching.

See [../docs/TESTING.md](../docs/TESTING.md) for how to use them and [../docs/RESEARCH_NOTES.md](../docs/RESEARCH_NOTES.md) for the findings, offsets and pitfalls.
