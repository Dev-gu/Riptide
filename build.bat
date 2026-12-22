@echo off
rem Riptide - build Riptide.asi with MSVC.
rem
rem   Double-click this file. That's it.
rem
rem You need Visual Studio 2022 or newer (Community is free) or the Build Tools, with the
rem "Desktop development with C++" workload. The ViceHook SDK ships in sdk\vicehook, so nothing
rem else has to be downloaded. To build against a different ViceHook SDK, set VICEHOOK_SDK to the
rem folder that contains inc\natives.h (and optionally ViceHook.lib).
rem
rem   build.bat lab   a developer build with the lab in it (src\lab.cpp: lab.run commands, screenshots, key presses).
rem                   Never ship it: release.bat always builds without the lab and refuses a Riptide.asi that has it.
rem                   build_lab.cmd does the same with a double-click. Only this argument turns it on, never a variable.
setlocal EnableExtensions
cd /d "%~dp0"

set "LAB_FLAG="
if /i "%~1"=="lab" set "LAB_FLAG=/DKEROSENE_LAB"

rem A double-clicked .bat is launched with cmd /c, which closes the window the moment we exit.
echo %CMDCMDLINE% | findstr /I /C:"/c " >nul && set "PAUSE_AT_END=1"

if "%VICEHOOK_SDK%"=="" set "VICEHOOK_SDK=%~dp0sdk\vicehook"

rem ---- 1. The compiler -------------------------------------------------------------------------
where cl >nul 2>&1
if not errorlevel 1 goto have_cl
set "VCVARS="
rem vswhere finds any Visual Studio 2017 or newer, including the Build Tools. Delayed expansion
rem (!VSWHERE!) keeps the "Program Files (x86)" path from breaking the command line.
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto no_vswhere
setlocal EnableDelayedExpansion
for /f "usebackq delims=" %%I in (`""!VSWHERE!" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath"`) do if exist "%%I\VC\Auxiliary\Build\vcvars64.bat" set "VCVARS=%%I\VC\Auxiliary\Build\vcvars64.bat"
endlocal & set "VCVARS=%VCVARS%"
:no_vswhere
if not defined VCVARS for %%E in (Community Professional Enterprise BuildTools) do (
  if exist "%ProgramFiles%\Microsoft Visual Studio\2022\%%E\VC\Auxiliary\Build\vcvars64.bat" set "VCVARS=%ProgramFiles%\Microsoft Visual Studio\2022\%%E\VC\Auxiliary\Build\vcvars64.bat"
)
if not defined VCVARS (
  echo Visual Studio's C++ compiler was not found.
  echo.
  echo Install Visual Studio Community ^(free^) from https://visualstudio.microsoft.com
  echo and tick "Desktop development with C++", then run this again.
  goto fail
)
echo Loading the Visual Studio x64 compiler...
call "%VCVARS%" >nul
where cl >nul 2>&1
if errorlevel 1 (
  echo The Visual Studio tools loaded, but cl.exe is still not available.
  goto fail
)
:have_cl

rem ---- 2. The ViceHook SDK ---------------------------------------------------------------------
if not exist "%VICEHOOK_SDK%\inc\natives.h" (
  echo Can't find the ViceHook SDK.
  echo.
  echo Looked for:
  echo   %VICEHOOK_SDK%\inc\natives.h
  echo.
  echo The SDK ships with Riptide in sdk\vicehook. If you set VICEHOOK_SDK yourself, point it at
  echo the folder that contains inc\natives.h, then run this again.
  goto fail
)
if not exist build mkdir build

rem ViceHook.lib: use the SDK's own if it has one, otherwise make it from the export list.
set "VHLIBDIR="
if exist "%VICEHOOK_SDK%\ViceHook.lib" set "VHLIBDIR=%VICEHOOK_SDK%"
if exist "%VICEHOOK_SDK%\lib\ViceHook.lib" set "VHLIBDIR=%VICEHOOK_SDK%\lib"
if defined VHLIBDIR goto have_lib
if not exist "%VICEHOOK_SDK%\ViceHook.def" (
  echo The ViceHook SDK has neither ViceHook.lib nor ViceHook.def.
  goto fail
)
lib /nologo /machine:x64 /def:"%VICEHOOK_SDK%\ViceHook.def" /out:build\ViceHook.lib >nul
if errorlevel 1 (
  echo Could not make ViceHook.lib from %VICEHOOK_SDK%\ViceHook.def.
  goto fail
)
set "VHLIBDIR=%~dp0build"
:have_lib

rem ---- 3. Riptide.asi -------------------------------------------------------------------------
rem The version info Windows shows for Riptide.asi (src\Riptide.rc, from src\version.h; 0.12.0). rc.exe comes with the
rem Windows SDK that the C++ workload installs. Without it the build goes on with a warning, and release.bat refuses
rem the result, so no release ships without its version info.
set "RES="
if not exist build mkdir build
where rc >nul 2>&1
if errorlevel 1 (
  echo Warning: rc.exe ^(Windows SDK^) not found: Riptide.asi is built without its version info.
) else (
  rc /nologo /Isrc /fo build\Riptide.res src\Riptide.rc
  if errorlevel 1 goto fail
  set "RES=build\Riptide.res"
)
if defined LAB_FLAG (echo Building Riptide.asi WITH THE DEVELOPER LAB ^(not for release^)...) else echo Building Riptide.asi...
rem /Brepro: the same source always builds the same Riptide.asi, byte for byte (no time stamps), so a build checked
rem (or sent to an antivirus vendor) before a release is the very file the release ships.
rem Drivetrain & Sound (Kerosene 0.14.0, #211): its in-car audio (src\drivetrain\vehicle_audio.cpp) needs SafetyHook 0.7.0
rem (C++23). Riptide never downloads it by itself: with build\safetyhook-0.7.0 here (tools\get_safetyhook.cmd puts it
rem there, hash-checked) the real audio is built; without it, vehicle_audio_off.cpp, and the rest of Drivetrain works.
set "SH=build\safetyhook-0.7.0"
set "AUDIO=build\vehicle_audio_off.obj"
if exist "%SH%\safetyhook.cpp" (
  if not exist "%SH%\Zydis.obj" cl /nologo /TC /O2 /MT /Brepro /w /c /I"%SH%" /Fo"%SH%\Zydis.obj" "%SH%\Zydis.c"
  if not exist "%SH%\safetyhook.obj" cl /nologo /std:c++latest /O2 /EHsc /MT /Brepro /utf-8 /c /D_CRT_SECURE_NO_WARNINGS /I"%SH%" /Fo"%SH%\safetyhook.obj" "%SH%\safetyhook.cpp"
  cl /nologo /std:c++latest /O2 /EHsc /MT /Brepro /utf-8 /c /D_CRT_SECURE_NO_WARNINGS /I"%SH%" /I"%VICEHOOK_SDK%\inc" /Isrc /Fobuild\vehicle_audio.obj src\drivetrain\vehicle_audio.cpp
  if errorlevel 1 goto fail
  set "AUDIO=build\vehicle_audio.obj %SH%\safetyhook.obj %SH%\Zydis.obj"
) else (
  echo SafetyHook isn't here: Drivetrain's extra engine sound is left out ^(tools\get_safetyhook.cmd adds it^).
  cl /nologo /std:c++17 /O2 /EHsc /MT /Brepro /utf-8 /c /D_CRT_SECURE_NO_WARNINGS /I"%VICEHOOK_SDK%\inc" /Isrc /Fobuild\vehicle_audio_off.obj src\drivetrain\vehicle_audio_off.cpp
  if errorlevel 1 goto fail
)
cl /nologo /std:c++17 /O2 /EHsc /MT /LD /utf-8 /W3 /Brepro /D_CRT_SECURE_NO_WARNINGS %LAB_FLAG% /I"%VICEHOOK_SDK%\inc" /Isrc /Fobuild\ src\*.cpp %AUDIO% %RES% /link /Brepro /LIBPATH:"%VHLIBDIR%" ViceHook.lib user32.lib gdi32.lib /OUT:build\Riptide.asi > build\cl.log 2>&1
set "CL_ERR=%errorlevel%"
rem The compiler's output is kept in build\cl.log (what failed, for a report), and shown here as before.
type build\cl.log
if not "%CL_ERR%"=="0" goto fail

echo.
if defined LAB_FLAG (
  echo Built build\Riptide.asi with the developer lab ^(mods\Riptide\lab.run^). Don't share this build:
  echo release.bat builds the release without it.
) else (
  echo Built build\Riptide.asi
)
echo.
echo To play it: copy build\Riptide.asi, and the contents of data\ as a folder named Riptide,
echo into your mods folder next to ViceHook.dll. release.bat makes the ready-to-install zip.
goto done

:fail
echo.
echo Build stopped.
set "BUILD_FAILED=1"

:done
if defined PAUSE_AT_END (
  echo.
  pause
)
if defined BUILD_FAILED exit /b 1
exit /b 0
