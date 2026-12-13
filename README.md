# ys8-hitfix

A small, removable fix for **high-frame-rate bugs** in the PC version of *Ys VIII: Lacrimosa of DANA*:
the **damage bug** and **twitchy movement** when running.

Above 60 FPS, attacks (Adol's **Tornado Sword** is the best-known case) sometimes produce a sudden **burst
of damage numbers** that can wipe out a boss in a moment. The bug has been around since the January 2020
update that made high frame rates practical, and it was never patched. The usual workaround is capping
the game at 60 FPS.

Running is also affected: above 60 FPS the character visibly **twitches** on small stick corrections
while running, which doesn't happen at 60 FPS.

With this fix you can play at any frame rate and get the same combat results and the same movement
feel as at 60 FPS.

---

## Contents
- [What the bug is](#what-the-bug-is)
- [What the fix does](#what-the-fix-does)
- [Twitchy movement when running](#twitchy-movement-when-running)
- [Download and install](#download-and-install)
- [Uninstall](#uninstall)
- [Settings](#settings)
- [Supported versions](#supported-versions)
- [Compatibility](#compatibility)
- [FAQ](#faq)
- [Building from source](#building-from-source)
- [Further documentation](#further-documentation)
- [License and disclaimer](#license-and-disclaimer)
- [AI assistance](#ai-assistance)

---

## What the bug is

Every attack in the game creates short-lived **hitbox** objects. At 60 FPS each hitbox lands **one hit**
on a monster and then goes away; multi-hit skills like Tornado Sword create a new hitbox for each of their hits.

Above 60 FPS, some hitboxes **aren't removed after their hit**. For a fraction of a second they
keep connecting **on every rendered frame**. At high frame rates that's dozens to hundreds of extra
hits, often spread across several parts of a large monster. The more frames per second, the more extra
hits, which is why the burst is worst on high-refresh monitors and with an uncapped frame rate.

The bug was characterised by logging every change to an enemy's HP at different frame rates and
tracing which game code each hit came from. See [docs/TECHNICAL.md](docs/TECHNICAL.md).

## What the fix does

The fix is a single `dinput8.dll` that the game loads from its own folder. It passes all DirectInput
(controller/keyboard) calls straight through to the real Windows `dinput8.dll`. When the game starts it:

1. **Checks the game executable** against the one supported build and does nothing if it doesn't match.
2. **Finds the point where a confirmed hit is passed to the game's damage routine**, by byte pattern.
3. **Restores the 60 FPS rule** there: each hitbox can hit each monster once. A repeat hit from a hitbox
   that has already hit is reported to the game as a miss.

Above 60 FPS a stuck hitbox can also hit several parts of a large monster in the same frame; at 60 FPS
that practically never happens, so those extra hits are held back too. The one exception: a **new**
hitbox is never held back, even if the game reuses an old hitbox's memory address.

At 60 FPS the fix leaves combat unchanged. Above 60 FPS it removes the bursts, and per-hit damage and
hit timing match 60 FPS.

No game files are changed on disk. Everything happens in memory while the game runs.

## Twitchy movement when running

When running, the character **leans into turns**. Each frame the game moves the lean a fixed fraction
of the way toward its target, a fraction chosen for 60 FPS. A controller's stick input reaches the game
in small steps, so the lean target pulses slightly on small corrections. At 60 FPS the smoothing hides
those pulses. At higher frame rates the same per-frame fraction is applied many more times per second,
so the lean follows every pulse and the character twitches. Keyboard input doesn't show it, because
its direction doesn't change in small steps.

The fix adjusts that fraction to the actual frame time, so the lean is smoothed **the same per second
as at 60 FPS**. At 60 FPS nothing changes. Details in [docs/TURN_LEAN.md](docs/TURN_LEAN.md).

## Download and install

1. Download `ys8-hitfix-<version>.zip` from the **Releases** page.
2. Close the game.
3. Extract `dinput8.dll` and `ys8_hitfix.ini` into the game folder, next to `ys8.exe`.
   On Steam: right-click the game > **Manage** > **Browse local files**.
4. Start the game.

To check that it's working, open `ys8_hitfix.log`, which is created next to the DLL. It should contain:

```
... ys8.exe build recognised (Steam 1.0.0.1)
... fix applied: hook at ys8.exe+..., damage handler ys8.exe+...
... turn-lean fix applied: hook at ys8.exe+..., lerp ys8.exe+...
```

During play, a line `held repeat hits from stuck hitbox ...` appears each time the fix stops a burst.
A summary line is added when the game exits.

## Uninstall

Close the game and delete `dinput8.dll`, `ys8_hitfix.ini` and `ys8_hitfix.log` from the game folder.
That's all; nothing else is touched.

## Settings

`ys8_hitfix.ini` (optional; defaults are used if it's missing):

| Key | Default | Meaning |
|---|---|---|
| `Enabled` | `1` | `0` = the DLL only passes DirectInput through and the game runs unmodified |
| `HitFix` | `1` | the damage fix (`0` = off) |
| `TurnLeanFix` | `1` | the running/turning smoothness fix (`0` = off) |
| `LogToFile` | `1` | write `ys8_hitfix.log` (startup checks, stopped bursts, totals at exit) |
| `CheckExeHash` | `1` | refuse to patch anything but the supported `ys8.exe`. Keep this at `1` |
| `IdleMs` | `60` | a hitbox that hasn't tried to hit a monster for this long counts as a new hitbox |
| `SameFrameUs` | `0` | `0` = strictly one hit per hitbox per monster. A value above 0 also allows extra hits on other parts within that many microseconds of the first (1.0.0 used `500`, which let small bursts through) |
| `Diagnostics` | `0` | `1` = record every hit decision to `ys8_hitfix_diag.csv`, useful for bug reports |
| `MarkerKey` | `119` (F8) | with `Diagnostics=1`, pressing this key writes a marker line, e.g. right after something odd happens |

You shouldn't need to change `IdleMs` or `SameFrameUs`; see [docs/TECHNICAL.md](docs/TECHNICAL.md)
for what they do.

## Supported versions

| Store | Executable | Status |
|---|---|---|
| Steam | `ys8.exe` 1.0.0.1 (64-bit, January 2020 update and later), SHA-256 `C1646BB4F552E828616AB09E383A3DE5B86F8B7564C938A0A76C52565CC1D687` | supported |
| GOG | — | not tested; the fix will log "unknown build" and do nothing |

To check your build, compare the SHA-256 of your `ys8.exe` (PowerShell: `Get-FileHash ys8.exe`).
If you have another build and want it supported, open an issue with its hash.

## Compatibility

- **Special K, ReShade and other graphics mods:** these work on the rendering side and don't touch the
  game's combat code, so they shouldn't conflict. The only catch is the **file name**: only one file in
  the game folder can be called `dinput8.dll`. If another mod wants that name, install it under a
  different name (for Special K use global injection, or a local `dxgi.dll` / `d3d11.dll`).
- **Cheat Engine tables** that patch the same spots (ys8.exe+2E0EAC, ys8.exe+223FFE) will conflict.
  Tables that only read memory, or patch other code, are fine.
- **Co-op mode** (`--coop`): not specifically tested.

## FAQ

**Does this change the game's balance?**
No. It enforces the rule the game already follows at 60 FPS. At 60 FPS the fix holds back nothing.

**Will a skill now do less damage than intended?**
Only the duplicate hits from stuck hitboxes are removed. Every hitbox still lands its hit, and
multi-hit skills still land all of their hits, because each of those hits is its own hitbox.

**Is it safe for saves?**
The fix doesn't read or write save data. As with any mod, backing up your saves first is a good idea.

**Do I still need to cap the frame rate?**
Not for these bugs. Cap or V-Sync as you like for smoothness.

**Can I use only one of the fixes?**
Yes. Set `HitFix=0` or `TurnLeanFix=0` in `ys8_hitfix.ini`.

**Something still looks wrong.**
Set `Diagnostics=1`, play until it happens, press F8 right after, close the game, and attach
`ys8_hitfix_diag.csv` and `ys8_hitfix.log` to an issue. Note that a few damage numbers close together
are normal: overlapping skills (e.g. two Tornado Swords) can tick at the same moment at 60 FPS too.

**It says "unknown build" in the log.**
Your `ys8.exe` differs from the supported one. The fix deliberately does nothing in that case.

## Building from source

The fix is one C file with no dependencies beyond Windows itself.

- **Windows:** extract an [llvm-mingw](https://github.com/mstorsjo/llvm-mingw/releases) release
  (`*-ucrt-x86_64.zip`), then run `build.cmd C:\path\to\llvm-mingw`.
- **Linux / macOS / MSYS2 / WSL:** install a MinGW-w64 cross compiler, then run `./build.sh`.

Output: `build/dinput8.dll` and `build/ys8_hitfix.ini`. Details in [docs/BUILDING.md](docs/BUILDING.md).

## Further documentation

- [docs/TECHNICAL.md](docs/TECHNICAL.md): how the bug was found, the root cause, and exactly how the
  fix works (hook site, byte patterns, decision rule).
- [docs/TURN_LEAN.md](docs/TURN_LEAN.md): the movement fix: cause, hook and how it was found.
- [docs/BUILDING.md](docs/BUILDING.md): toolchains, build options, making a release.
- [docs/TESTING.md](docs/TESTING.md): how to measure the bug and verify the fix yourself.
- [docs/RESEARCH_NOTES.md](docs/RESEARCH_NOTES.md): detailed findings, offsets, call chain and pitfalls, for
  anyone continuing the investigation.
- [research/](research/): the Cheat Engine and Python tools used during the investigation.

## License and disclaimer

The source code in this repository is released under the [MIT License](LICENSE).

This is an unofficial fan fix. It isn't affiliated with or endorsed by Nihon Falcom, NIS America or
PH3 Games. *Ys VIII: Lacrimosa of DANA* and related names are trademarks of their respective owners.
The repository contains no game code, data or assets. You need your own copy of the game.

## AI assistance

**This patch was made with AI assistance.** The investigation, the analysis tools, the fix's source code
and this documentation were produced with the help of an AI coding assistant (Anthropic's Claude, via
Claude Code). A human directed the work, played every test run in the actual game, and checked the
results. The fix was verified in-game, but review the code yourself if you want to be sure of what it
does. Issues and corrections are welcome.
