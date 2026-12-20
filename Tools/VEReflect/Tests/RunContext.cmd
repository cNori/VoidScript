@echo off
setlocal
where cl >nul 2>nul
if errorlevel 1 (
 for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do call "%%i\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64
)
pushd "%~dp0../../.."
if not exist Cache\VE_Reflect\FlaxContextTests mkdir Cache\VE_Reflect\FlaxContextTests
cl Tools\VEReflect\Tests\FlaxBuildContext.cpp /nologo /std:c++14 /EHsc /utf-8 /W4 /UNDEBUG /D_CRT_SECURE_NO_WARNINGS /Fe:Cache\VE_Reflect\FlaxContextTests\Adapter.exe /Fo:Cache\VE_Reflect\FlaxContextTests\Adapter.obj
if not "%errorlevel%"=="0" exit /b 1
Cache\VE_Reflect\FlaxContextTests\Adapter.exe
if not "%errorlevel%"=="0" exit /b 1
cl Tools\VEReflect\Tests\ArrayFormatting.cpp Source\VoidScript\Core\Text\Source.cpp Source\VoidScript\Core\Text\SourceModel.cpp Source\VoidScript\Core\Project\Settings.cpp Source\VoidScript\Core\Graph\NodeInstance.cpp Source\VoidScript\Diagnostic.cpp /nologo /std:c++14 /EHsc /utf-8 /W4 /UNDEBUG /D_CRT_SECURE_NO_WARNINGS /Fe:Cache\VE_Reflect\FlaxContextTests\ArrayFormatting.exe /Fo:Cache\VE_Reflect\FlaxContextTests\
if not "%errorlevel%"=="0" exit /b 1
Cache\VE_Reflect\FlaxContextTests\ArrayFormatting.exe
if not "%errorlevel%"=="0" exit /b 1
cl Tools\VEReflect\Tests\ProgramEntries.cpp Source\VoidScript\Core\Graph\Lookup.cpp Source\VoidScript\Core\Text\Source.cpp Source\VoidScript\Core\Graph\NodeInstance.cpp Source\VoidScript\Diagnostic.cpp /nologo /std:c++14 /EHsc /utf-8 /W4 /UNDEBUG /D_CRT_SECURE_NO_WARNINGS /Fe:Cache\VE_Reflect\FlaxContextTests\ProgramEntries.exe /Fo:Cache\VE_Reflect\FlaxContextTests\
if not "%errorlevel%"=="0" exit /b 1
Cache\VE_Reflect\FlaxContextTests\ProgramEntries.exe
if not "%errorlevel%"=="0" exit /b 1
Binaries\Tools\VE_Reflect.exe reflect Tools\VEReflect\Tests\FlaxContextFixture.h --module ContextDefault --output Cache\VE_Reflect\FlaxContextTests --flax-build-context Cache\VE_Reflect\Build\VoidScriptEditorTarget\Windows\x64\Development\VoidScript\compile.json
if not "%errorlevel%"=="0" exit /b 1
Binaries\Tools\VE_Reflect.exe reflect Tools\VEReflect\Tests\FlaxContextFixture.h --module ContextOverride --output Cache\VE_Reflect\FlaxContextTests --flax-build-context Cache\VE_Reflect\Build\VoidScriptEditorTarget\Windows\x64\Development\VoidScript\compile.json -- -DVE_CONTEXT_COUNT=7
if not "%errorlevel%"=="0" exit /b 1
powershell -NoProfile -Command "$a=Get-Content Cache/VE_Reflect/FlaxContextTests/ContextDefault.reflect.json -Raw|ConvertFrom-Json;$b=Get-Content Cache/VE_Reflect/FlaxContextTests/ContextOverride.reflect.json -Raw|ConvertFrom-Json;if(($a.types|Where-Object name -eq 'FlaxContextFixture').size -ne 12 -or ($b.types|Where-Object name -eq 'FlaxContextFixture').size -ne 28){throw 'Inherited flags or explicit override changed the wrong layout'};Write-Output 'FLAX_CONTEXT_REAL_SCAN_PASS inherited Flax defines and layout; final explicit overrides'"
if not "%errorlevel%"=="0" exit /b 1
Binaries\Tools\VE_Reflect.exe reflect Tools\VEReflect\Tests\FlaxContextFixture.h --module ContextDefault --output Cache\VE_Reflect\FlaxContextTests --flax-build-context Cache\VE_Reflect\Build\VoidScriptEditorTarget\Windows\x64\Development\VoidScript\compile.json
if not "%errorlevel%"=="0" exit /b 1
Binaries\Tools\VE_Reflect.exe reflect Tools\VEReflect\Tests\StandaloneFixture.h --project Tools\VEReflect\Tests\EmptyContext.VoidProject --module StandaloneContext --output Cache\VE_Reflect\FlaxContextTests
if not "%errorlevel%"=="0" exit /b 1
powershell -NoProfile -Command "$p=Get-Content Cache/VE_Reflect/Build/VoidScriptEditorTarget/Windows/x64/Development/VoidScript/compile.json -Raw|ConvertFrom-Json;$p.command_arguments+=' /D VE_CONTEXT_COUNT=5';[IO.File]::WriteAllText((Join-Path $PWD 'Cache/VE_Reflect/FlaxContextTests/modified-context.json'),($p|ConvertTo-Json))"
if not "%errorlevel%"=="0" exit /b 1
Binaries\Tools\VE_Reflect.exe reflect Tools\VEReflect\Tests\FlaxContextFixture.h --module ContextChanged --output Cache\VE_Reflect\FlaxContextTests --flax-build-context Cache\VE_Reflect\FlaxContextTests\modified-context.json
if not "%errorlevel%"=="0" exit /b 1
powershell -NoProfile -Command "$p=Get-Content Cache/VE_Reflect/FlaxContextTests/modified-context.json -Raw|ConvertFrom-Json;$p.command_arguments=$p.command_arguments.Replace('VE_CONTEXT_COUNT=5','VE_CONTEXT_COUNT=6');[IO.File]::WriteAllText((Join-Path $PWD 'Cache/VE_Reflect/FlaxContextTests/modified-context.json'),($p|ConvertTo-Json))"
if not "%errorlevel%"=="0" exit /b 1
Binaries\Tools\VE_Reflect.exe reflect Tools\VEReflect\Tests\FlaxContextFixture.h --module ContextChanged --output Cache\VE_Reflect\FlaxContextTests --flax-build-context Cache\VE_Reflect\FlaxContextTests\modified-context.json
if not "%errorlevel%"=="0" exit /b 1
powershell -NoProfile -Command "$p=Get-Content Cache/VE_Reflect/FlaxContextTests/ContextChanged.reflect.json -Raw|ConvertFrom-Json;if(($p.types|Where-Object name -eq 'FlaxContextFixture').size -ne 24){throw 'Changed Flax definitions did not invalidate the cache'};Write-Output 'FLAX_CONTEXT_CACHE_PASS changed definitions trigger a new layout scan'"
if not "%errorlevel%"=="0" exit /b 1
Binaries\Tools\VE_Reflect.exe bind --project Tools\VEReflect\Tests\Folders.VoidProject --module FolderProbe --output Cache\VE_Reflect\FolderProbe --flax-build-context Cache\VE_Reflect\Build\VoidScriptEditorTarget\Windows\x64\Development\VoidScript\compile.json
if not "%errorlevel%"=="0" exit /b 1
powershell -NoProfile -Command "$p=Get-Content Cache/VE_Reflect/FolderProbe/FolderProbe.reflect.json -Raw|ConvertFrom-Json;$s=Get-Content Cache/VE_Reflect/FolderProbe/FolderProbe.VoidScript -Raw;if($p.unavailable_sources.Count -ne 1 -or $p.unavailable_sources[0].file -notlike '*Unavailable.h' -or !$s.Contains('struct UnusedData') -or !$s.Contains('enum UnusedEnum') -or $p.types.name -notcontains 'CppOnly'){throw 'Full-source discovery/projection failed'};Write-Output 'FULL_FOLDER_REFLECT_PASS unused types/enums, implementation metadata, generated exclusion and unavailable-unit diagnostics'"
if not "%errorlevel%"=="0" exit /b 1
cl Tools\VEReflect\Tests\FolderProbe.cpp Cache\VE_Reflect\FolderProbe\FolderProbe.reflect.cpp Source\VE_Reflect\VE_Reflect.cpp /nologo /std:c++14 /EHsc /utf-8 /W4 /UNDEBUG /D_CRT_SECURE_NO_WARNINGS /ISource\VE_Reflect /Fe:Cache\VE_Reflect\FlaxContextTests\FolderProbe.exe /Fo:Cache\VE_Reflect\FlaxContextTests\
if not "%errorlevel%"=="0" exit /b 1
Cache\VE_Reflect\FlaxContextTests\FolderProbe.exe
if not "%errorlevel%"=="0" exit /b 1
copy /y Tools\VEReflect\Tests\Capture.VoidProject Cache\VE_Reflect\FlaxContextTests\Captured.VoidProject >nul
Binaries\Tools\VE_Reflect.exe capture-build-context --project Cache\VE_Reflect\FlaxContextTests\Captured.VoidProject --flax-build-context Cache\VE_Reflect\Build\VoidScriptEditorTarget\Windows\x64\Development\VoidScript\compile.json
if not "%errorlevel%"=="0" exit /b 1
powershell -NoProfile -Command "$p=Get-Item Cache/VE_Reflect/FlaxContextTests/Captured.VoidProject;[IO.File]::WriteAllText((Join-Path $PWD 'Cache/VE_Reflect/FlaxContextTests/capture-stamp.txt'),$p.LastWriteTimeUtc.Ticks.ToString());$s=[IO.File]::ReadAllText($p.FullName);if(!$s.Contains('const ulong Info   = 0; // keep spacing') -or !$s.Contains('Keep this comment')){throw 'Capture damaged unrelated layout'}"
if not "%errorlevel%"=="0" exit /b 1
Binaries\Tools\VE_Reflect.exe capture-build-context --project Cache\VE_Reflect\FlaxContextTests\Captured.VoidProject --flax-build-context Cache\VE_Reflect\Build\VoidScriptEditorTarget\Windows\x64\Development\VoidScript\compile.json
if not "%errorlevel%"=="0" exit /b 1
powershell -NoProfile -Command "$p=Get-Item Cache/VE_Reflect/FlaxContextTests/Captured.VoidProject;$ticks=[IO.File]::ReadAllText((Join-Path $PWD 'Cache/VE_Reflect/FlaxContextTests/capture-stamp.txt'));if($p.LastWriteTimeUtc.Ticks.ToString() -ne $ticks){throw 'Identical capture rewrote descriptor'}"
if not "%errorlevel%"=="0" exit /b 1
Binaries\Tools\VE_Reflect.exe reflect Tools\VEReflect\Tests\FlaxContextFixture.h --project Cache\VE_Reflect\FlaxContextTests\Captured.VoidProject --module Captured --output Cache\VE_Reflect\FlaxContextTests
if not "%errorlevel%"=="0" exit /b 1
powershell -NoProfile -Command "$p=Get-Content Cache/VE_Reflect/FlaxContextTests/Captured.reflect.json -Raw|ConvertFrom-Json;if(($p.types|Where-Object name -eq 'FlaxContextFixture').size -ne 12){throw 'Source-backed capture lost target flags'};Write-Output 'FLAX_CAPTURE_PROJECT_PASS definitions/options split, no JSON-path setting, unchanged layout, idempotent writes and actual libclang layout'"
if not "%errorlevel%"=="0" exit /b 1
popd