@echo off
setlocal
for %%R in ("%~dp0..") do set "REPO=%%~fR"
if "%~1"=="" (
    echo Usage: BuildCore.cmd output-directory [Debug^|Release]
    exit /b 2
)
for %%O in ("%~1") do set "OUT=%%~fO"
set "CORE_CONFIGURATION=Debug"
set "CORE_OPTIMIZATION=/Od"
if /i "%~2"=="Release" (
    set "CORE_CONFIGURATION=Release"
    set "CORE_OPTIMIZATION=/O2"
)
where cl >nul 2>nul
if errorlevel 1 (
    if not exist "%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" exit /b 2
    for /f "usebackq tokens=*" %%V in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do call "%%V\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64
)
where cl >nul 2>nul
if errorlevel 1 exit /b 2
if not exist "%OUT%" mkdir "%OUT%"
if not exist "%OUT%" exit /b 2
rem File-list comparison also invalidates the cache after a deletion or rename.
> "%OUT%\CurrentInputs.txt" (
    for /r "%REPO%\Source\VoidScript\Core" %%F in (*.h *.cpp *.inc) do echo %%~fF
    for /r "%REPO%\Source\VE_Reflect" %%F in (*.h *.cpp) do echo %%~fF
)
if exist "%OUT%\CoreInputs.txt" (
    fc /b "%OUT%\CurrentInputs.txt" "%OUT%\CoreInputs.txt" >nul
    if not errorlevel 1 (
        rem Reuse the library only while every core input and this build recipe are unchanged.
        powershell -NoProfile -Command "$library=Join-Path $env:OUT 'VoidScriptCore.lib'; if(!(Test-Path -LiteralPath $library)){exit 1}; $mode=Join-Path $env:OUT 'CoreMode.txt'; if(!(Test-Path -LiteralPath $mode) -or (Get-Content -LiteralPath $mode) -ne $env:CORE_CONFIGURATION){exit 1}; $stamp=(Get-Item -LiteralPath $library).LastWriteTimeUtc; $files=@(Get-ChildItem -LiteralPath ($env:REPO+'\Source\VoidScript\Core'),($env:REPO+'\Source\VE_Reflect') -Recurse -File); $files+=Get-Item -LiteralPath ($env:REPO+'\Source\VoidScript\Diagnostic.h'),($env:REPO+'\Source\VoidScript\Diagnostic.cpp'),($env:REPO+'\Tools\BuildCore.cmd'); if($files | Where-Object { $_.Extension -in '.h','.cpp','.inc','.cmd' -and $_.LastWriteTimeUtc -gt $stamp } | Select-Object -First 1){exit 1}; exit 0" >nul
        if not errorlevel 1 exit /b 0
    )
)
> "%OUT%\CoreSources.rsp" (
    echo "%REPO%\Source\VE_Reflect\VE_Reflect.cpp"
    echo "%REPO%\Source\VoidScript\Diagnostic.cpp"
    echo "%REPO%\Source\VoidScript\Core\StandardLibrary.cpp"
    for %%D in (ASM Graph Text Runtime Project) do for %%F in ("%REPO%\Source\VoidScript\Core\%%D\*.cpp") do if exist "%%~fF" echo "%%~fF"
    rem The reflection tool must bootstrap before its own catalogue exists.
    if exist "%REPO%\Source\VoidScript\Core\Runtime\Generated\RuntimeReflection.reflect.cpp" echo "%REPO%\Source\VoidScript\Core\Runtime\Generated\RuntimeReflection.reflect.cpp"
)
cl @"%OUT%\CoreSources.rsp" /c /nologo /std:c++14 /EHsc /utf-8 /W4 %CORE_OPTIMIZATION% /Zi /D_CRT_SECURE_NO_WARNINGS /I"%REPO%\Source\VE_Reflect" /I"%REPO%\Source\VoidScript" /I"%REPO%\Source" /Fo:"%OUT%\\" /Fd:"%OUT%\Core.pdb"
if errorlevel 1 exit /b 1
> "%OUT%\CoreObjects.rsp" (
    for /f "usebackq delims=" %%S in ("%OUT%\CoreSources.rsp") do for %%F in (%%S) do echo "%OUT%\%%~nF.obj"
)
lib /nologo /OUT:"%OUT%\VoidScriptCore.lib" @"%OUT%\CoreObjects.rsp"
if errorlevel 1 exit /b 1
> "%OUT%\CoreMode.txt" echo %CORE_CONFIGURATION%
copy /y "%OUT%\CurrentInputs.txt" "%OUT%\CoreInputs.txt" >nul
exit /b 0
