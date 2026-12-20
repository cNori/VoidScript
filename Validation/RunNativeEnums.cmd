@echo off
setlocal
for %%R in ("%~dp0..") do set "REPO=%%~fR"
pushd "%REPO%" || exit /b 2
call Tools\BuildVEReflect.cmd
if errorlevel 1 goto failed
Binaries\Tools\VE_Reflect.exe bind Validation\NativeEnums\Api.h --module EnumFixture --output Cache\NativeEnums --force -- --target=x86_64-pc-windows-msvc -std=c++14
if errorlevel 1 goto failed
for /f "usebackq tokens=*" %%V in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do call "%%V\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64
pushd Cache\NativeEnums || goto failed
rem No editor is launched; source compilation is sequential, with no /MP workers.
call "%REPO%\Tools\BuildCore.cmd" "%REPO%\Cache\Core\Release" Release
if errorlevel 1 exit /b 1
cl "%REPO%\Validation\NativeEnums\Runner.cpp" EnumFixture.reflect.cpp /I"%REPO%\Source" /I"%REPO%\Source\VoidScript" /I"%REPO%\Source\VE_Reflect" /nologo /std:c++14 /EHsc /O2 /D_CRT_SECURE_NO_WARNINGS /Fo:.\ /Fe:Runner.exe "%REPO%\Cache\Core\Release\VoidScriptCore.lib"
if errorlevel 1 goto compileFailed
popd
start "" /b /low /wait Cache\NativeEnums\Runner.exe
if errorlevel 1 goto failed
for %%M in (0 1) do (
    cl Cache\NativeEnums\Generated%%M.cpp /I"%REPO%\Source" /I"%REPO%\Source\VoidScript" /I"%REPO%\Source\VE_Reflect" /nologo /std:c++14 /EHsc /O2 /Fo:Cache\NativeEnums\Generated%%M.obj /Fe:Cache\NativeEnums\Generated%%M.exe "%REPO%\Cache\Core\Release\VoidScriptCore.lib"
    if errorlevel 1 goto failed
    start "" /b /low /wait Cache\NativeEnums\Generated%%M.exe
    if errorlevel 1 goto failed
)
echo NATIVE_ENUM_VALIDATION_PASS
popd
exit /b 0
:compileFailed
popd
:failed
popd
exit /b 1
