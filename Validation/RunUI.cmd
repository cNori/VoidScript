@echo off
setlocal
for %%R in ("%~dp0..") do set "REPO=%%~fR"
set "MODE=%~1"
if "%MODE%"=="" set "MODE=layout"
if /i not "%MODE%"=="layout" if /i not "%MODE%"=="input" exit /b 2
for /f "usebackq tokens=*" %%V in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do call "%%V\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64
if not exist "%REPO%\Cache\UIRuntime" mkdir "%REPO%\Cache\UIRuntime"
pushd "%REPO%\Cache\UIRuntime" || exit /b 2
rem No editor is launched. Core compilation is sequential, with no /MP workers.
cl /c "%REPO%\Source\VoidScript\Core\Runtime\ModuleInstance.cpp" "%REPO%\Source\VoidScript\Core\Runtime\NativeBindings.cpp" "%REPO%\Source\VoidScript\Core\Runtime\ReflectionServices.cpp" "%REPO%\Source\VoidScript\Core\Runtime\Generated\RuntimeReflection.reflect.cpp" "%REPO%\Source\VE_Reflect\VE_Reflect.cpp" "%REPO%\Source\VoidScript\Core\Graph\Lowering.cpp" "%REPO%\Source\VoidScript\Core\Graph\Lookup.cpp" "%REPO%\Source\VoidScript\Core\Graph\NodeInstance.cpp" "%REPO%\Source\VoidScript\Core\ASM\Optimizer.cpp" "%REPO%\Source\VoidScript\Core\ASM\Validator.cpp" "%REPO%\Source\VoidScript\Core\ASM\Instructions.cpp" "%REPO%\Source\VoidScript\Core\Text\Source.cpp" "%REPO%\Source\VoidScript\Core\Text\SourceModel.cpp" "%REPO%\Source\VoidScript\Core\Runtime\Interpreter.cpp" "%REPO%\Source\VoidScript\Core\Runtime\CallBindings.cpp" "%REPO%\Source\VoidScript\Core\StandardLibrary.cpp" "%REPO%\Source\VoidScript\Diagnostic.cpp" /I"%REPO%\Source\VoidScript" /I"%REPO%\Source\VE_Reflect" /nologo /std:c++14 /EHsc /O2 /D_CRT_SECURE_NO_WARNINGS
if errorlevel 1 goto failed
set "CHECK=LayoutCheck"
if /i "%MODE%"=="input" set "CHECK=InputCheck"
cl "%REPO%\Validation\UIRuntime\%CHECK%.cpp" ModuleInstance.obj NativeBindings.obj ReflectionServices.obj RuntimeReflection.reflect.obj VE_Reflect.obj Lowering.obj Lookup.obj NodeInstance.obj Optimizer.obj Validator.obj Instructions.obj Source.obj SourceModel.obj Interpreter.obj CallBindings.obj StandardLibrary.obj Diagnostic.obj /I"%REPO%\Source\VoidScript" /I"%REPO%\Source\VE_Reflect" /nologo /std:c++14 /EHsc /O2 /D_CRT_SECURE_NO_WARNINGS /Fo:UIRuntimeRunner.obj /Fe:"%CHECK%.exe"
if errorlevel 1 goto failed
popd
pushd "%REPO%"
start "" /b /low /wait "Cache\UIRuntime\%CHECK%.exe"
set "RESULT=%errorlevel%"
popd
exit /b %RESULT%
:failed
popd
exit /b 1

