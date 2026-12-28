param(
    [string]$AbletonProgramDir = "C:\ProgramData\Ableton\Live 12 Suite\Program"
)

$ErrorActionPreference = "Stop"
$DstDll = Join-Path $AbletonProgramDir "avrt.dll"
$LegacyDll = Join-Path $AbletonProgramDir "version.dll"

$running = Get-Process | Where-Object { $_.ProcessName -like "Ableton Live*" }
if ($running) {
    throw "Ableton Live is currently running. Please close Ableton Live first, then re-run .\uninstall.ps1."
}

$removedAny = $false
foreach ($path in @($DstDll, $LegacyDll)) {
    if (Test-Path $path) {
        $bytes = [System.IO.File]::ReadAllBytes($path)
        $ascii = [System.Text.Encoding]::ASCII.GetString($bytes)
        if ($ascii -notmatch "AbletonZeroLatencyBypass") {
            if ($path -eq $DstDll) {
                throw "Refusing to delete $path because it does not appear to be AbletonZeroLatencyBypass."
            }
            continue
        }
        Remove-Item -Path $path -Force
        Write-Host "Uninstalled $path"
        $removedAny = $true
    }
}

if (-not $removedAny) {
    Write-Host "Nothing to uninstall (AZLB DLL not present in $AbletonProgramDir)."
}
