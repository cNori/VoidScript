@echo off
setlocal
for %%R in ("%~dp0..") do set "REPO=%%~fR"
pushd "%REPO%" || exit /b 2
for /f "usebackq tokens=*" %%V in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do call "%%V\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64
call Tools\BuildCore.cmd Cache\Core\Release Release
if errorlevel 1 exit /b 1
if errorlevel -2147483648 if not errorlevel 0 exit /b 1
cl Validation\CppStorage.cpp /ISource\VoidScript /ISource\VE_Reflect /nologo /std:c++14 /EHsc /O2 /D_CRT_SECURE_NO_WARNINGS /Fo:Cache\Core\CppStorage.obj /Fe:Cache\Core\CppStorage.exe Cache\Core\Release\VoidScriptCore.lib
if errorlevel 1 exit /b 1
if errorlevel -2147483648 if not errorlevel 0 exit /b 1
Cache\Core\CppStorage.exe
if errorlevel 1 exit /b 1
if errorlevel -2147483648 if not errorlevel 0 exit /b 1
for %%N in (Before After Final) do (
 cl Cache\Core\Storage.%%N.cpp /ISource\VoidScript /ISource\VE_Reflect /nologo /std:c++14 /EHsc /O2 /FIassert.h /D_CRT_SECURE_NO_WARNINGS /Fo:Cache\Core\Storage.%%N.obj /Fe:Cache\Core\Storage.%%N.exe Cache\Core\Release\VoidScriptCore.lib
 if errorlevel 1 exit /b 1
if errorlevel -2147483648 if not errorlevel 0 exit /b 1
 Cache\Core\Storage.%%N.exe
 if errorlevel 1 exit /b 1
if errorlevel -2147483648 if not errorlevel 0 exit /b 1
)
echo C++ storage access: before/after native behavior matches interpreter; calls, loops, skipped invalid receiver and standalone globals passed.
exit /b 0
