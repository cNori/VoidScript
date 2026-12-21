@echo off
setlocal
for %%R in ("%~dp0../../..") do set "REPO=%%~fR"
call "%REPO%\Tools\BuildVEReflect.cmd"
if errorlevel 1 exit /b 1
pushd "%REPO%"
Binaries\Tools\VE_Reflect.exe bind Tools\VEReflect\Tests\CallableFixture.h --project Tools\VEReflect\Tests\EmptyContext.VoidProject --force --module CallableFixture --output Cache\VE_Reflect\CallableTests
if errorlevel 1 goto failed
where cl >nul 2>nul
if errorlevel 1 (
for /f "usebackq tokens=*" %%V in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do call "%%V\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64
)
cl Tools\VEReflect\Tests\CallableProjection.cpp Cache\VE_Reflect\CallableTests\CallableFixture.reflect.cpp /ISource\VoidScript /ISource\VE_Reflect /nologo /std:c++14 /EHsc /utf-8 /O2 /W4 /D_CRT_SECURE_NO_WARNINGS /Fo:Cache\VE_Reflect\CallableTests\ /Fe:Cache\VE_Reflect\CallableTests\CallableProjection.exe Cache\Core\Release\VoidScriptCore.lib
if errorlevel 1 goto failed
Cache\VE_Reflect\CallableTests\CallableProjection.exe
if errorlevel 1 goto failed
for %%M in (Raw Optimized) do (
cl Cache\VE_Reflect\CallableTests\%%M.cpp /ISource /ISource\VoidScript /ISource\VE_Reflect /nologo /std:c++14 /EHsc /utf-8 /O2 /W4 /D_CRT_SECURE_NO_WARNINGS /Fo:Cache\VE_Reflect\CallableTests\%%M.obj /Fe:Cache\VE_Reflect\CallableTests\%%M.exe Cache\Core\Release\VoidScriptCore.lib
if errorlevel 1 goto failed
Cache\VE_Reflect\CallableTests\%%M.exe
if errorlevel 1 goto failed
)
echo CALLABLE_CPP_PASS raw and optimized native calls and struct properties
popd
exit /b 0
:failed
popd
exit /b 1
