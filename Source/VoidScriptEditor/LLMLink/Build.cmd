@echo off
setlocal
for %%R in ("%~dp0../../..") do set "REPO=%%~fR"
where cl >nul 2>nul
if errorlevel 1 (
    for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do call "%%i\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64
)
if not exist "%~dp0bin" mkdir "%~dp0bin"
pushd "%~dp0bin"
call "%REPO%\Tools\BuildCore.cmd" "%REPO%\Cache\Core\Release" Release
if errorlevel 1 exit /b 1
cl /nologo /std:c++14 /EHsc /utf-8 /W4 /O2 /D_CRT_SECURE_NO_WARNINGS /DVOID_SCRIPT_LLMLINK_STANDALONE /I"%~dp0..\..\VE_Reflect" "%~dp0Main.cpp" "%~dp0MCP.cpp" "%~dp0Link.cpp" "%~dp0GeneratorHost.cpp" /Fe:LLMLink.exe "%REPO%\Cache\Core\Release\VoidScriptCore.lib"
set "buildResult=%errorlevel%"
popd
exit /b %buildResult%
