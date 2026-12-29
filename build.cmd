@echo off
setlocal
set "ROOT=%~dp0"
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto :missing
for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS=%%i"
if not defined VS goto :missing
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 exit /b 1
if not exist "%ROOT%build" mkdir "%ROOT%build"
pushd "%ROOT%build"
cl /nologo /std:c++20 /O2 /GL /MT /EHsc /utf-8 /W4 "%ROOT%src\captura.cpp" /Fe:captura.exe /link /SUBSYSTEM:WINDOWS /LTCG /MANIFEST:EMBED /MANIFESTINPUT:"%ROOT%app.manifest"
set "RESULT=%ERRORLEVEL%"
popd
exit /b %RESULT%
:missing
echo Install Visual Studio Build Tools with Desktop development with C++ and a Windows SDK.
exit /b 1
