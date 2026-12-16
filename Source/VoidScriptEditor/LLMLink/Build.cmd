@echo off
setlocal
where cl >nul 2>nul
if errorlevel 1 (
    for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do call "%%i\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64
)
if not exist "%~dp0bin" mkdir "%~dp0bin"
pushd "%~dp0bin"
cl "%~dp0..\..\VoidScript\Core\StandardLibrary.cpp" /nologo /std:c++14 /EHsc /utf-8 /W4 /O2 /D_CRT_SECURE_NO_WARNINGS /DVOID_SCRIPT_LLMLINK_STANDALONE /I"%~dp0..\..\VE_Reflect" "%~dp0..\..\VoidScript\Core\Runtime\Interpreter.cpp" "%~dp0..\..\VoidScript\Core\Runtime\CallBindings.cpp" "%~dp0Main.cpp" "%~dp0Link.cpp" "%~dp0GeneratorHost.cpp" "%~dp0..\..\VoidScript\Core\Text\Source.cpp" "%~dp0..\..\VoidScript\Core\Text\SourceModel.cpp" "%~dp0..\..\VoidScript\Core\Graph\NodeInstance.cpp" "%~dp0..\..\VoidScript\Core\Graph\Lookup.cpp" "%~dp0..\..\VoidScript\Core\Graph\Lowering.cpp" "%~dp0..\..\VoidScript\Core\ASM\Optimizer.cpp" "%~dp0..\..\VoidScript\Core\ASM\Validator.cpp" "%~dp0..\..\VoidScript\Core\ASM\Instructions.cpp" "%~dp0..\..\VoidScript\Diagnostic.cpp" /Fe:LLMLink.exe
set "buildResult=%errorlevel%"
popd
exit /b %buildResult%
