@echo off
setlocal
for %%R in ("%~dp0..") do set "REPO=%%~fR"
for /f "usebackq tokens=*" %%V in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do call "%%V\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64
if not exist "%REPO%\Cache\CompiledCallbacks" mkdir "%REPO%\Cache\CompiledCallbacks"
pushd "%REPO%" || exit /b 2
cl Validation\CompiledCallbacks.cpp /ISource\VoidScript /nologo /std:c++14 /EHsc /O2 /Fo:Cache\CompiledCallbacks\ /Fe:Cache\CompiledCallbacks\CompiledCallbackCheck.exe
if errorlevel 1 exit /b 1
Cache\CompiledCallbacks\CompiledCallbackCheck.exe
exit /b %errorlevel%