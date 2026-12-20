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
cl /c "%REPO%\Source\VoidScript\Core\Graph\CppGenerator.cpp" "%REPO%\Source\VoidScript\Core\Runtime\ModuleInstance.cpp" "%REPO%\Source\VoidScript\Core\Runtime\NativeBindings.cpp" "%REPO%\Source\VoidScript\Core\Runtime\ReflectionServices.cpp" "%REPO%\Source\VoidScript\Core\Runtime\Generated\RuntimeReflection.reflect.cpp" "%REPO%\Source\VE_Reflect\VE_Reflect.cpp" "%REPO%\Source\VoidScript\Core\Graph\Lowering.cpp" "%REPO%\Source\VoidScript\Core\Graph\Lookup.cpp" "%REPO%\Source\VoidScript\Core\Graph\NodeInstance.cpp" "%REPO%\Source\VoidScript\Core\ASM\Optimizer.cpp" "%REPO%\Source\VoidScript\Core\ASM\Validator.cpp" "%REPO%\Source\VoidScript\Core\ASM\Instructions.cpp" "%REPO%\Source\VoidScript\Core\Text\Source.cpp" "%REPO%\Source\VoidScript\Core\Text\SourceModel.cpp" "%REPO%\Source\VoidScript\Core\Runtime\Interpreter.cpp" "%REPO%\Source\VoidScript\Core\Runtime\CallBindings.cpp" "%REPO%\Source\VoidScript\Core\StandardLibrary.cpp" "%REPO%\Source\VoidScript\Diagnostic.cpp" /I"%REPO%\Source" /I"%REPO%\Source\VoidScript" /I"%REPO%\Source\VE_Reflect" /nologo /std:c++14 /EHsc /O2 /D_CRT_SECURE_NO_WARNINGS

if errorlevel 1 goto compileFailed
cl "%REPO%\Validation\NativeEnums\Runner.cpp" EnumFixture.reflect.cpp ModuleInstance.obj NativeBindings.obj ReflectionServices.obj RuntimeReflection.reflect.obj VE_Reflect.obj Lowering.obj Lookup.obj NodeInstance.obj Optimizer.obj Validator.obj Instructions.obj Source.obj SourceModel.obj Interpreter.obj CallBindings.obj StandardLibrary.obj Diagnostic.obj CppGenerator.obj /I"%REPO%\Source" /I"%REPO%\Source\VoidScript" /I"%REPO%\Source\VE_Reflect" /nologo /std:c++14 /EHsc /O2 /D_CRT_SECURE_NO_WARNINGS /Fo:.\ /Fe:Runner.exe
if errorlevel 1 goto compileFailed
popd
start "" /b /low /wait Cache\NativeEnums\Runner.exe
if errorlevel 1 goto failed
for %%M in (0 1) do (
    cl Cache\NativeEnums\Generated%%M.cpp /I"%REPO%\Source" /I"%REPO%\Source\VoidScript" /I"%REPO%\Source\VE_Reflect" /nologo /std:c++14 /EHsc /O2 /Fo:Cache\NativeEnums\Generated%%M.obj /Fe:Cache\NativeEnums\Generated%%M.exe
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