@echo off
setlocal
for %%R in ("%~dp0..") do set "REPO=%%~fR"
pushd "%REPO%" || exit /b 2
for /f "usebackq tokens=*" %%V in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do call "%%V\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64
if not exist Cache\Automation mkdir Cache\Automation
cl Validation\AutomationProgramTest.cpp Source\VoidScript\Core\Runtime\AutomationProgram.cpp Source\VoidScript\Core\Runtime\ScalarArithmetic.cpp Source\VoidScript\Core\Runtime\InterpreterValues.cpp Source\VoidScript\Core\ASM\Instructions.cpp Source\VoidScript\Diagnostic.cpp /ISource\VoidScript /ISource\VE_Reflect /nologo /std:c++14 /EHsc /O2 /D_CRT_SECURE_NO_WARNINGS /Fo:Cache\Automation\ /Fe:Cache\Automation\Test.exe
if errorlevel 1 exit /b 1
Cache\Automation\Test.exe
exit /b %errorlevel%

