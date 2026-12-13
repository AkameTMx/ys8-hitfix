# Research notes (for whoever continues this work)

Condensed findings from the original investigation, so the work can be picked up without the original
notes. Read [TECHNICAL.md](TECHNICAL.md) first; this file adds the details and pitfalls.

All addresses are RVAs in Steam `ys8.exe` 1.0.0.1 (SHA-256 `C1646BB4…D687`, image base `0x140000000`,
PE32+, not packed; the code on disk matches memory). `ys8.exe` imports one function from `DINPUT8.dll`
(hence the proxy). It also imports `dxgi.dll`, `d3d11.dll`, `XINPUT9_1_0.dll`, `WINMM.dll`,
`steam_api64.dll` and others.

## Toolkit (in `research/`)

| Need | Tool |
|---|---|
| exact damage per hit, timestamps | `ys8_hplog.lua`: hardware write breakpoint on enemy HP |
| which code path delivered a hit | `ys8_hplog.lua` with `DUMP_STACKS = true`, then `unwind.py <stacks.txt> --summary` |
| read game code | `dis.py func/at/callers/xref` (capstone; set `YS8_EXE`) |
| every decision of the installed DLL | set `Diagnostics=1` in `ys8_hitfix.ini` → `ys8_hitfix_diag.csv` (t_us, thread, kind N/R/S/H/M, hitbox, root, target, attack, damage-handler result); F8 writes an `M` marker |
| test a candidate fix live | write it as a CE auto-assembler script (see `rehit_throttle.cea`: hook, counters, decision ring) |
| compare runs | `analyze_logs.py` |

Workflow that worked: measure at 60 vs uncapped → trace with stacks → prototype the fix in CE with a
decision ring → compare decisions hitbox by hitbox → port to the DLL → replay recorded decisions through
the DLL's C logic (compile a harness that `#include`s `ys8_hitfix.c` and overrides
`QueryPerformanceCounter`) → in-game check.

## Entity layout (offsets used)

| Offset | Type | Meaning |
|---|---|---|
| `+0x78` | int | side/type: 1 = player party, 4 = enemy |
| `+0x1084` | float | max HP |
| `+0x1088` | float | current HP |
| `+0x8B0` | ptr | parent body (non-zero only for parts of multi-part enemies) |
| `+0x9B0`, `+0x9B8`, `+0x9BC` | flags | status bits (seen tested near the HP code) |
| `+0xE0` | float | per-character frame time in **1/30 s** units (0.5 at 60 FPS, ~0.15 at 200 FPS) |
| `+0x900` | float | facing angle, radians, wrapped to ±π (π = north) |
| `+0x904` | float | another angle wrapped the same way (not investigated) |
| `+0x908` | float | target − facing, wrapped (this frame's turn demand) |
| `+0x90C` | float | target facing from the stick (atan2 + π), can briefly exceed ±π |
| `+0x910`, `+0x91C` | float | turn-speed factors (max turn per frame = these × `+0xE0`) |
| `+0x3760` | float | body lean into turns, radians, ±0.349 max (only while running) |
| `+0x500`, `+0x504` | float | velocity (x, z); `+0x4F0` = vector damped each frame |
| `+0x38F4`, `+0x3900` | float | timers checked in the damage handler (not investigated) |

Parts of multi-part enemies have HP 999999, which the game resets to max after every hit, and pass
damage to the body.

## Hit record / hitbox (at the hook site)

- Hit record = `rbx` (also passed as `r9`): `+0x00` = attack data pointer (shared by all hits of one
  attack type; useful to tell attacks apart), `+0x18` = **hitbox object**.
- Hitbox object (`r15` inside `2E00D0`): `+0x320` = owner entity, `+0x260/+0x264` = floats (size/range),
  `+0x340` bit 1, `+0x347` byte, `+0x2DC/+0x2E4/+0x2E8` = flag words, `+0x2EC |= 0x400000` is set at
  `2E0E79` just before the damage call on one path (looks like a "has hit" flag; **unconfirmed**, a
  lead for finding the retirement logic).

## Call chain (return addresses from stack unwinding)

```
HP store  212B61  movss [rdi+0x1088], xmm2    (chunk 2129F5 of function 211B8B)
  <- 49DA32  (49D800: part -> parent relay, rcx = [part+0x8B0], calls parent vtable+0x3C8)
  <- 49E062  (49E010: thin wrapper)
  <- 219AA5  (214270: damage handler, part path via victim vtable+0x2D8 at 219AA2)
     or 2187B0 (214270: direct path via victim vtable+0x3C8 at 2187AE)
  <- 2E0EB1  (2E00D0: "attack connects", call at 2E0EAC = hook site)
  <- 2DF795  (2DF710: dispatch; if 2E00D0 returns 0 it calls 4A6610 instead)
  <- 3D23C7  (3CFF50: per-frame attack/collision update)  <- 3D37E1 <- 28D71C <- 1C6862 <- 1C4A08 <- 1C8D5F <- 52E9FE
```

`214270` arguments: `rcx` = unknown (constant across calls; possibly a world/manager object),
`rdx` = victim hurtbox, `r8` = pointer to a struct starting with float 1.0, `r9` = hit record.
It has no outer loop: one call applies one hit (a direct hit and a part relay can both write HP in
the same frame).

## Pitfalls that cost time

- **HP is a float.** A 4-byte integer scan still finds it (the bit pattern drops as HP drops), but the
  "damage" values are then meaningless, and a fake "2x damage" appears when HP crosses a power of two.
- **Multi-part enemies:** hits land on several hurtbox entities that all feed the body's HP, so one
  attack can produce several HP writes per frame.
- **Other Cheat Engine scripts** may already hook the HP store (e.g. god-mode tables put a code cave at
  `212B61`). The write breakpoint then reports `RIP` inside a cave below the module. `unwind.py`
  treats any RIP outside the module as "cave" and continues from `212B69`.
- **Heuristic stack scans** (qwords that look like code addresses) mix real return addresses with
  stale ones. Use real unwinding (`unwind.py`).
- **CE execute breakpoints with Lua callbacks missed many calls** to `214270`. Hardware *write*
  breakpoints on HP were reliable. Prefer code-cave logging (a ring buffer) for high-frequency events.
- `getTickCount` in CE Lua has ~16 ms resolution; the breakpoints slow the game during bursts.
- The player's controller can stop responding while CE's debugger is attached; keyboard still works.

## Measurements that drove the design

- At 60 FPS, each hitbox object hit a monster exactly once. The same address reappeared only after
  ≥ ~117 ms, as a new hitbox.
- Uncapped (~180–200 FPS), some hitboxes reached the hook site every frame (≤ 10 ms apart) for
  100–330 ms, across several parts. Single stuck hitboxes made 180–359 attempts while blocked.
- Burst windows lasted about the same real time at 60, 144 and uncapped; the hit count scaled with FPS.
  Tornado Sword ticks (~330 ms apart, ~9–10 per cast) and per-hit damage were the same at every frame rate.
- **Rejected:** a 60 Hz rate limit per (hitbox, hurtbox). It reduced the bursts but didn't remove them,
  because stuck hitboxes hit several parts in parallel and live for many frames.
- **1.0.0:** one hit per (hitbox, root monster), with same-frame (0.5 ms) and address-reuse (60 ms
  idle) exceptions. Removed the big bursts, but small ones (~4 hits) remained.
- **1.1.0 (current):** same-frame exception removed. Diagnostics showed that above 60 FPS a stuck
  hitbox's first frame often hits 3–4 targets (body + parts, one sometimes twice): same-frame hits
  were ~45% of landed hits uncapped vs 1 in a minute at 60 FPS. With the strict rule, landed hits per
  hitbox (~0.92), hits per Tornado Sword tick (~1.05, doubles = two overlapping casts, 4–5% of ticks at
  both rates) and the densest 50 ms window matched between uncapped and 60. All threads: one (the
  collision update runs on a single thread). Address reuse (`R`) gaps were seconds long in practice.

## Turn lean (movement fix, 1.2.0)

How it was found:
- Symptom: above 60 FPS, small stick corrections while **running** make the character twitch. Keyboard
  running is fine, camera is fine, `joy.cpl` and Steam Input showed clean stick input.
- Facing value: 694 candidates with a full-memory scan. Fix: find Adol's HP (Float exact), object =
  HP address − 0x1088 (check `+0x78` = 1), then scan only `object … object+0x6000` (CE Memory Scan
  Options Start/Stop) with turn → changed, stand still / run straight with keyboard → unchanged.
  Result: `+0x900` and `+0x90C`. **Don't** create/destroy a `createFoundList(getCurrentMemscan())` in
  CE Lua: it broke CE's own result list (access violation).
- "Find out what writes" → movement update `228C40` (writes at `22A2D7`, `22A595`, …). Static reading:
  max turn per frame is scaled by `+0xE0` (fine); the per-frame turn is passed to `223E40` (lean):
  target = ±20° × (turn/15°)², 0 if turn < 0.01 rad; lean = lerp(lean, target, 0.15 running / 0.75)
  via `1CE160` (`a + (b−a)·t`), called at `223FFE`. Run-start ramp: global `[[6CAC30]+0x181584]`
  counts `+0xE0` per frame from 45 up to 120 (time-based), lean × min(counter/60, 1).
- CE prototype `research/turnlean_fix.cea` with two switchable halves:
  - **Rejected:** dividing the per-frame turn by the frame-time factor. Stick input reaches the game in
    steps (single frames with a jump, frames with ~no change), so the jump frames were multiplied by
    ~3.3, squared by the lean formula → lean ~11× too large ("leaning into the ground").
  - **Adopted:** rate t → 1 − (1 − t)^f with f = 2 × `+0xE0` (1.0 at 60 FPS). Felt like 60 FPS; the lean
    in sustained turns looked the same at 60 and uncapped.
- Remaining per-frame thresholds (not changed, no visible effect found): `0x9AC` bit 4 "turning" flag
  set when |turn this frame| > 0.01 (`22A575`); the 0.01 threshold for the lean target itself.

## Open questions / next steps

1. Find where hitboxes are retired (start from `3CFF50` and the `+0x2EC` flag write at `2E0E79`).
   A fix there would repair the cause rather than filter the symptom.
2. Test other characters' skills (e.g. Laxia's throwing daggers), enemy attacks on the party (turn off
   any god mode), Flash Guard / Flash Move, bosses, co-op.
3. Support other builds (GOG): add hashes, check the patterns still match uniquely.
4. Other per-frame movement constants (velocity damping `1 − 0.01·[+0xE0]` at `22A37C`, the
   "turning" flag) are approximations or thresholds that may differ slightly above 60 FPS.
