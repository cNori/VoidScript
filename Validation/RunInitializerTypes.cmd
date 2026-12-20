@echo off
setlocal
for %%R in ("%~dp0..") do set "REPO=%%~fR"
pushd "%REPO%" || exit /b 2
if not exist Cache\InitializerTypes mkdir Cache\InitializerTypes
for /f "usebackq tokens=*" %%V in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do call "%%V\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64
cl Validation\InitializerTypes.cpp Source\VoidScript\Core\Graph\Lowering.cpp Source\VoidScript\Core\Graph\Lookup.cpp Source\VoidScript\Core\Graph\NodeInstance.cpp Source\VoidScript\Core\ASM\Optimizer.cpp Source\VoidScript\Core\ASM\Validator.cpp Source\VoidScript\Core\ASM\Instructions.cpp Source\VoidScript\Core\Text\Source.cpp Source\VoidScript\Core\Text\SourceModel.cpp Source\VoidScript\Core\StandardLibrary.cpp Source\VoidScript\Diagnostic.cpp /ISource\VoidScript /ISource\VE_Reflect /nologo /std:c++14 /EHsc /O2 /D_CRT_SECURE_NO_WARNINGS /Fo:Cache\InitializerTypes\ /Fe:Cache\InitializerTypes\InitializerTypes.exe
if errorlevel 1 exit /b 1
Cache\InitializerTypes\InitializerTypes.exe
exit /b %errorlevel%