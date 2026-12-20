@echo off
setlocal
where cl >nul 2>nul
if errorlevel 1 (
 for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do call "%%i\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64
)
pushd "%~dp0../.."
if not exist Cache\VoidScript\Diagnostics mkdir Cache\VoidScript\Diagnostics
cl Tools\Diagnostics\InspectDump.cpp /nologo /std:c++14 /EHsc /W4 /Fe:Cache\VoidScript\Diagnostics\InspectDump.exe /Fo:Cache\VoidScript\Diagnostics\InspectDump.obj
if not "%errorlevel%"=="0" exit /b 1
Cache\VoidScript\Diagnostics\InspectDump.exe %*