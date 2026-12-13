param(
    [string]$AbletonProgramDir = "C:\ProgramData\Ableton\Live 12 Suite\Program"
)

$ErrorActionPreference = "Stop"
$DstDll = Join-Path $AbletonProgramDir "version.dll"

$running = Get-Process | Where-Object { $_.ProcessName -like "Ableton Live*" }
if ($running) {
    throw "Ableton Live is currently running. Please close Ableton Live first, then re-run .\uninstall.ps1."
}

if (Test-Path $DstDll) {
    $bytes = [System.IO.File]::ReadAllBytes($DstDll)
    $ascii = [System.Text.Encoding]::ASCII.GetString($bytes)
    if ($ascii -notmatch "AbletonZeroLatencyBypass") {
        throw "Refusing to delete $DstDll because it does not appear to be AbletonZeroLatencyBypass."
    }
    Remove-Item -Path $DstDll -Force
    Write-Host "Uninstalled $DstDll"
} else {
    Write-Host "Nothing to uninstall ($DstDll not present)."
}
