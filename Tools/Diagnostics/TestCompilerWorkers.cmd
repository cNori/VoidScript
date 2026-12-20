@echo off
setlocal
where cl >nul 2>nul
if errorlevel 1 (
 for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do call "%%i\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64
)
pushd "%~dp0../.."
if not exist Cache\VoidScript\Diagnostics mkdir Cache\VoidScript\Diagnostics
cl Tools\Diagnostics\CompilerWorkersTest.cpp /nologo /std:c++14 /EHsc /W4 /UNDEBUG /fsanitize=address /Zi /Fe:Cache\VoidScript\Diagnostics\CompilerWorkersTest.exe /Fo:Cache\VoidScript\Diagnostics\CompilerWorkersTest.obj /Fd:Cache\VoidScript\Diagnostics\CompilerWorkersTest.pdb
if not "%errorlevel%"=="0" exit /b 1
Cache\VoidScript\Diagnostics\CompilerWorkersTest.exe