@echo off
rem Builds padcheck.exe (see padcheck.cpp) with the Visual Studio 2022 x64 compiler (the Build Tools on this PC).
setlocal
cd /d "%~dp0"
where cl >nul 2>&1
if errorlevel 1 call "%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
cl /nologo /Fo:"%TEMP%\padcheck.obj" /EHsc /O2 /W4 /std:c++17 padcheck.cpp /Fe:padcheck.exe /link /SUBSYSTEM:WINDOWS
exit /b %errorlevel%
