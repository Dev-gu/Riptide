@echo off
rem Riptide simulator: builds the real plugin source with a fake game (rsim.cpp) and runs the checks.
rem Needs native_db.inc (gen_native_db.py from ViceHook's natives-1794606036.json) next to this file.
setlocal
cd /d "%~dp0"
where cl >nul 2>&1 || call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
if exist run rmdir /s /q run
mkdir run\mods\Riptide run\obj
xcopy /e /i /q /y ..\..\data run\mods\Riptide >nul
rem Optional: settings carried over from older menus (set OLD to that folder; read only).
if not defined OLD set "OLD=%~dp0old-settings"
python ..\..\tools\migrate.py run\mods\Riptide --kerosene "%OLD%\darner-mods\Kerosene" --modsdk "%OLD%\darner-mods\modsdk" --menyoo-outfits "%OLD%\game-folder\menyooStuff\Outfits" --vicex "%OLD%\darner-mods\vicex" || exit /b 1
cl /nologo /std:c++17 /O1 /EHsc /MT /utf-8 /W1 /wd4005 /DVICEHOOK_BUILDING /D_CRT_SECURE_NO_WARNINGS /FIsimtime.h /I. /I..\..\sdk\vicehook\inc /I..\..\src rsim.cpp ..\..\src\*.cpp /Forun\obj\ /Ferun\mods\darner-sim.exe /link user32.lib gdi32.lib >run\build.log || (type run\build.log | findstr /i "error" & exit /b 1)
run\mods\darner-sim.exe
