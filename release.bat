@echo off
rem Riptide - make the ready-to-install release zips, dist\Riptide-<version>-vodka.zip, -vodka-continued.zip,
rem -darner.zip and -larp.zip
rem
rem   Double-click this file.
rem
rem It builds Riptide.asi (build.bat), then makes four zips of the same build, same version:
rem   dist\Riptide-<version>-vodka.zip   VODKA: the same files as darner's, with its own install guide
rem   dist\Riptide-<version>-vodka-continued.zip  Vodka Continued: the same files as VODKA's, with its own install guide
rem   dist\Riptide-<version>-darner.zip  darner: mods\ (ViceHook.dll, Riptide.asi, Riptide\)
rem   dist\Riptide-<version>-larp.zip    LARP (LarpCity): bin\ViceHook.dll and mods\ (Riptide.asi, Riptide\)
rem each with its install guide, the changelog and the licences; their SHA-256 is printed (GitHub also lists it
rem beside each release file). ViceHook is not built here: put the ViceHook.dll to ship (the official 0.28.1
rem build, MIT) at build\ViceHook.dll, or set VICEHOOK_DLL to its path.
setlocal EnableExtensions
cd /d "%~dp0"
echo %CMDCMDLINE% | findstr /I /C:"/c " >nul && set "PAUSE_AT_END=1"

rem ---- Version, from src\version.h -------------------------------------------------------------
set "VER="
for /f "tokens=3" %%V in ('findstr /c:"KEROSENE_VERSION_STRING" src\version.h') do set "VER=%%~V"
if not defined VER (echo Could not read the version from src\version.h & goto fail)
echo Riptide %VER%

rem ---- 1. Build ---------------------------------------------------------------------------------
call "%~dp0build.bat" < nul
if errorlevel 1 goto fail
if not exist build\Riptide.asi (echo build\Riptide.asi is missing & goto fail)

rem ---- 1b. No developer lab in a release (from Kerosene 0.12.0) -----------------------------------
rem build.bat above builds without src\lab.cpp's lab (only "build.bat lab" builds it in). Its screen capture and key
rem presses are what antivirus engines flag a DLL for, so a Riptide.asi that still has it is never zipped (SendInput alone is
rem not checked: the Spotify page presses the media keys with it).
for %%F in (PrintWindow StretchBlt) do (
  findstr /m /c:"%%F" build\Riptide.asi >nul && (echo build\Riptide.asi imports %%F: it has the developer lab in it. Nothing was zipped. & goto fail)
)
echo No developer lab in build\Riptide.asi.

rem ---- 2. ViceHook.dll --------------------------------------------------------------------------
if "%VICEHOOK_DLL%"=="" set "VICEHOOK_DLL=%~dp0build\ViceHook.dll"
if not exist "%VICEHOOK_DLL%" (
  echo ViceHook.dll not found at %VICEHOOK_DLL%
  echo Put the ViceHook.dll to ship at build\ViceHook.dll, or set VICEHOOK_DLL.
  goto fail
)

rem ---- 3. Lay out the packages ------------------------------------------------------------------
set "NAME=Riptide-%VER%-darner"
set "VNAME=Riptide-%VER%-vodka"
set "LNAME=Riptide-%VER%-larp"
set "CNAME=Riptide-%VER%-vodka-continued"
set "STAGE=%~dp0dist\%NAME%"
set "VSTAGE=%~dp0dist\%VNAME%"
set "LSTAGE=%~dp0dist\%LNAME%"
set "CSTAGE=%~dp0dist\%CNAME%"
for %%D in ("%STAGE%" "%VSTAGE%" "%CSTAGE%" "%LSTAGE%") do if exist "%%~D" rmdir /s /q "%%~D"
for %%Z in ("dist\%NAME%.zip" "dist\%VNAME%.zip" "dist\%CNAME%.zip" "dist\%LNAME%.zip") do if exist "%%~Z" del /q "%%~Z"
for %%D in ("%STAGE%" "%VSTAGE%" "%CSTAGE%" "%LSTAGE%") do (
  mkdir "%%~D\mods\Riptide" "%%~D\licenses" || goto fail
  copy /y build\Riptide.asi "%%~D\mods\" >nul || goto fail
  xcopy /e /i /q /y data "%%~D\mods\Riptide" >nul || goto fail
  copy /y CHANGELOG.md "%%~D\CHANGELOG.md" >nul || goto fail
  copy /y LICENSE "%%~D\licenses\Riptide-LICENSE.txt" >nul || goto fail
  copy /y sdk\vicehook\LICENSE "%%~D\licenses\ViceHook-LICENSE.txt" >nul || goto fail
  copy /y sdk\vicehook\NOTICE.md "%%~D\licenses\ViceHook-NOTICE.md" >nul || goto fail
  copy /y release\THIRD-PARTY.txt "%%~D\licenses\THIRD-PARTY.txt" >nul || goto fail
  copy /y release\IMZ-LICENSE.txt "%%~D\licenses\IMZ-LICENSE.txt" >nul || goto fail
)
copy /y "%VICEHOOK_DLL%" "%STAGE%\mods\ViceHook.dll" >nul || goto fail
copy /y "%VICEHOOK_DLL%" "%VSTAGE%\mods\ViceHook.dll" >nul || goto fail
copy /y "%VICEHOOK_DLL%" "%CSTAGE%\mods\ViceHook.dll" >nul || goto fail
mkdir "%LSTAGE%\bin" || goto fail
rem LARP keeps its proven 0.3.2 larp-support build: 0.28.1 needs another layout there (bin\xinput1_4.dll).
copy /y build\ViceHook-larp.dll "%LSTAGE%\bin\ViceHook.dll" >nul || goto fail
copy /y release\INSTALL.txt "%STAGE%\INSTALL.txt" >nul || goto fail
copy /y release\INSTALL-vodka.txt "%VSTAGE%\INSTALL.txt" >nul || goto fail
copy /y release\INSTALL-vodka-continued.txt "%CSTAGE%\INSTALL.txt" >nul || goto fail
copy /y release\INSTALL-larp.txt "%LSTAGE%\INSTALL.txt" >nul || goto fail
rem The version goes into the install guides' first line.
for %%P in ("%STAGE%\INSTALL.txt" "%VSTAGE%\INSTALL.txt" "%CSTAGE%\INSTALL.txt" "%LSTAGE%\INSTALL.txt") do (
  powershell -NoProfile -Command "$p='%%~P'; (Get-Content -Raw $p).Replace('{VERSION}','%VER%') | Set-Content -NoNewline $p" || goto fail
)

rem ---- 4. Zip -----------------------------------------------------------------------------------
rem Windows 10 and 11 ship tar.exe, which writes a standard zip.
tar -a -c -f "%~dp0dist\%NAME%.zip" -C "%STAGE%" INSTALL.txt CHANGELOG.md mods licenses || goto fail
tar -a -c -f "%~dp0dist\%VNAME%.zip" -C "%VSTAGE%" INSTALL.txt CHANGELOG.md mods licenses || goto fail
tar -a -c -f "%~dp0dist\%CNAME%.zip" -C "%CSTAGE%" INSTALL.txt CHANGELOG.md mods licenses || goto fail
tar -a -c -f "%~dp0dist\%LNAME%.zip" -C "%LSTAGE%" INSTALL.txt CHANGELOG.md bin mods licenses || goto fail
for %%N in ("%VNAME%" "%CNAME%" "%NAME%" "%LNAME%") do (
  powershell -NoProfile -Command "'%%~N.zip  sha256:' + (Get-FileHash -Algorithm SHA256 '%~dp0dist\%%~N.zip').Hash.ToLower()" || goto fail
)

echo.
echo Made dist\%VNAME%.zip, dist\%CNAME%.zip, dist\%NAME%.zip and dist\%LNAME%.zip
goto done

:fail
echo.
echo Release stopped.
set "FAILED=1"

:done
if defined PAUSE_AT_END (
  echo.
  pause
)
if defined FAILED exit /b 1
exit /b 0
