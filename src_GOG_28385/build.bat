@echo off
rem Builds build\winmm.dll (the Overtime DLL, release) and, for the offline test, build\test\winmm.dll
rem (same code plus the self-test export) and build\selftest.exe.
rem Needs Visual Studio 2017 or later (any edition, or Build Tools) with the x64 C++ tools.
rem No C runtime is linked into the DLL.
setlocal
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" (echo Visual Studio not found. & exit /b 1)
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
if not defined VSDIR (echo Visual Studio C++ x64 tools not found. & exit /b 1)
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
cd /d "%~dp0"
if not exist build\test\dll mkdir build\test\dll
rem start clean: the links below take every .obj in the folder, so a leftover from an old source file must not stay
del /q build\*.obj build\test\dll\*.obj 2>nul

set SOURCES=src\main.c src\log.c src\config.c src\patch.c src\game.c src\runtime.c ^
 src\last_hero.c src\prestige_shop.c src\deaths_door.c src\quest_rules.c src\provision_skip.c src\raid_end.c src\coin_toss.c src\hero_cheer.c src\trinket_return.c ^
 src\town_menu.c
set CFLAGS=/nologo /c /O1 /GS- /W4 /WX /Zl

rc /nologo /fo build\version.res src\version.rc || exit /b 1

rem release DLL
ml64 /nologo /c /Fobuild\stubs.obj src\stubs.asm || exit /b 1
cl %CFLAGS% /Fobuild\ %SOURCES% || exit /b 1
link /nologo /DLL /NODEFAULTLIB /ENTRY:DllMain /OUT:build\winmm.dll build\*.obj build\version.res kernel32.lib || exit /b 1
del build\winmm.exp build\winmm.lib 2>nul

rem test DLL (adds the OvertimeTestInterface export used by selftest.exe)
ml64 /nologo /c /DOVERTIME_SELFTEST /Fobuild\test\dll\stubs.obj src\stubs.asm || exit /b 1
cl %CFLAGS% /DOVERTIME_SELFTEST /Fobuild\test\dll\ %SOURCES% || exit /b 1
link /nologo /DLL /NODEFAULTLIB /ENTRY:DllMain /OUT:build\test\winmm.dll build\test\dll\*.obj build\version.res kernel32.lib || exit /b 1
del build\test\winmm.exp build\test\winmm.lib 2>nul

cl /nologo /W4 /Fobuild\test\selftest.obj tests\selftest.c /Fe:build\selftest.exe || exit /b 1
echo Build OK: build\winmm.dll (test build: build\test\winmm.dll)
