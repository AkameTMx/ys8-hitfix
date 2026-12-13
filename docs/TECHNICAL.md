# Technical notes

This document explains how the damage bug was investigated, what causes it, and how the fix works. The
movement (turn lean) fix is described in [TURN_LEAN.md](TURN_LEAN.md). Addresses
are offsets from the base of `ys8.exe` (default image base `0x140000000`) for the supported Steam build
1.0.0.1. Function names are descriptive labels, not the game's own.

## 1. Symptoms

- Above 60 FPS, a Tornado Sword (or a mix of Tornado Sword and normal attacks) is sometimes followed, often about a
  second later, by a **burst** of damage numbers. Bursts often come in pairs.
- Capping the game at 60 FPS makes the bursts go away (almost entirely; see §4).
- The bug appeared with the January 2020 update, which added high-refresh support. That update made
  animations frame-rate independent but did not mention hit registration.

## 2. Method

1. **Measure.** A Cheat Engine Lua script set a hardware write breakpoint on a test enemy's HP and
   logged every change with a timestamp (`research/ys8_hplog.lua`). Runs at 60, 144 and uncapped
   frame rates, with Tornado Sword alone, normal attacks alone and a mix, gave per-hit damage, hits per skill
   use and hit timing.
2. **Trace.** For every HP change the logger saved the registers and a raw copy of the stack. Those
   were unwound offline using the x64 unwind tables (`.pdata`/`UNWIND_INFO`) in `ys8.exe`, which gave
   the exact call chain of each hit.
3. **Experiment.** Candidate fixes were tried as Cheat Engine auto-assembler scripts
   (`research/rehit_throttle.cea`). The script also recorded every decision in a ring buffer, so the
   game's hit attempts could be compared hitbox by hitbox at 60 FPS and uncapped.
4. **Implement.** The rule that matched 60 FPS behaviour was turned into the proxy DLL.
5. **Refine.** The DLL's diagnostic mode (`Diagnostics=1`) logs every decision with hitbox, target,
   attack and the damage handler's result. Comparing uncapped and 60 FPS with it led to the stricter
   1.1.0 rule (§5).

## 3. Where hits are applied

Every hit, normal or part of a burst, follows the same call chain:

```
per-frame attack/collision update            ys8.exe+3CFF50
  -> hit dispatch                            ys8.exe+2DF710
    -> "attack connects with target"         ys8.exe+2E00D0
         call damage handler                 ys8.exe+2E0EAC   <-- hook site
      -> damage handler                      ys8.exe+214270
        -> (direct hit)  victim->vtable[0x3C8] ................ HP store
        -> (part hit)    victim->vtable[0x2D8] -> parent->vtable[0x3C8] -> HP store
```

At the hook site the registers hold:

| Register | Meaning |
|---|---|
| `rbx` (= `r9`, 4th argument) | hit record; `[rbx+0x18]` = **hitbox object** |
| `r14` (= `rdx`, 2nd argument) | **target hurtbox** (entity) |
| `rax` after the call | non-zero = the hit landed |

Large enemies are made of a **body** entity plus several **part** entities. A part has a pointer to its
body at `+0x8B0` and passes any damage it takes on to the body. The body's HP is a float at `+0x1088`
(max HP at `+0x1084`).

## 4. Root cause

Comparing hit attempts by hitbox object:

- **60 FPS:** each hitbox object lands exactly **one** hit on a monster and is then gone. Multi-hit
  skills create a new hitbox for each hit; Tornado Sword's ticks, for example, come about a third of a second
  apart.
- **Above 60 FPS:** most hitboxes still behave that way, but some **aren't retired after their hit**.
  For roughly 0.1–0.3 s they pass the collision test and reach the hook site **on every frame**, often
  on several parts of the monster at once. That's the burst, and the number of extra hits grows with
  frame rate.
- Stuck hitboxes often appear in pairs a few milliseconds apart, and in its first frame a stuck
  hitbox frequently connects with several parts of a multi-part monster at once.
- The same thing can occasionally happen at 60 FPS, on a much smaller scale.

Why the hitbox isn't retired has not been pinned down in the game code. A plausible explanation,
consistent with the January 2020 update moving animation to real time, is that whatever retires
hitboxes runs on a different clock than the per-frame collision pass. The fix doesn't depend on that
detail.

An earlier hypothesis, that a frame-counted re-hit cooldown on a single hitbox was to blame, was tested
with a 60 Hz rate limit per hitbox and target. That limit reduced but didn't remove the bursts, because
stuck hitboxes hit several parts of a monster in parallel and stay alive for many frames.

## 5. The fix

### Rule

For each pair (hitbox object, root monster), where root monster = `[target+0x8B0]` if non-zero, else
the target:

| Situation | Decision |
|---|---|
| first attempt by this hitbox on this monster | allow |
| this hitbox hasn't attempted this monster for more than `IdleMs` (default 60 ms) | allow: the address was reused by a new hitbox |
| anything else | **hold back** |

Every attempt refreshes the idle timer, so a stuck hitbox that keeps trying stays held back until it
goes away. A held-back hit skips the damage handler and returns 0, the same result the game gets when an
attack doesn't land.

Why these values:
- The game was observed reusing a hitbox address only after a noticeably longer pause than 60 ms.
- A stuck hitbox retries every frame, which is under 34 ms even at 30 FPS.
- A first-frame exception for hits on several parts at once (`SameFrameUs`, 0.5 ms in 1.0.0) turned out
  to be wrong: above 60 FPS a stuck hitbox's first frame often hit the body and up to three parts
  (sometimes one part twice), which still showed as small bursts. At 60 FPS that happened about once a
  minute. Since 1.1.0 the default is `SameFrameUs=0`: strictly one hit per hitbox per monster.

The state lives in a 4096-entry, 4-way set-associative table with least-recently-used replacement. If
an entry is evicted, the next attempt is treated as new, so the table fails *open*: at worst one extra
hit, never a lost legitimate hit.

### Hook

- Hook site pattern (unique in `.text`):
  `48 8B CE 48 89 44 24 20 E8 ?? ?? ?? ?? 41 83 7E 78 01 44 8B E0`
  The `E8` (`call damage handler`) is overwritten with a 5-byte `jmp` to a trampoline allocated within
  ±2 GB, which jumps to the stub inside the DLL.
- Damage handler prologue check (the call target must start with):
  `48 8B C4 4C 89 48 20 48 89 48 08 55 56 57 41 54`
- The stub saves the volatile registers and `xmm0`–`xmm3`, calls `rh_decide(rbx, r14)`, restores
  everything, then either calls the original damage handler and jumps back after the call site, or
  sets `eax = 0` and jumps back.
- At load time the DLL computes the SHA-256 of `ys8.exe` (BCrypt) and refuses unknown builds unless
  `CheckExeHash=0`. Patching happens in `DllMain` before the game's own code runs. The real
  `dinput8.dll` is loaded from the system folder on the first DirectInput call, not inside `DllMain`.

### Verification summary

- Verified with the DLL's diagnostic mode (`Diagnostics=1`, every decision and the damage handler's
  result logged), playing uncapped and at 60 FPS in one session:
  - Landed hits per hitbox, the number of hits per Tornado Sword tick (including the occasional
    double tick when two Tornado Swords overlap), tick spacing and the densest 50 ms of hits matched
    between uncapped and 60 FPS.
  - At 60 FPS the fix held back only the rare stuck hitbox that also occurs there.
- Per-hit damage was the same at every frame rate (HP logger).
- The DLL's decision logic was replayed against attempts recorded from the live game and made the
  same decisions as the Cheat Engine prototype that was tested in-game.

## 6. Known limitations

- Tested with Adol's Tornado Sword and normal attacks against a multi-part monster. Other characters and
  skills, enemy attacks on the party, Flash Guard / Flash Move and bosses use the same code path but
  haven't been checked individually.
- Only the Steam build 1.0.0.1 is supported.
- The game code responsible for retiring hitboxes hasn't been identified, so the fix filters the
  symptom (duplicate hits) rather than repairing the retirement logic itself.
