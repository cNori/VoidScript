@echo off
setlocal
for %%R in ("%~dp0..") do set "REPO=%%~fR"
pushd "%REPO%" || exit /b 2
for /f "usebackq tokens=*" %%V in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do call "%%V\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64
call Tools\BuildCore.cmd Cache\Core\Release Release
if errorlevel 1 exit /b 1
cl Validation\FunctionJit.cpp /ISource\VoidScript /ISource\VE_Reflect /nologo /std:c++14 /EHsc /O2 /D_CRT_SECURE_NO_WARNINGS /Fo:Cache\Core\FunctionJit.obj /Fe:Cache\Core\FunctionJit.exe Cache\Core\Release\VoidScriptCore.lib
if errorlevel 1 exit /b 1
Cache\Core\FunctionJit.exe
if errorlevel 1 exit /b 1
cl Validation\FunctionJitGenerate.cpp /ISource\VoidScript /ISource\VE_Reflect /nologo /std:c++14 /EHsc /O2 /D_CRT_SECURE_NO_WARNINGS /Fo:Cache\Core\FunctionJitGenerate.obj /Fe:Cache\Core\FunctionJitGenerate.exe Cache\Core\Release\VoidScriptCore.lib
if errorlevel 1 exit /b 1
Cache\Core\FunctionJitGenerate.exe
if errorlevel 1 exit /b 1
for %%N in (Update Step) do (
 cl Cache\Core\%%N.Jit.cpp /LD /ISource\VoidScript /ISource\VE_Reflect /nologo /std:c++14 /EHsc /O2 /D_CRT_SECURE_NO_WARNINGS /Fo:Cache\Core\%%N.Jit.obj /Fe:Cache\Core\%%N.Jit.dll Cache\Core\Release\VoidScriptCore.lib
 if errorlevel 1 exit /b 1
)
cl Validation\FunctionJitNative.cpp /ISource\VoidScript /ISource\VE_Reflect /nologo /std:c++14 /EHsc /O2 /D_CRT_SECURE_NO_WARNINGS /Fo:Cache\Core\FunctionJitNative.obj /Fe:Cache\Core\FunctionJitNative.exe Cache\Core\Release\VoidScriptCore.lib
if errorlevel 1 exit /b 1
Cache\Core\FunctionJitNative.exe
exit /b %errorlevel%
