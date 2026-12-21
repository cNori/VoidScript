@echo off
setlocal
for %%R in ("%~dp0../../..") do set "REPO=%%~fR"
call "%REPO%\Tools\BuildVEReflect.cmd"
if errorlevel 1 exit /b 1
pushd "%REPO%"
Binaries\Tools\VE_Reflect.exe bind Tools\VEReflect\Tests\DelegateFixture.h --project Tools\VEReflect\Tests\EmptyContext.VoidProject --force --module DelegateFixture --output Cache\VE_Reflect\DelegateTests
if errorlevel 1 goto failed
where cl >nul 2>nul
if errorlevel 1 (
for /f "usebackq tokens=*" %%V in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do call "%%V\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64
)
cl Tools\VEReflect\Tests\DelegateProjection.cpp Cache\VE_Reflect\DelegateTests\DelegateFixture.reflect.cpp /ISource\VoidScript /ISource\VE_Reflect /nologo /std:c++14 /EHsc /utf-8 /O2 /W4 /D_CRT_SECURE_NO_WARNINGS /Fo:Cache\VE_Reflect\DelegateTests\ /Fe:Cache\VE_Reflect\DelegateTests\DelegateProjection.exe Cache\Core\Release\VoidScriptCore.lib
if errorlevel 1 goto failed
Cache\VE_Reflect\DelegateTests\DelegateProjection.exe
if errorlevel 1 goto failed
for %%M in (Raw Optimized) do (
cl Cache\VE_Reflect\DelegateTests\%%M.cpp /ISource /ISource\VoidScript /ISource\VE_Reflect /nologo /std:c++14 /EHsc /utf-8 /O2 /W4 /D_CRT_SECURE_NO_WARNINGS /Fo:Cache\VE_Reflect\DelegateTests\%%M.obj /Fe:Cache\VE_Reflect\DelegateTests\%%M.exe Cache\Core\Release\VoidScriptCore.lib
if errorlevel 1 goto failed
Cache\VE_Reflect\DelegateTests\%%M.exe
if errorlevel 1 goto failed
)
echo DELEGATE_CPP_PASS raw and optimized native events and reference callbacks
popd
exit /b 0
:failed
popd
exit /b 1

