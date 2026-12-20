@echo off
setlocal
for %%R in ("%~dp0..") do set "REPO=%%~fR"
for /f "usebackq tokens=*" %%V in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do call "%%V\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64
where cl >nul 2>nul
if errorlevel 1 exit /b 2
if not exist "%REPO%\Cache\UIRuntime" mkdir "%REPO%\Cache\UIRuntime"
pushd "%REPO%" || exit /b 2
rem Build sequentially: no editor, /MP workers or background GUI processes.
cl /c Source\VoidScript\Core\Graph\CppGenerator.cpp Source\VoidScript\Core\Runtime\ModuleInstance.cpp Source\VoidScript\Core\Runtime\NativeBindings.cpp Source\VoidScript\Core\Runtime\ReflectionServices.cpp Source\VoidScript\Core\Runtime\Generated\RuntimeReflection.reflect.cpp Source\VE_Reflect\VE_Reflect.cpp Source\VoidScript\Core\Graph\Lowering.cpp Source\VoidScript\Core\Graph\Lookup.cpp Source\VoidScript\Core\Graph\NodeInstance.cpp Source\VoidScript\Core\ASM\Optimizer.cpp Source\VoidScript\Core\ASM\Validator.cpp Source\VoidScript\Core\ASM\Instructions.cpp Source\VoidScript\Core\Text\Source.cpp Source\VoidScript\Core\Text\SourceModel.cpp Source\VoidScript\Core\Runtime\Interpreter.cpp Source\VoidScript\Core\Runtime\CallBindings.cpp Source\VoidScript\Core\StandardLibrary.cpp Source\VoidScript\Diagnostic.cpp /ISource /ISource\VoidScript /ISource\VE_Reflect /nologo /std:c++14 /EHsc /O2 /D_CRT_SECURE_NO_WARNINGS /Fo:Cache\UIRuntime\
if errorlevel 1 goto failed
set "CORE=Cache\UIRuntime\ModuleInstance.obj Cache\UIRuntime\NativeBindings.obj Cache\UIRuntime\ReflectionServices.obj Cache\UIRuntime\RuntimeReflection.reflect.obj Cache\UIRuntime\VE_Reflect.obj Cache\UIRuntime\Lowering.obj Cache\UIRuntime\Lookup.obj Cache\UIRuntime\NodeInstance.obj Cache\UIRuntime\Optimizer.obj Cache\UIRuntime\Validator.obj Cache\UIRuntime\Instructions.obj Cache\UIRuntime\Source.obj Cache\UIRuntime\SourceModel.obj Cache\UIRuntime\Interpreter.obj Cache\UIRuntime\CallBindings.obj Cache\UIRuntime\StandardLibrary.obj Cache\UIRuntime\Diagnostic.obj Cache\UIRuntime\CppGenerator.obj"
cl Validation\UIRuntime\UIAssetCheck.cpp %CORE% /ISource /ISource\VoidScript /ISource\VE_Reflect /nologo /std:c++14 /EHsc /O2 /D_CRT_SECURE_NO_WARNINGS /Fo:Cache\UIRuntime\UIAssetCheck.obj /Fe:Cache\UIRuntime\UIAssetCheck.exe
if errorlevel 1 goto failed
start "" /b /low /wait Cache\UIRuntime\UIAssetCheck.exe
if errorlevel 1 goto failed
for %%M in (0 1) do (
    cl Cache\UIRuntime\UIAssetGenerated%%M.cpp %CORE% /ISource\VoidScript /ISource /ISource\VE_Reflect /nologo /std:c++14 /EHsc /O2 /D_CRT_SECURE_NO_WARNINGS /Fo:Cache\UIRuntime\UIAssetGenerated%%M.obj /Fe:Cache\UIRuntime\UIAssetGenerated%%M.exe
    if errorlevel 1 goto failed
    start "" /b /low /wait Cache\UIRuntime\UIAssetGenerated%%M.exe
    if errorlevel 1 goto failed
)
cl Validation\UIRuntime\UIAssetSurfaceCheck.cpp %CORE% /ISource /ISource\VoidScript /ISource\VE_Reflect /nologo /std:c++14 /EHsc /O2 /D_CRT_SECURE_NO_WARNINGS /Fo:Cache\UIRuntime\UIAssetSurfaceCheck.obj /Fe:Cache\UIRuntime\UIAssetSurfaceCheck.exe
if errorlevel 1 goto failed
start "" /b /low /wait Cache\UIRuntime\UIAssetSurfaceCheck.exe
if errorlevel 1 goto failed
for %%M in (0 1) do (
    cl Cache\UIRuntime\UIAssetSurfaceGenerated%%M.cpp %CORE% /ISource\VoidScript /ISource /ISource\VE_Reflect /nologo /std:c++14 /EHsc /O2 /D_CRT_SECURE_NO_WARNINGS /Fo:Cache\UIRuntime\UIAssetSurfaceGenerated%%M.obj /Fe:Cache\UIRuntime\UIAssetSurfaceGenerated%%M.exe
    if errorlevel 1 goto failed
    start "" /b /low /wait Cache\UIRuntime\UIAssetSurfaceGenerated%%M.exe
    if errorlevel 1 goto failed
)
echo UIASSET_VALIDATION_PASS: actual UI sources, interpreter and generated C++ in both modes
popd
exit /b 0
:failed
echo UIASSET_VALIDATION_FAILED
popd
exit /b 1
