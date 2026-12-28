param(
    [string]$AbletonProgramDir = "C:\ProgramData\Ableton\Live 12 Suite\Program"
)

$ErrorActionPreference = "Stop"
$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
$SrcDll = Join-Path $Root "build\avrt.dll"
$DstDll = Join-Path $AbletonProgramDir "avrt.dll"
$LegacyDll = Join-Path $AbletonProgramDir "version.dll"

if (-not (Test-Path $SrcDll)) {
    throw "Built DLL not found at $SrcDll. Run .\build.ps1 first."
}
if (-not (Test-Path $AbletonProgramDir)) {
    throw "Ableton Program directory not found at $AbletonProgramDir"
}

$running = Get-Process | Where-Object { $_.ProcessName -like "Ableton Live*" }
if ($running) {
    throw "Ableton Live is currently running. Please close Ableton Live first, then re-run .\install.ps1."
}

if (Test-Path $DstDll) {
    $bytes = [System.IO.File]::ReadAllBytes($DstDll)
    $ascii = [System.Text.Encoding]::ASCII.GetString($bytes)
    if ($ascii -notmatch "AbletonZeroLatencyBypass") {
        throw "Refusing to overwrite existing non-AZLB $DstDll. Remove or back it up manually first."
    }
}

Copy-Item -Path $SrcDll -Destination $DstDll -Force
Write-Host "Installed $DstDll"

if (Test-Path $LegacyDll) {
    $bytes = [System.IO.File]::ReadAllBytes($LegacyDll)
    $ascii = [System.Text.Encoding]::ASCII.GetString($bytes)
    if ($ascii -match "AbletonZeroLatencyBypass") {
        Remove-Item -Path $LegacyDll -Force
        Write-Host "Removed legacy AZLB $LegacyDll"
    }
}
