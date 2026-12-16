@echo off
setlocal
where cl >nul 2>nul
if errorlevel 1 (
 for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do call "%%i\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64
)
if not exist "%~dp0../Cache/UICompiler" mkdir "%~dp0../Cache/UICompiler"
pushd "%~dp0../Cache/UICompiler"
cl "%~dp0UICodegen.cpp" "%~dp0../Source/VoidScript/Core/Project/Settings.cpp" "%~dp0../Source/VoidScript/Core/Text/SourceModel.cpp" "%~dp0../Source/VoidScript/Core/Graph/Lowering.cpp" "%~dp0../Source/VoidScript/Core/Graph/Lookup.cpp" "%~dp0../Source/VoidScript/Core/Graph/CppGenerator.cpp" "%~dp0../Source/VoidScript/Core/Graph/NodeInstance.cpp" "%~dp0../Source/VoidScript/Core/ASM/Optimizer.cpp" "%~dp0../Source/VoidScript/Core/ASM/Validator.cpp" "%~dp0../Source/VoidScript/Core/ASM/Instructions.cpp" "%~dp0../Source/VoidScript/Core/Text/Source.cpp" "%~dp0../Source/VoidScript/Core/StandardLibrary.cpp" "%~dp0../Source/VoidScript/Diagnostic.cpp" /I"%~dp0../Source/VoidScript" /I"%~dp0../Source/VE_Reflect" /nologo /std:c++14 /EHsc /utf-8 /O2 /D_CRT_SECURE_NO_WARNINGS /Fe:UICodegen.exe
set result=%errorlevel%
popd
exit /b %result%
