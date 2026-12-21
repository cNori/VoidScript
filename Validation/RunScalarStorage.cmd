@echo off
setlocal
for %%R in ("%~dp0..") do set "REPO=%%~fR"
pushd "%REPO%" || exit /b 2
if not exist Cache\ScalarStorage mkdir Cache\ScalarStorage
for /f "usebackq tokens=*" %%V in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do call "%%V\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64
call "%REPO%\Tools\BuildCore.cmd" "%REPO%\Cache\Core\Release" Release
if errorlevel 1 exit /b 1
cl Validation\ScalarStorage.cpp /ISource\VoidScript /ISource\VE_Reflect /nologo /std:c++14 /EHsc /O2 /D_CRT_SECURE_NO_WARNINGS /Fo:Cache\ScalarStorage\ /Fe:Cache\ScalarStorage\ScalarStorage.exe "%REPO%\Cache\Core\Release\VoidScriptCore.lib"
if errorlevel 1 exit /b 1
Cache\ScalarStorage\ScalarStorage.exe
if errorlevel 1 exit /b 1
for %%M in (Raw Optimized) do (
cl Cache\ScalarStorage\%%M.cpp /ISource /ISource\VoidScript /ISource\VE_Reflect /nologo /std:c++14 /EHsc /utf-8 /O2 /D_CRT_SECURE_NO_WARNINGS /Fo:Cache\ScalarStorage\%%M.obj /Fe:Cache\ScalarStorage\%%M.exe Cache\Core\Release\VoidScriptCore.lib
if errorlevel 1 exit /b 1
Cache\ScalarStorage\%%M.exe
if errorlevel 1 exit /b 1
)
echo SCALAR_CPP_PASS raw and optimized
exit /b 0
