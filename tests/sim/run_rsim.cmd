@echo off
rem Riptide simulator: builds the real plugin source with a fake game (rsim.cpp) and runs the checks.
rem Needs native_db.inc (gen_native_db.py from ViceHook's natives-1794606036.json) next to this file.
setlocal
cd /d "%~dp0"
where cl >nul 2>&1 || call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
rem Keep the older ignored run\ output and use a fresh directory for this run.
set "RUN=run-codex-%RANDOM%-%RANDOM%"
mkdir "%RUN%\mods\Riptide" "%RUN%\obj"
xcopy /e /i /q /y ..\..\data "%RUN%\mods\Riptide" >nul
rem Optional: settings carried over from older menus (set OLD to that folder; read only).
if not defined OLD set "OLD=%~dp0old-settings"
python --version >nul 2>&1
if not errorlevel 1 python ..\..\tools\migrate.py "%RUN%\mods\Riptide" --kerosene "%OLD%\darner-mods\Kerosene" --modsdk "%OLD%\darner-mods\modsdk" --menyoo-outfits "%OLD%\game-folder\menyooStuff\Outfits" --vicex "%OLD%\darner-mods\vicex"
cl /nologo /std:c++17 /O1 /EHsc /MT /utf-8 /W1 /wd4005 /DVICEHOOK_BUILDING /D_CRT_SECURE_NO_WARNINGS /FIsimtime.h /I. /I..\..\sdk\vicehook\inc /I..\..\src rsim.cpp tree.cpp ..\..\src\*.cpp ..\..\src\drivetrain\vehicle_audio_off.cpp /Fo%RUN%\obj\ /Fe%RUN%\mods\darner-sim.exe /link user32.lib gdi32.lib >"%RUN%\build.log" || (type "%RUN%\build.log" | findstr /i "error" & exit /b 1)
set "RIPTIDE_SIM_ROOT=%RUN%/"
"%RUN%\mods\darner-sim.exe"
