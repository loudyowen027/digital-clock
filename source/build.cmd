@echo off
rem Builds "Portable Desktop.exe" into the parent folder.
rem Uses MinGW-w64 when g++ and windres are in PATH, otherwise Visual Studio (Build Tools) with the C++ workload.
setlocal
cd /d "%~dp0"
where g++ >nul 2>nul && where windres >nul 2>nul && goto mingw

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto nocompiler
set "VS="
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS=%%i"
if not defined VS goto nocompiler
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul 2>nul
rc /nologo /fo app.res app.rc || goto failed
cl /nologo /O2 /Gy /Gw /GR- /EHsc /std:c++17 /utf-8 /MT /MP main.cpp draw.cpp notify.cpp media.cpp audio.cpp tools.cpp app.res "/Fe:..\Portable Desktop.exe" /link /SUBSYSTEM:WINDOWS /MANIFEST:NO /OPT:REF /OPT:ICF user32.lib gdi32.lib uuid.lib windowscodecs.lib || goto failed
del app.res *.obj
goto ok

:mingw
windres app.rc -O coff -o app.res || goto failed
g++ -O2 -std=c++17 -fno-strict-aliasing -fno-exceptions -fno-rtti -ffunction-sections -fdata-sections -s -static -municode -mwindows -Wl,--gc-sections,--dynamicbase,--nxcompat,--high-entropy-va main.cpp draw.cpp notify.cpp media.cpp audio.cpp tools.cpp app.res -o "..\Portable Desktop.exe" -lgdi32 -luuid || goto failed
del app.res

:ok
echo OK
exit /b 0
:nocompiler
echo No compiler found. Install MinGW-w64 or the Visual Studio Build Tools (C++ workload).
exit /b 1
:failed
echo BUILD FAILED - close Portable Desktop first if it is running.
exit /b 1
