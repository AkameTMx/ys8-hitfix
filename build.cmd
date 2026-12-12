@echo off
rem Builds build\dinput8.dll on Windows with llvm-mingw (https://github.com/mstorsjo/llvm-mingw).
rem Usage:  build.cmd                    (x86_64-w64-mingw32-clang must be on PATH, or LLVM_MINGW set)
rem         build.cmd C:\llvm-mingw      (folder of an extracted llvm-mingw ucrt x86_64 release)
setlocal
set CC=x86_64-w64-mingw32-clang.exe
if not "%~1"=="" set LLVM_MINGW=%~1
if defined LLVM_MINGW set CC="%LLVM_MINGW%\bin\x86_64-w64-mingw32-clang.exe"
set OUT=%~dp0build
if not exist "%OUT%" mkdir "%OUT%"
%CC% -O2 -Wall -Wextra -Wno-unused-parameter -shared -static -s ^
  -o "%OUT%\dinput8.dll" "%~dp0src\ys8_hitfix.c" -lbcrypt || exit /b 1
copy /y "%~dp0src\ys8_hitfix.ini" "%OUT%\ys8_hitfix.ini" >nul
echo Built %OUT%\dinput8.dll
