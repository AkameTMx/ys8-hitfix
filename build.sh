#!/bin/sh
# Builds build/dinput8.dll with a MinGW-w64 cross compiler (Linux, macOS, MSYS2, WSL).
# Usage:  ./build.sh                       (uses x86_64-w64-mingw32-gcc)
#         CC=x86_64-w64-mingw32-clang ./build.sh
set -e
cd "$(dirname "$0")"
CC="${CC:-x86_64-w64-mingw32-gcc}"
mkdir -p build
"$CC" -O2 -Wall -Wextra -Wno-unused-parameter -shared -static -s \
  -o build/dinput8.dll src/ys8_hitfix.c -lbcrypt
cp src/ys8_hitfix.ini build/ys8_hitfix.ini
echo "Built build/dinput8.dll"
