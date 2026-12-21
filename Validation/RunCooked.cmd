@echo off
setlocal
for %%R in ("%~dp0..") do set "REPO=%%~fR"
pushd "%REPO%" || exit /b 2
for /f "usebackq tokens=*" %%V in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do call "%%V\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64
if not exist Cache\Cooked mkdir Cache\Cooked
call Tools\BuildCore.cmd Cache\Core\Release Release
if errorlevel 1 exit /b 1
cl Validation\CookedProgram.cpp /ISource\VoidScript /ISource\VE_Reflect /nologo /std:c++14 /EHsc /O2 /D_CRT_SECURE_NO_WARNINGS /Fo:Cache\Cooked\ /Fe:Cache\Cooked\Generate.exe Cache\Core\Release\VoidScriptCore.lib
if errorlevel 1 exit /b 1
Cache\Cooked\Generate.exe
if errorlevel 1 exit /b 1
rem Deliberately do not link the compiler library into the cooked executable.
cl Cache\Cooked\Program.cpp /ISource\VoidScript /ISource\VE_Reflect /nologo /std:c++14 /EHsc /O2 /D_CRT_SECURE_NO_WARNINGS /Fo:Cache\Cooked\ /Fe:Cache\Cooked\Program.exe
if errorlevel 1 exit /b 1
Cache\Cooked\Program.exe
exit /b %errorlevel%
