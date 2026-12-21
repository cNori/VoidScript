@echo off
setlocal
for %%R in ("%~dp0..") do set "REPO=%%~fR"
pushd "%REPO%" || exit /b 2
for /f "usebackq tokens=*" %%V in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do call "%%V\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64
if not exist Cache\ChipHandoff mkdir Cache\ChipHandoff
call Tools\BuildCore.cmd Cache\Core\Release Release
if errorlevel 1 exit /b 1
Binaries\Tools\VE_Reflect.exe bind Source/VoidScript/Core/Runtime/ChipRuntime.h --force --module ChipRuntime --output Cache/ChipHandoff/Generated --include-spelling Core/Runtime/ChipRuntime.h --root Source/VoidScript/Core/Runtime --include-root Source/VoidScript --include *ChipRuntime* -- -x c++ -std=c++14 -ISource/VoidScript -ISource/VE_Reflect -DVOID_SCRIPT_CORE_API=
if errorlevel 1 exit /b 1
cl Validation\ChipHandoff.cpp Cache\ChipHandoff\Generated\ChipRuntime.reflect.cpp Cache\ChipHandoff\Generated\ChipRuntime.source.cpp /ISource\VoidScript /ISource\VE_Reflect /nologo /std:c++14 /EHsc /O2 /D_CRT_SECURE_NO_WARNINGS /Fo:Cache\ChipHandoff\ /Fe:Cache\ChipHandoff\Check.exe Cache\Core\Release\VoidScriptCore.lib
if errorlevel 1 exit /b 1
Cache\ChipHandoff\Check.exe
exit /b %errorlevel%
