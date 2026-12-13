# Measuring the bug and verifying the fix

These steps reproduce the measurements behind the fix. You need Cheat Engine 7.x and Python 3, and a
save near an enemy you can hit repeatedly. A large, multi-part enemy shows the bug best.

## Setup

1. Back up your save folder (`savedata` in the game folder).
2. Start the game and attach Cheat Engine to `ys8.exe`.
3. Find the enemy's HP: value type **Float**, scan **Unknown initial value**, then alternate
   **Decreased value** (after hitting it) and **Unchanged value** (after waiting) until a few addresses
   remain. The right one drops on every hit.
   The HP of a multi-part enemy lives on its body; hits on parts are passed on to it.
4. Open **Table > Show Cheat Table Lua Script**, paste `research/ys8_hplog.lua`, edit `LOGDIR` at the
   top if you like (default: your TEMP folder), and click **Execute script**.
5. In the logger window, enter the HP address, keep the type on **Float**, set a run label, and use
   **Start run** / **Stop run** around each test.

Frame rate caps can be set with your GPU driver (e.g. Radeon Chill with equal min/max, NVIDIA Max Frame
Rate), RTSS or Special K.

## Suggested runs

| Label | Frame rate | Fix | What to do |
|---|---|---|---|
| `base_60` | 60 | off | use Tornado Sword a few times, then a few normal attacks; repeat for ~30 s |
| `base_uncapped` | uncapped | off | the same; bursts should appear |
| `fix_60` | 60 | on | the same; should match `base_60` |
| `fix_uncapped` | uncapped | on | the same; no bursts |

"Fix off" = rename or remove `dinput8.dll`, or set `Enabled=0` in `ys8_hitfix.ini`, then restart the game.

## Analysis

```sh
python research/analyze_logs.py %TEMP%      # or the folder you set as LOGDIR
```

This prints, per log: hits, damage, hits per "cast" (hits grouped by pauses), the median damage per hit,
and **Max burst**, the most hits landing within one ~16 ms timer tick.

What to look for:
- **Unfixed, uncapped:** chains of many hits a few milliseconds apart, a high Max burst, and much more
  total damage than at 60 FPS for the same inputs.
- **Fixed, any frame rate:** Max burst comparable to 60 FPS, the same damage per hit, and Tornado Sword ticks
  about a third of a second apart.

The fix's own log (`ys8_hitfix.log`) lists every stuck hitbox it stopped and prints totals when the game
exits. At 60 FPS the "held back" total should stay at or near zero.

## Diagnostic mode (no Cheat Engine needed)

Set `Diagnostics=1` in `ys8_hitfix.ini`. The fix then writes `ys8_hitfix_diag.csv` next to the DLL with
one row per hit attempt that reached the damage call: time (µs since start), thread, decision
(`N` new hitbox, `R` reused address, `S` same frame (only with `SameFrameUs` > 0), `H` held back),
hitbox, monster (root), hurtbox, attack data pointer, and the damage routine's result (non-zero = it
landed; `-1` = not called). Pressing F8 (`MarkerKey`) adds an `M` row. Pointers change between sessions.

Useful comparisons, uncapped vs 60 FPS: landed hits per hitbox, hits per tick of the most common attack
(Tornado Sword's ticks are about a third of a second apart), and the most landed hits in any 50 ms.

## Movement (turn lean)

1. Add Adol's lean to a Cheat Engine table: Float at object + `0x3760` (object = HP address − 0x1088).
2. Run uncapped with small stick corrections, with `TurnLeanFix=0` and then `1`. Without the fix the
   lean value jumps around and the body twitches; with it, it changes smoothly.
3. Run in a steady circle at 60 FPS and uncapped: the lean should settle at about the same value.

## Notes

- Timestamps come from the system tick count (~16 ms resolution). The Cheat Engine breakpoint itself
  slows the game a little whenever it fires, so bursts measured without the fix are a lower bound.
- `research/rehit_throttle.cea` is the Cheat Engine prototype of the fix. It refuses to load while the
  DLL is installed, because the hook site is already patched.
