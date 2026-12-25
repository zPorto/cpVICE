@echo off
rem Renders the menu pages for README.md. Run build.cmd first (uses its object files).
rem usage: tools\menu-shots\run.cmd <output folder>
setlocal
set OUT=%~f1
if "%OUT%"=="" (echo usage: run.cmd ^<output folder^> & exit /b 1)
call "%~dp0..\..\scripts\vcvars.cmd" || exit /b 1
cd /d "%~dp0..\.."
if not exist build\shots mkdir build\shots
if not exist "%OUT%" mkdir "%OUT%"
dir /b build\obj\*.obj | findstr /v /i "^menu.obj ^dllmain.obj" > build\shots\names.txt
(for /f %%f in (build\shots\names.txt) do @echo build\obj\%%f) > build\shots\objs.rsp
cl /nologo /std:c++20 /EHa /O2 /MT /W3 /utf-8 /permissive- /DNOMINMAX /DWIN32_LEAN_AND_MEAN /DUNICODE /D_UNICODE /DIMGUI_DISABLE_DEMO_WINDOWS ^
  /Isrc /Ithird_party\imgui /Ithird_party\minhook\include tools\menu-shots\main.cpp @build\shots\objs.rsp /Fobuild\shots\ /Fe:build\shots\menu_shots.exe ^
  /link build\obj\mh\*.obj d3d12.lib dxgi.lib d3dcompiler.lib user32.lib gdi32.lib shell32.lib ole32.lib windowscodecs.lib dwmapi.lib || exit /b 1
set LOCALAPPDATA=%OUT%
build\shots\menu_shots.exe "%OUT%"
