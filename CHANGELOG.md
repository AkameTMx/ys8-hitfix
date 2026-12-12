# Changelog

## 1.0.0
- First release.
- Proxy `dinput8.dll` that holds back repeat hits from hitbox objects that weren't retired after
  their hit (one hit per hitbox per monster, with same-frame and address-reuse exceptions).
- Executable hash check (Steam `ys8.exe` 1.0.0.1), pattern-based hook location, optional log file.
