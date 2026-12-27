@echo off
rem Builds and runs the Install Update test. Usage: run.cmd <empty test folder\> <expected Riptide.asi> <latest version> [zip, e.g. vodka-continued]
setlocal
for %%E in (Community Professional Enterprise BuildTools) do if exist "%ProgramFiles%\Microsoft Visual Studio\2022\%%E\VC\Auxiliary\Build\vcvars64.bat" set "VCVARS=%ProgramFiles%\Microsoft Visual Studio\2022\%%E\VC\Auxiliary\Build\vcvars64.bat"
for %%E in (Community Professional Enterprise BuildTools) do if exist "%ProgramFiles(x86)%\Microsoft Visual Studio\2022\%%E\VC\Auxiliary\Build\vcvars64.bat" set "VCVARS=%ProgramFiles(x86)%\Microsoft Visual Studio\2022\%%E\VC\Auxiliary\Build\vcvars64.bat"
call "%VCVARS%" >nul
cd /d "%~dp0"
if not exist out mkdir out
cl /nologo /std:c++17 /EHsc /W3 /utf-8 /D_CRT_SECURE_NO_WARNINGS /Foout\ test.cpp ..\..\src\selfupdate.cpp /Fe:out\selfupdate_test.exe /link advapi32.lib > out\cl.log 2>&1 || (type out\cl.log & exit /b 1)
out\selfupdate_test.exe %*
