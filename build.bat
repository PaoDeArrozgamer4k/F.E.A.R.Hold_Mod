@echo off
setlocal

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" (
    echo vswhere.exe not found. Install Visual Studio or Build Tools with the C++ workload.
    pause & exit /b 1
)

for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSPATH=%%i"
if not defined VSPATH (
    echo Visual Studio with the C++ x86 tools was not found.
    pause & exit /b 1
)

call "%VSPATH%\VC\Auxiliary\Build\vcvars32.bat" || (pause & exit /b 1)
cd /d "%~dp0"
cl /nologo /LD /O2 /EHsc /MT FearHold.cpp /Fe:dinput8_hook.dll user32.lib
pause