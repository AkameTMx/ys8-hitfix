# Changelog

## 1.1.0
- Stricter rule: strictly one hit per hitbox per monster (`SameFrameUs` now defaults to `0`). In 1.0.0
  a stuck hitbox's first frame could still hit several parts of a large monster at once above 60 FPS,
  which showed as small bursts of a few hits.
- New diagnostic mode (`Diagnostics=1`): logs every hit decision to `ys8_hitfix_diag.csv`; F8
  (`MarkerKey`) adds a marker. Off by default.

## 1.0.0
- First release.
- Proxy `dinput8.dll` that holds back repeat hits from hitbox objects that weren't retired after
  their hit (one hit per hitbox per monster, with same-frame and address-reuse exceptions).
- Executable hash check (Steam `ys8.exe` 1.0.0.1), pattern-based hook location, optional log file.
