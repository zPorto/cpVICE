@echo off
rem Syntax/compile check of one or more cpVICE source files (no link).
rem usage: scripts\check.cmd src\features\vehicle\vehicle_tools.cpp [more.cpp ...]
setlocal
set ROOT=%~dp0..
call "%~dp0vcvars.cmd" || exit /b 1
if not exist "%ROOT%\build\check" mkdir "%ROOT%\build\check"
cl /nologo /c /std:c++20 /EHsc /O1 /W3 /utf-8 /permissive- /DNOMINMAX /DWIN32_LEAN_AND_MEAN /DUNICODE /D_UNICODE ^
   /I"%ROOT%\src" /I"%ROOT%\third_party\imgui" /I"%ROOT%\third_party\minhook\include" ^
   /Fo"%ROOT%\build\check\\" %*
exit /b %ERRORLEVEL%
