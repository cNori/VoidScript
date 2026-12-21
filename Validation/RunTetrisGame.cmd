@echo off
setlocal
for %%R in ("%~dp0..") do set "REPO=%%~fR"
pushd "%REPO%" || exit /b 2
if not exist Cache\LiveTetris mkdir Cache\LiveTetris
for /f "usebackq tokens=*" %%V in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do call "%%V\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64
call Tools\BuildCore.cmd Cache\Core\Release Release
if errorlevel 1 exit /b 1
cl Validation\SemanticDiagnostics.cpp /ISource\VoidScript /ISource\VE_Reflect /nologo /std:c++14 /EHsc /O2 /D_CRT_SECURE_NO_WARNINGS /Fo:Cache\LiveTetris\SemanticDiagnostics.obj /Fe:Cache\LiveTetris\SemanticDiagnostics.exe Cache\Core\Release\VoidScriptCore.lib
if errorlevel 1 exit /b 1
Cache\LiveTetris\SemanticDiagnostics.exe
if errorlevel 1 exit /b 1
cl Validation\TetrisGame.cpp /ISource\VoidScript /ISource\VE_Reflect /nologo /std:c++14 /EHsc /O2 /D_CRT_SECURE_NO_WARNINGS /Fo:Cache\LiveTetris\RewriteCheck.obj /Fe:Cache\LiveTetris\RewriteCheck.exe Cache\Core\Release\VoidScriptCore.lib
if errorlevel 1 exit /b 1
Cache\LiveTetris\RewriteCheck.exe
if errorlevel 1 exit /b 1
for %%M in (Debug Optimized) do (
cl Cache\LiveTetris\Game.%%M.cpp /ISource /ISource\VoidScript /ISource\VE_Reflect /nologo /std:c++14 /EHsc /O2 /D_CRT_SECURE_NO_WARNINGS /Fo:Cache\LiveTetris\Game.%%M.obj /Fe:Cache\LiveTetris\Game.%%M.exe Cache\Core\Release\VoidScriptCore.lib
if errorlevel 1 exit /b 1
Cache\LiveTetris\Game.%%M.exe
if errorlevel 1 exit /b 1
)
echo TETRIS_CPP_PASS debug and optimized
popd
exit /b 0
