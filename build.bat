@echo off
rem build.bat - HOST BOOTSTRAP ONLY.
rem This is the one-time host build of mycl itself. The compiler produced here
rem does NOT invoke cl.exe at runtime: the default path is the pure mycl backend.
rem A future self-hosting milestone will replace this with a mycl-built mycl.
where cl >nul 2>nul
if errorlevel 1 (
    call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvarsall.bat" x64 >nul 2>nul
)
cl /nologo /EHsc /std:c++17 /utf-8 /O2 /GL /Gy /Gw /Oi /Ot /W4 /WX /permissive- /guard:cf /sdl /D_CRT_SECURE_NO_WARNINGS /Fe:mycl.exe ^
   src\main.cpp src\tokenizer.cpp src\formatter.cpp src\driver.cpp src\make.cpp ^
   src\pe.cpp src\seh.cpp src\bootstrap.cpp src\dbg.cpp src\fuzz.cpp ^
   src\x64.cpp src\pegen.cpp src\native.cpp src\nfront.cpp src\wdk.cpp src\robust.cpp ^
   /link /LTCG
if errorlevel 1 exit /b 1
echo Host bootstrap OK: mycl.exe
echo Runtime backend check: mycl samples\native_return.c -o native_return.exe
