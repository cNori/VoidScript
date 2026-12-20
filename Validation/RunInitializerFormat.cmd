@echo off
setlocal
for %%R in ("%~dp0..") do set "REPO=%%~fR"
pushd "%REPO%" || exit /b 2
if not exist Cache\InitializerFormat mkdir Cache\InitializerFormat
for /f "usebackq tokens=*" %%V in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do call "%%V\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64
cl Validation\InitializerFormat.cpp Source\VoidScript\Core\Text\Source.cpp Source\VoidScript\Core\Graph\NodeInstance.cpp Source\VoidScript\Core\ASM\Instructions.cpp Source\VoidScript\Diagnostic.cpp /ISource\VoidScript /nologo /std:c++14 /EHsc /O2 /D_CRT_SECURE_NO_WARNINGS /Fo:Cache\InitializerFormat\ /Fe:Cache\InitializerFormat\InitializerFormat.exe
if errorlevel 1 exit /b 1
Cache\InitializerFormat\InitializerFormat.exe
exit /b %errorlevel%
