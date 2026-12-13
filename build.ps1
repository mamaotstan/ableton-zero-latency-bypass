$ErrorActionPreference = "Stop"

$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
$BuildDir = Join-Path $Root "build"
New-Item -ItemType Directory -Force -Path $BuildDir | Out-Null

$vcvars = "C:\Program Files (x86)\Microsoft Visual Studio\2019\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
if (-not (Test-Path $vcvars)) {
    throw "vcvars64.bat not found at $vcvars"
}

$cmd = @"
call "$vcvars" >nul
if errorlevel 1 exit /b 1
cl /nologo /O2 /EHsc /std:c++latest /W3 /MT /LD /DUNICODE /D_UNICODE /I"$Root\src" ^
  "$Root\src\dllmain.cpp" ^
  "$Root\src\version_proxy.cpp" ^
  "$Root\src\hook.cpp" ^
  "$Root\src\pdc_mod.cpp" ^
  "$Root\src\menu_ui.cpp" ^
  /Fo"$BuildDir\\" ^
  /Fe:"$BuildDir\version.dll" ^
  /link /DEF:"$Root\src\version.def" user32.lib shell32.lib
if errorlevel 1 exit /b 1
cl /nologo /O2 /EHsc /std:c++latest /W3 /MT /DUNICODE /D_UNICODE ^
  "$Root\test\smoke_test.cpp" ^
  /Fo"$BuildDir\\" ^
  /Fe:"$BuildDir\smoke_test.exe"
if errorlevel 1 exit /b 1
rc /nologo /fo "$BuildDir\installer.res" "$Root\installer\installer.rc"
if errorlevel 1 exit /b 1
cl /nologo /O2 /EHsc /std:c++latest /W3 /MT /DUNICODE /D_UNICODE ^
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

Write-Host "Build succeeded:"
Write-Host "  $BuildDir\version.dll"
Write-Host "  $BuildDir\smoke_test.exe"
Write-Host "  $BuildDir\AZLB-Installer.exe"
