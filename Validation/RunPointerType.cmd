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
set "OUT=%REPO%\Cache\PointerType"
if not exist "%OUT%" mkdir "%OUT%"
if not exist "%OUT%" exit /b 2
pushd "%REPO%" || exit /b 2
call "%REPO%\Tools\BuildCore.cmd" "%REPO%\Cache\Core\Debug" Debug
if errorlevel 1 exit /b 1
cl "%REPO%\Validation\PointerType.cpp" /I"%REPO%\Source\VE_Reflect" /I"%REPO%\Source\VoidScript" /I"%REPO%\Source" /nologo /std:c++14 /EHsc /utf-8 /W4 /Od /Zi /D_CRT_SECURE_NO_WARNINGS /Fo:"%OUT%\\" /Fe:"%OUT%\PointerType.exe" "%REPO%\Cache\Core\Debug\VoidScriptCore.lib"
if errorlevel 1 goto failed
"%OUT%\PointerType.exe"
if errorlevel 1 goto failed
pushd "%OUT%"
for %%F in (Raw Optimized) do (
cl %%F.cpp /I"%REPO%\Source\VoidScript" /I"%REPO%\Source" /I"%REPO%" /I"%REPO%\Source\VE_Reflect" /I"%REPO%\Validation" /nologo /std:c++14 /EHsc /utf-8 /W4 /O2 /D_CRT_SECURE_NO_WARNINGS /Fe:%%F.exe "%REPO%\Cache\Core\Debug\VoidScriptCore.lib"
    if errorlevel 1 goto failed
    %%F.exe
    if errorlevel 1 goto failed
)
echo POINTER_TYPE_NATIVE_PASS: interpreter and generated C++ in both modes
popd
popd
exit /b 0
:failed
echo POINTER_TYPE_VALIDATION_FAILED
popd
exit /b 1
