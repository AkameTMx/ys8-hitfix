# Building

The fix is a single C file, `src/ys8_hitfix.c`, built as a 64-bit Windows DLL named `dinput8.dll`. It
uses GNU-style inline assembly, so it needs a **MinGW-w64** toolchain (GCC or Clang). MSVC isn't
supported as-is.

The DLL links only against Windows system libraries: `kernel32`, `bcrypt` and the Universal C Runtime,
which ships with Windows 10 and 11.

## Windows

1. Download an llvm-mingw release from <https://github.com/mstorsjo/llvm-mingw/releases>, pick
   `llvm-mingw-<date>-ucrt-x86_64.zip`, and extract it anywhere (nothing is installed system-wide).
2. From the repository folder:

   ```bat
   build.cmd C:\path\to\llvm-mingw-<date>-ucrt-x86_64
   ```

   Alternatively, set the `LLVM_MINGW` environment variable to that folder, or put its `bin` folder on
   `PATH`, and run `build.cmd` with no arguments.

MSYS2 also works: install `mingw-w64-ucrt-x86_64-gcc` and run `./build.sh` from a UCRT64 shell with
`CC=gcc`.

## Linux / macOS / WSL

Install a MinGW-w64 cross compiler, e.g.:

- Debian/Ubuntu: `sudo apt install gcc-mingw-w64-x86-64`
- Fedora: `sudo dnf install mingw64-gcc`
- macOS (Homebrew): `brew install mingw-w64`

Then:

```sh
./build.sh                                   # uses x86_64-w64-mingw32-gcc
CC=x86_64-w64-mingw32-clang ./build.sh       # or llvm-mingw's clang
```

## Output

```
build/dinput8.dll
build/ys8_hitfix.ini
```

Compiler flags: `-O2 -shared -static -s`, linked with `-lbcrypt`. `-s` strips symbols; leave it out if
you want to debug.

## Checking a build

The DLL should export `DirectInput8Create`, `DllCanUnloadNow`, `DllGetClassObject`,
`DllRegisterServer` and `DllUnregisterServer`, and import only `KERNEL32.dll`, `USER32.dll` (marker
key), `bcrypt.dll` and `api-ms-win-crt-*` DLLs. For example, with llvm-mingw:

```sh
llvm-objdump -p build/dinput8.dll | grep -E "DLL Name|^\s+[0-9]+\s+\S+$"
```

## Making a release

1. Bump `FIX_VERSION` in `src/ys8_hitfix.c` and add an entry to `CHANGELOG.md`.
2. Build.
3. Zip `build/dinput8.dll`, `build/ys8_hitfix.ini` and a short install note into
   `ys8-hitfix-<version>.zip`.
4. Publish the zip as a GitHub release, with its SHA-256 in the release notes.

Never include any file from the game in the repository or the release.
