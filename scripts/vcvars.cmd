@echo off
rem Puts the MSVC x64 tools on PATH (any Visual Studio 2022+ edition, including Build Tools).
if defined VCToolsInstallDir exit /b 0
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto :nofound
set "VSDIR="
for /f "usebackq delims=" %%I in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%I"
if not defined VSDIR goto :nofound
set "PATH=%PATH%;%ProgramFiles(x86)%\Microsoft Visual Studio\Installer"
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul
exit /b 0
:nofound
echo Visual Studio x64 tools not found (install "Desktop development with C++" or the C++ Build Tools)
exit /b 1
