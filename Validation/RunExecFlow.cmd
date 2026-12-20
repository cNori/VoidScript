@echo off
setlocal
for %%R in ("%~dp0..") do set "REPO=%%~fR"
where cl >nul 2>nul
if errorlevel 1 (
    if not exist "%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" (
        echo ERROR: Install the Visual Studio C++ tools or run from an x64 developer prompt.
        exit /b 2
    )
    for /f "usebackq tokens=*" %%V in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do call "%%V\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64
)
where cl >nul 2>nul
if errorlevel 1 exit /b 2
set "OUT=%REPO%\Cache\ExecFlow"
if not exist "%OUT%" mkdir "%OUT%"
if not exist "%OUT%" exit /b 2
pushd "%REPO%" || exit /b 2
cl "%REPO%\Validation\ExecFlow.cpp" "%REPO%\Source\VE_Reflect\VE_Reflect.cpp" "%REPO%\Source\VoidScript\Core\Runtime\ModuleInstance.cpp" "%REPO%\Source\VoidScript\Core\Runtime\NativeBindings.cpp" "%REPO%\Source\VoidScript\Core\Runtime\ReflectionServices.cpp" "%REPO%\Source\VoidScript\Core\Runtime\Generated\RuntimeReflection.reflect.cpp" "%REPO%\Source\VoidScript\Core\Graph\Lowering.cpp" "%REPO%\Source\VoidScript\Core\Graph\Lookup.cpp" "%REPO%\Source\VoidScript\Core\Graph\CppGenerator.cpp" "%REPO%\Source\VoidScript\Core\Graph\NodeInstance.cpp" "%REPO%\Source\VoidScript\Core\ASM\Optimizer.cpp" "%REPO%\Source\VoidScript\Core\ASM\Validator.cpp" "%REPO%\Source\VoidScript\Core\ASM\Instructions.cpp" "%REPO%\Source\VoidScript\Core\Text\Source.cpp" "%REPO%\Source\VoidScript\Core\Text\SourceModel.cpp" "%REPO%\Source\VoidScript\Core\Runtime\Interpreter.cpp" "%REPO%\Source\VoidScript\Core\Runtime\CallBindings.cpp" "%REPO%\Source\VoidScript\Core\StandardLibrary.cpp" "%REPO%\Source\VoidScript\Diagnostic.cpp" /I"%REPO%\Source\VE_Reflect" /I"%REPO%\Source\VoidScript" /I"%REPO%\Source" /nologo /std:c++14 /EHsc /utf-8 /W4 /Od /Zi /D_CRT_SECURE_NO_WARNINGS /Fo:"%OUT%\\" /Fe:"%OUT%\ExecFlow.exe"
if errorlevel 1 goto failed
"%OUT%\ExecFlow.exe"
if errorlevel 1 goto failed
pushd "%OUT%"
for %%F in (Raw Optimized) do (
    cl %%F.cpp Lowering.obj Optimizer.obj ReflectionServices.obj Source.obj SourceModel.obj NodeInstance.obj Diagnostic.obj Validator.obj Lookup.obj Instructions.obj /I"%REPO%\Source\VoidScript" /I"%REPO%\Source" /I"%REPO%" /I"%REPO%\Source\VE_Reflect" /I"%REPO%\Validation" /nologo /std:c++14 /EHsc /utf-8 /W4 /O2 /D_CRT_SECURE_NO_WARNINGS /Fe:%%F.exe
    if errorlevel 1 goto failed
    %%F.exe
    if errorlevel 1 goto failed
)
echo EXEC_FLOW_NATIVE_PASS: interpreter and generated C++ in both modes
popd
popd
exit /b 0
:failed
echo EXEC_FLOW_VALIDATION_FAILED
popd
exit /b 1
