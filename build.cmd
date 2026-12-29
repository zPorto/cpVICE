@echo off
rem cpVICE build: produces build\cpVICE.dll and build\cpVICE.exe (MSVC x64).
rem A new feature folder under src\features must be added to the list below.
rem Source file names must stay unique across folders (objects share build\obj).
setlocal
call "%~dp0scripts\vcvars.cmd" || exit /b 1
cd /d "%~dp0"
if not exist build\obj\mh mkdir build\obj\mh
rem Start clean: the DLL links build\obj\*.obj, so an object left from a deleted source file
rem would otherwise still be linked in.
del /q build\obj\*.obj build\obj\mh\*.obj 2>nul
set IM=third_party\imgui
set MH=third_party\minhook
rem /d1trimfile keeps local folder paths out of the DLL.
set FLAGS=/nologo /c /MP "/d1trimfile:%~dp0\" /std:c++20 /EHa /O2 /MT /W3 /utf-8 /permissive- /DNOMINMAX /DWIN32_LEAN_AND_MEAN /DUNICODE /D_UNICODE /DIMGUI_DISABLE_DEMO_WINDOWS /Isrc /I%IM% /I%MH%\include /Fobuild\obj\
cl %FLAGS% src\dllmain.cpp src\core\*.cpp src\game\*.cpp src\render\*.cpp src\ui\*.cpp src\features\*.cpp ^
  src\features\player\*.cpp src\features\teleport\*.cpp src\features\money\*.cpp ^
  src\features\weapons\*.cpp src\features\vehicle\*.cpp src\features\debug\*.cpp ^
  %IM%\imgui.cpp %IM%\imgui_draw.cpp %IM%\imgui_tables.cpp %IM%\imgui_widgets.cpp ^
  %IM%\backends\imgui_impl_dx12.cpp %IM%\backends\imgui_impl_win32.cpp || exit /b 1
cl /nologo /c /O2 /MT /W1 /I%MH%\include /I%MH%\src /Fobuild\obj\mh\ %MH%\src\buffer.c %MH%\src\hook.c %MH%\src\trampoline.c %MH%\src\hde\hde64.c || exit /b 1
rem Menu thumbnails (assets\images) are embedded in the DLL as resources: no images folder is needed.
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\pack_images.ps1 || exit /b 1
rc /nologo /c65001 /fo build\images.res build\images.rc || exit /b 1
rc /nologo /fo build\dllver.res src\cpVICE.rc || exit /b 1
link /nologo /DLL /NOIMPLIB /NOEXP /OUT:build\cpVICE.dll build\obj\*.obj build\obj\mh\*.obj build\images.res build\dllver.res d3d12.lib dxgi.lib d3dcompiler.lib user32.lib gdi32.lib shell32.lib ole32.lib windowscodecs.lib dwmapi.lib || exit /b 1
rc /nologo /fo build\cpVICE.res injector\cpVICE.rc || exit /b 1
cl /nologo /std:c++20 /O2 /MT /W3 /utf-8 /guard:cf /DUNICODE /D_UNICODE injector\main.cpp /Fobuild\injector.obj /Fe:build\cpVICE.exe /link build\cpVICE.res /SUBSYSTEM:WINDOWS /MANIFEST:EMBED /GUARD:CF /CETCOMPAT user32.lib gdi32.lib || exit /b 1
echo.
echo Built build\cpVICE.dll and build\cpVICE.exe
