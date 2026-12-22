@echo off
setlocal
for %%R in ("%~dp0..") do set "REPO=%%~fR"
if "%~1"=="" (
    echo Usage: GenerateHostBindings.cmd ^<active Flax checkout^>
    exit /b 2
)
for %%E in ("%~1") do set "FLAX_SOURCE=%%~fE\Source"
if not exist "%FLAX_SOURCE%\Engine\Input\Input.h" exit /b 2
set "PROJECT=%~2"
if not defined PROJECT (
    for %%R in ("%REPO%\..\..") do for %%P in ("%%~fR\*Project.VoidProject") do if exist "%%~fP" set "PROJECT=%%~fP"
)
if not defined PROJECT set "PROJECT=%REPO%\VoidScriptProject.VoidProject"
if not exist "%PROJECT%" exit /b 2
pushd "%REPO%" || exit /b 2
if not exist Binaries\Tools\VE_Reflect.exe (
    echo Build Tools/BuildVEReflect.cmd first.
    popd
    exit /b 2
)
Binaries\Tools\VE_Reflect.exe bind ^
 "%FLAX_SOURCE%\Engine\Render2D\Render2D.h" ^
 "%FLAX_SOURCE%\Engine\Core\Math\Rectangle.h" ^
 "%FLAX_SOURCE%\Engine\Core\Math\Color.h" ^
 "%FLAX_SOURCE%\Engine\Core\Math\Vector2.h" ^
 "%FLAX_SOURCE%\Engine\Core\Math\Viewport.h" ^
 "%FLAX_SOURCE%\Engine\Core\Types\BaseTypes.h" ^
 "%FLAX_SOURCE%\Engine\Platform\Base\WindowBase.h" ^
 "%FLAX_SOURCE%\Engine\Platform\Windows\WindowsWindow.h" ^
 "%FLAX_SOURCE%\Engine\Platform\CreateWindowSettings.h" ^
 "%FLAX_SOURCE%\Engine\Input\Input.h" ^
 "%REPO%\Source\VoidScript\Host\ScreenHost.h" ^
 --module FlaxRender2D --output Source/VoidScript/Host/Generated ^
 --project "%PROJECT%" --full --instance-methods ^
 --native-class WindowsWindow=Window --metadata-only-field CreateWindowSettings::TypeInitializer ^
 --lifetime-hook Object=VoidScriptHost::NativeLifetime ^
 --lifetime-header "%REPO%\Source\VoidScript\Host\NativeLifetime.h" ^
 --include-root "%FLAX_SOURCE%" --include-root "%REPO%\Source"
set "RESULT=%ERRORLEVEL%"
popd
exit /b %RESULT%
