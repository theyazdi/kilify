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
if not exist build\x64 mkdir build\x64
if not exist build\x86 mkdir build\x86
set "MH=third_party\minhook"
set "MH_C=%MH%\src\buffer.c %MH%\src\hook.c %MH%\src\trampoline.c %MH%\src\hde\hde32.c %MH%\src\hde\hde64.c"

cl /nologo /std:c++17 /EHsc /O2 /W3 /utf-8 /DUNICODE /D_UNICODE /Isrc ^
  src\main.cpp src\util.cpp src\strings.cpp src\config.cpp src\plan.cpp src\adapters.cpp src\domain.cpp src\firewall.cpp src\task.cpp src\apps.cpp src\ui.cpp src\clock.cpp src\inject.cpp ^
  /Febuild\KillSwitch.exe /Fobuild\ ^
  /link /SUBSYSTEM:WINDOWS /MANIFEST:EMBED /MANIFESTINPUT:app.manifest ^
  user32.lib gdi32.lib comctl32.lib shell32.lib ole32.lib oleaut32.lib uuid.lib advapi32.lib iphlpapi.lib ws2_32.lib gdiplus.lib comdlg32.lib version.lib taskschd.lib secur32.lib uxtheme.lib shlwapi.lib
if errorlevel 1 exit /b 1

cl /nologo /c /O2 /W3 /std:c11 /I"%MH%\include" /Fobuild\x64\ %MH_C%
if errorlevel 1 exit /b 1
cl /nologo /LD /std:c++17 /EHsc /O2 /W3 /utf-8 /DUNICODE /D_UNICODE /Isrc /I"%MH%\include" ^
  src\clockhook.cpp src\inject.cpp /Febuild\ksclock64.dll /Fobuild\x64\ ^
  build\x64\buffer.obj build\x64\hook.obj build\x64\trampoline.obj build\x64\hde32.obj build\x64\hde64.obj ^
  /link /DEF:src\clockhook.def kernel32.lib user32.lib advapi32.lib
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /EHsc /O2 /W3 /utf-8 /DUNICODE /D_UNICODE /Isrc ^
  src\clockinject.cpp src\inject.cpp /Febuild\ksclock64.exe /Fobuild\x64\ ^
  /link /SUBSYSTEM:WINDOWS kernel32.lib user32.lib advapi32.lib shell32.lib
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /EHsc /O2 /W3 /utf-8 /DUNICODE /D_UNICODE ^
  src\clockprobe.cpp /Febuild\clockprobe.exe /Fobuild\x64\ ^
  /link /SUBSYSTEM:CONSOLE kernel32.lib
if errorlevel 1 exit /b 1

if exist "%VS%\VC\Auxiliary\Build\vcvars32.bat" (
  set "B32=%TEMP%\ks-build32.bat"
  > "%TEMP%\ks-build32.bat" echo @echo off
  >> "%TEMP%\ks-build32.bat" echo call "%VS%\VC\Auxiliary\Build\vcvars32.bat"
  >> "%TEMP%\ks-build32.bat" echo if errorlevel 1 exit /b 1
  >> "%TEMP%\ks-build32.bat" echo cd /d "%CD%"
  >> "%TEMP%\ks-build32.bat" echo cl /nologo /c /O2 /W3 /std:c11 /I"%MH%\include" /Fobuild\x86\ %MH_C%
  >> "%TEMP%\ks-build32.bat" echo if errorlevel 1 exit /b 1
  >> "%TEMP%\ks-build32.bat" echo cl /nologo /LD /std:c++17 /EHsc /O2 /W3 /utf-8 /DUNICODE /D_UNICODE /Isrc /I"%MH%\include" src\clockhook.cpp src\inject.cpp /Febuild\ksclock32.dll /Fobuild\x86\ build\x86\buffer.obj build\x86\hook.obj build\x86\trampoline.obj build\x86\hde32.obj build\x86\hde64.obj /link /DEF:src\clockhook.def kernel32.lib user32.lib advapi32.lib
  >> "%TEMP%\ks-build32.bat" echo if errorlevel 1 exit /b 1
  >> "%TEMP%\ks-build32.bat" echo cl /nologo /std:c++17 /EHsc /O2 /W3 /utf-8 /DUNICODE /D_UNICODE /Isrc src\clockinject.cpp src\inject.cpp /Febuild\ksclock32.exe /Fobuild\x86\ /link /SUBSYSTEM:WINDOWS kernel32.lib user32.lib advapi32.lib shell32.lib
  >> "%TEMP%\ks-build32.bat" echo if errorlevel 1 exit /b 1
  >> "%TEMP%\ks-build32.bat" echo cl /nologo /std:c++17 /EHsc /O2 /W3 /utf-8 /DUNICODE /D_UNICODE src\clockprobe.cpp /Febuild\clockprobe32.exe /Fobuild\x86\ /link /SUBSYSTEM:CONSOLE kernel32.lib
  >> "%TEMP%\ks-build32.bat" echo if errorlevel 1 exit /b 1
  cmd /c "%TEMP%\ks-build32.bat"
  if errorlevel 1 exit /b 1
) else (
  echo 32-bit compiler not found. 32-bit programs cannot use a custom clock.
)

build\KillSwitch.exe --clock-self-test
if errorlevel 1 (
  echo CLOCK_SELF_TEST_FAILED
  if exist build\clock-self-test.txt type build\clock-self-test.txt
  exit /b 1
)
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
  src\main.cpp src\util.cpp src\strings.cpp src\config.cpp src\plan.cpp src\adapters.cpp src\domain.cpp src\firewall.cpp src\task.cpp src\apps.cpp src\ui.cpp src\clock.cpp src\inject.cpp build\app.o ^
  -o build\KillSwitch.exe -static -static-libgcc -static-libstdc++ ^
  -luser32 -lgdi32 -lcomctl32 -lshell32 -lole32 -loleaut32 -luuid -ladvapi32 -liphlpapi -lws2_32 -lgdiplus -lcomdlg32 -lversion -ltaskschd -lsecur32 -luxtheme -lshlwapi
if errorlevel 1 exit /b 1
g++ -shared -std=c++17 -O2 -DUNICODE -D_UNICODE -finput-charset=UTF-8 -Isrc -Ithird_party\minhook\include ^
  src\clockhook.cpp src\inject.cpp third_party\minhook\src\buffer.c third_party\minhook\src\hook.c third_party\minhook\src\trampoline.c third_party\minhook\src\hde\hde32.c third_party\minhook\src\hde\hde64.c ^
  -o build\ksclock64.dll -static -static-libgcc -static-libstdc++ -lkernel32 -luser32 -ladvapi32
if errorlevel 1 exit /b 1
g++ -std=c++17 -O2 -municode -mwindows -DUNICODE -D_UNICODE -finput-charset=UTF-8 -Isrc src\clockinject.cpp src\inject.cpp ^
  -o build\ksclock64.exe -static -static-libgcc -static-libstdc++ -lkernel32 -luser32 -ladvapi32 -lshell32
if errorlevel 1 exit /b 1
g++ -std=c++17 -O2 -municode -DUNICODE -D_UNICODE -finput-charset=UTF-8 src\clockprobe.cpp -o build\clockprobe.exe -static -static-libgcc -static-libstdc++ -lkernel32
if errorlevel 1 exit /b 1
build\KillSwitch.exe --clock-self-test
if errorlevel 1 exit /b 1

:done
copy /y build\KillSwitch.exe ..\KillSwitch.exe >nul
for %%F in (ksclock64.dll ksclock32.dll ksclock64.exe ksclock32.exe) do (
  if exist build\%%F copy /y build\%%F ..\%%F >nul
)
echo BUILD_OK
exit /b 0
