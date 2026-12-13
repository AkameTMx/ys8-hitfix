# Movement fix: twitchy turn lean when running

Addresses are offsets from the base of `ys8.exe` for the supported Steam build 1.0.0.1. Function names
are descriptive labels, not the game's own.

## Symptoms

- Above 60 FPS, small stick corrections while **running** make the character visibly twitch, as if
  snapping between slightly different directions. The path itself stays smooth and the camera is fine.
- It appears with a controller, not with keyboard movement, and doesn't happen at 60 FPS. At 120 or
  144 FPS it's a little weaker than uncapped.
- The stick itself is clean: no jitter in Windows' controller test (`joy.cpl`), and enabling Steam
  Input changes nothing.

## Cause

Each frame, the character movement update (`228C40`):

1. Computes the **target facing** (`+0x90C`) from the stick with `atan2`.
2. Turns the **facing** (`+0x900`) toward it, by at most turn speed × the character's frame-time factor
   (`+0xE0`, in 1/30 s units: 0.5 at 60 FPS). This part is frame-rate independent.
3. Passes **this frame's turn** to the lean routine (`223E40`). While running, the lean routine sets a
   body-lean target from that turn and moves the current lean (`+0x3760`, up to ±20°) toward it:

   ```
   lean = lerp(lean, target, t)      // 1CE160: a + (b - a) * t, called at 223FFE
   t    = 0.15 while running (0.75 otherwise), applied once per frame
   ```

The rate `t` is per frame. At 200 FPS it's applied more than three times as often per second as at
60 FPS, so the lean's smoothing becomes about three times faster.

That matters because stick input reaches the game in small steps: on some frames the target direction
jumps, on the frames in between it barely moves. The lean target therefore pulses on small corrections.
At 60 FPS the smoothing averages the pulses out. At higher frame rates the lean follows each pulse, and
the character twitches. Keyboard directions don't change in small steps, so there's nothing to follow.

## Fix

At the call at `223FFE`, the rate is replaced with the rate that gives the same smoothing per second
as at 60 FPS:

```
f  = 2 × [character + 0xE0]      // frame time in 1/60 s units, 1.0 at 60 FPS
t' = 1 − (1 − t)^f
```

Over any time span, the lean then covers the same fraction of the distance to its target as at 60 FPS.
At 60 FPS, `f = 1` and `t' = t`, so nothing changes. `f` is limited to 0.001–4, and `t` outside (0, 1)
is passed through unchanged.

### Hook

- Site pattern (unique in `.text`):
  `F3 0F 10 83 60 37 00 00 41 0F 28 D3 0F 28 CE E8 ?? ?? ?? ?? 0F 28 74 24 60`
  (`movss xmm0,[rbx+3760]` / `movaps xmm2,xmm11` / `movaps xmm1,xmm6` / `call lerp` / ...). The call's
  target must be the lerp: `F3 0F 5C C8 F3 0F 59 CA F3 0F 58 C8 0F 28 C1 C3`.
- The call is redirected through a near trampoline to a stub that keeps `xmm0`/`xmm1`, computes `t'`
  from `xmm2` and `[rbx+0xE0]` (`rbx` = character), and then jumps to the original lerp.
- After the call, the game only uses `xmm0` and restores non-volatile registers, so the stub's use of
  volatile registers is safe.

## How it was found

1. Located the facing angle by scanning only inside Adol's character object. The object address is
   his HP address − `0x1088`, as known from the damage fix.
2. "Find out what writes to this address" led to the movement update. Its disassembly showed the turn
   step, the lean routine and its per-frame lerp.
3. Prototyped as a Cheat Engine script (`research/turnlean_fix.cea`) with two switchable corrections:
   - **Rejected:** dividing the turn of each frame by the frame-time factor before the lean is computed.
     Because input arrives in steps, frames with a jump got multiplied up, and the lean formula squares
     the turn. The character leaned far too much.
   - **Adopted:** the time-correct smoothing rate. In play it felt like 60 FPS, and the lean in
     sustained turns settled at about the same value at 60 FPS and uncapped.
4. In the DLL, verified offline against a mapped copy of the real `ys8.exe`: the pattern is found and
   patched, the stub returns the game's own result at 60 FPS, and after a fixed time span the lean
   matches between 60 FPS and 200 FPS.

## Limitations

- Tested with Adol on a DualSense. Other characters use the same routine.
- Other per-frame values in the movement code weren't changed because no visible effect was found: a
  "turning" flag set when the turn in one frame exceeds 0.01 rad, the same threshold for the lean
  target, and velocity damping as `1 − 0.01 × frame factor`.
