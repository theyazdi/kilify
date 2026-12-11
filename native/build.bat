@echo off
setlocal EnableExtensions
cd /d "%~dp0"

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" set "VSWHERE=%ProgramFiles%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto :mingw

set "VSFILE=%TEMP%\killswitch-vs.txt"
"%VSWHERE%" -latest -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath > "%VSFILE%"
set /p VS=<"%VSFILE%"
if not defined VS goto :mingw
if not exist "%VS%\VC\Auxiliary\Build\vcvars64.bat" goto :mingw

call "%VS%\VC\Auxiliary\Build\vcvars64.bat"
if errorlevel 1 goto :mingw

if not exist build mkdir build
cl /nologo /std:c++17 /EHsc /O2 /W3 /utf-8 /DUNICODE /D_UNICODE /Isrc ^
  src\main.cpp src\util.cpp src\strings.cpp src\config.cpp src\plan.cpp src\adapters.cpp src\domain.cpp src\firewall.cpp src\task.cpp src\apps.cpp src\ui.cpp ^
  /Febuild\KillSwitch.exe /Fobuild\ ^
  /link /SUBSYSTEM:WINDOWS /MANIFEST:EMBED /MANIFESTINPUT:app.manifest ^
  user32.lib gdi32.lib comctl32.lib shell32.lib ole32.lib oleaut32.lib uuid.lib advapi32.lib iphlpapi.lib ws2_32.lib gdiplus.lib comdlg32.lib version.lib taskschd.lib secur32.lib uxtheme.lib
if errorlevel 1 exit /b 1
goto :done

:mingw
set "PATH=C:\msys64\ucrt64\bin;%PATH%"
where g++ >nul 2>&1
if errorlevel 1 (
  echo No C++ compiler found. Install Visual Studio Build Tools or MSYS2 mingw-w64-ucrt-x86_64-gcc.
  exit /b 1
)
if not exist build mkdir build
windres -O coff -o build\app.o app.rc
if errorlevel 1 exit /b 1
g++ -std=c++17 -O2 -municode -mwindows -DUNICODE -D_UNICODE -finput-charset=UTF-8 -Isrc ^
  src\main.cpp src\util.cpp src\strings.cpp src\config.cpp src\plan.cpp src\adapters.cpp src\domain.cpp src\firewall.cpp src\task.cpp src\apps.cpp src\ui.cpp build\app.o ^
  -o build\KillSwitch.exe -static -static-libgcc -static-libstdc++ ^
  -luser32 -lgdi32 -lcomctl32 -lshell32 -lole32 -loleaut32 -luuid -ladvapi32 -liphlpapi -lws2_32 -lgdiplus -lcomdlg32 -lversion -ltaskschd -lsecur32 -luxtheme
if errorlevel 1 exit /b 1

:done
copy /y build\KillSwitch.exe ..\KillSwitch.exe >nul
echo BUILD_OK
exit /b 0
