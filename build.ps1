$ErrorActionPreference = "Stop"

$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
$BuildDir = Join-Path $Root "build"
New-Item -ItemType Directory -Force -Path $BuildDir | Out-Null

$vcvarsCandidates = @(
    "C:\Program Files\Microsoft Visual Studio\2022\Enterprise\VC\Auxiliary\Build\vcvars64.bat",
    "C:\Program Files\Microsoft Visual Studio\2022\Professional\VC\Auxiliary\Build\vcvars64.bat",
    "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat",
    "C:\Program Files\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat",
    "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat",
    "C:\Program Files (x86)\Microsoft Visual Studio\2019\BuildTools\VC\Auxiliary\Build\vcvars64.bat",
    "C:\Program Files (x86)\Microsoft Visual Studio\2019\Community\VC\Auxiliary\Build\vcvars64.bat"
)

$hasClInPath = [bool](Get-Command "cl.exe" -ErrorAction SilentlyContinue)
$vcvarsCall = ""
if (-not $hasClInPath) {
    $vcvars = $vcvarsCandidates | Where-Object { Test-Path $_ } | Select-Object -First 1
    if (-not $vcvars) {
        throw "cl.exe not in PATH and vcvars64.bat not found."
    }
    $vcvarsCall = "call `"$vcvars`" >nul`r`nif errorlevel 1 exit /b 1"
}

$cmd = @"
$vcvarsCall
rc /nologo /fo "$BuildDir\avrt_dll.res" "$Root\src\avrt_dll.rc"
if errorlevel 1 exit /b 1
cl /nologo /O2 /EHsc /std:c++latest /W3 /MD /LD /DUNICODE /D_UNICODE /I"$Root\src" ^
  "$Root\src\dllmain.cpp" ^
  "$Root\src\avrt_proxy.cpp" ^
  "$Root\src\hook.cpp" ^
  "$Root\src\resolver.cpp" ^
  "$Root\src\pdc_mod.cpp" ^
  "$Root\src\menu_ui.cpp" ^
  "$BuildDir\avrt_dll.res" ^
  /Fo"$BuildDir\\" ^
  /Fe:"$BuildDir\avrt.dll" ^
  /link /DEF:"$Root\src\avrt.def" user32.lib shell32.lib
if errorlevel 1 exit /b 1
cl /nologo /O2 /EHsc /std:c++latest /W3 /MD /DUNICODE /D_UNICODE ^
  "$Root\test\smoke_test.cpp" ^
  /Fo"$BuildDir\\" ^
  /Fe:"$BuildDir\smoke_test.exe"
if errorlevel 1 exit /b 1
cl /nologo /O2 /EHsc /std:c++latest /W3 /MD /DUNICODE /D_UNICODE /I"$Root\src" ^
  "$Root\test\pdc_test.cpp" ^
  "$Root\src\hook.cpp" ^
  "$Root\src\resolver.cpp" ^
  "$Root\src\menu_ui.cpp" ^
  /Fo"$BuildDir\\" ^
  /Fe:"$BuildDir\pdc_test.exe" ^
  /link user32.lib shell32.lib
if errorlevel 1 exit /b 1
cl /nologo /O2 /EHsc /std:c++latest /W3 /MD /DUNICODE /D_UNICODE /I"$Root\src" ^
  "$Root\test\resolver_test.cpp" ^
  "$Root\src\resolver.cpp" ^
  /Fo"$BuildDir\\" ^
  /Fe:"$BuildDir\resolver_test.exe"
if errorlevel 1 exit /b 1
rc /nologo /fo "$BuildDir\installer.res" "$Root\installer\installer.rc"
if errorlevel 1 exit /b 1
cl /nologo /O2 /EHsc /std:c++latest /W3 /MD /DUNICODE /D_UNICODE ^
  "$Root\installer\installer.cpp" ^
  "$BuildDir\installer.res" ^
  /Fo"$BuildDir\\" ^
  /Fe:"$BuildDir\AZLB-Installer.exe" ^
  /link /SUBSYSTEM:WINDOWS user32.lib comctl32.lib shell32.lib ole32.lib advapi32.lib version.lib gdi32.lib
if errorlevel 1 exit /b 1
"@

$batPath = Join-Path $BuildDir "run_build.bat"
Set-Content -Path $batPath -Value $cmd -Encoding ASCII
cmd /c "`"$batPath`""
if ($LASTEXITCODE -ne 0) {
    throw "Build failed with exit code $LASTEXITCODE"
}

$ZipPath = Join-Path $BuildDir "AZLB-v0.3.0-win64.zip"
if (Test-Path $ZipPath) { Remove-Item $ZipPath -Force }
Compress-Archive -Path (Join-Path $BuildDir "AZLB-Installer.exe"), (Join-Path $BuildDir "avrt.dll") -DestinationPath $ZipPath -Force

Write-Host "Build succeeded:"
Write-Host "  $BuildDir\avrt.dll"
Write-Host "  $BuildDir\smoke_test.exe"
Write-Host "  $BuildDir\pdc_test.exe"
Write-Host "  $BuildDir\resolver_test.exe"
Write-Host "  $BuildDir\AZLB-Installer.exe"
Write-Host "  $ZipPath"
