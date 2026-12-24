@echo off
rem Superhuman - make dist\Superhuman-<version>-vodka-darner.zip and -larp.zip. Needs build\ViceHook.dll and
rem build\ViceHook-larp.dll, the same ones release.bat ships with Riptide.
setlocal EnableExtensions
cd /d "%~dp0.."
call superhuman\build.bat || exit /b 1
set "VER="
for /f "tokens=3" %%V in ('findstr /c:"KEROSENE_VERSION_STRING" src\superhuman_version.h') do if not defined VER set "VER=%%~V"
if not defined VER (echo Could not read the version from src\superhuman_version.h & exit /b 1)
for %%D in (vodka-darner larp) do call :pack %%D || exit /b 1
exit /b 0

:pack
set "NAME=Superhuman-%VER%-%1"
set "S=dist\%NAME%"
if exist "%S%" rmdir /s /q "%S%"
if exist "%S%.zip" del /q "%S%.zip"
mkdir "%S%\mods\Superhuman" "%S%\licenses" || exit /b 1
copy /y build\superhuman\Superhuman.asi "%S%\mods\" >nul || exit /b 1
xcopy /e /i /q /y superhuman\data "%S%\mods\Superhuman" >nul || exit /b 1
xcopy /e /i /q /y data\pricedown "%S%\mods\Superhuman\pricedown" >nul || exit /b 1
copy /y data\vehicles.txt "%S%\mods\Superhuman\" >nul || exit /b 1
copy /y LICENSE "%S%\licenses\Kerosene-LICENSE.txt" >nul || exit /b 1
copy /y sdk\vicehook\LICENSE "%S%\licenses\ViceHook-LICENSE.txt" >nul || exit /b 1
copy /y sdk\vicehook\NOTICE.md "%S%\licenses\ViceHook-NOTICE.md" >nul || exit /b 1
copy /y superhuman\release\THIRD-PARTY.txt "%S%\licenses\" >nul || exit /b 1
powershell -NoProfile -Command "(Get-Content -Raw superhuman\release\INSTALL.txt).Replace('{VERSION}','%VER%') | Set-Content -NoNewline '%S%\INSTALL.txt'" || exit /b 1
set "TOP=INSTALL.txt mods licenses"
if "%1"=="larp" (
  mkdir "%S%\bin"
  copy /y build\ViceHook-larp.dll "%S%\bin\ViceHook.dll" >nul || exit /b 1
  set "TOP=INSTALL.txt bin mods licenses"
) else (
  copy /y build\ViceHook.dll "%S%\mods\ViceHook.dll" >nul || exit /b 1
)
tar -a -c -f "%S%.zip" -C "%S%" %TOP% || exit /b 1
powershell -NoProfile -Command "'%NAME%.zip  sha256:' + (Get-FileHash -Algorithm SHA256 '%S%.zip').Hash.ToLower()"
exit /b 0
