@echo off
setlocal
for %%R in ("%~dp0..") do set "REPO=%%~fR"
pushd "%REPO%" || exit /b 2
if not exist "Binaries\Tools\VE_Reflect.exe" (
    echo Build Tools/BuildVEReflect.cmd first.
    popd
    exit /b 2
)
Binaries\Tools\VE_Reflect.exe bind "%REPO%\Source\VoidScript\Core\Runtime\ReflectionServices.h" --force --module RuntimeReflection --output Source/VoidScript/Core/Runtime/Generated --include-spelling VoidScript/Core/Runtime/ReflectionServices.h --root Source/VoidScript/Core/Runtime --include-root Source --include "*ReflectionServices*" -- -x c++ -std=c++14 -ISource/VoidScript -ISource/VE_Reflect -DVOID_SCRIPT_CORE_API=
set "RESULT=%ERRORLEVEL%"
popd
exit /b %RESULT%