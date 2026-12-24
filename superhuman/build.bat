@echo off
rem Superhuman - build build\superhuman\Superhuman.asi with MSVC. Double-click it, or run it from a build script.
rem
rem It is Riptide's own source (..\src) built with SUPERHUMAN_MOD, plus main.cpp and standins.cpp here. The same tools as
rem Riptide's build.bat: Visual Studio 2022 or the Build Tools with "Desktop development with C++".
setlocal EnableExtensions
cd /d "%~dp0.."
where cl >nul 2>&1
if not errorlevel 1 goto have_cl
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VCVARS="
setlocal EnableDelayedExpansion
for /f "usebackq delims=" %%I in (`""!VSWHERE!" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath"`) do if exist "%%I\VC\Auxiliary\Build\vcvars64.bat" set "VCVARS=%%I\VC\Auxiliary\Build\vcvars64.bat"
endlocal & set "VCVARS=%VCVARS%"
if not defined VCVARS (echo Visual Studio's C++ compiler was not found. & exit /b 1)
call "%VCVARS%" >nul
:have_cl
if not exist build\superhuman mkdir build\superhuman
lib /nologo /machine:x64 /def:sdk\vicehook\ViceHook.def /out:build\superhuman\ViceHook.lib >nul || exit /b 1
rc /nologo /dSUPERHUMAN_MOD /Isrc /fo build\superhuman\Superhuman.res src\Riptide.rc || exit /b 1
set "SRC=superhuman\main.cpp superhuman\standins.cpp"
for %%F in (superhuman grab sh_powers shkeys keytext strike hero leftovers rfly flightpose victimpose flightfx flightsound laser planeride pfx persist ui util game engine_vicehook i18n instance jobs pads paddles hitbox bodyshape metaped pixtex json models spawn wine settings) do call set "SRC=%%SRC%% src\%%F.cpp"
cl /nologo /std:c++17 /O2 /EHsc /MT /LD /MP /utf-8 /W3 /Brepro /D_CRT_SECURE_NO_WARNINGS /DSUPERHUMAN_MOD /Isdk\vicehook\inc /Isrc /Fobuild\superhuman\ %SRC% build\superhuman\Superhuman.res /link /OPT:REF /Brepro /LIBPATH:build\superhuman ViceHook.lib user32.lib gdi32.lib ole32.lib /OUT:build\superhuman\Superhuman.asi > build\superhuman\cl.log 2>&1
if errorlevel 1 (type build\superhuman\cl.log & echo Build stopped. & exit /b 1)
echo Built build\superhuman\Superhuman.asi
