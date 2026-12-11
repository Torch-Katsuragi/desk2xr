param(
    [string]$Serial = "198.51.100.2:44333"
)

$ErrorActionPreference = "Stop"
$env:Path = "C:\Android\Sdk\platform-tools;" + $env:Path

$RepoRoot = Split-Path -Parent $PSScriptRoot
$ApkPath = Join-Path $RepoRoot "android-xr\app\build\outputs\apk\debug\app-debug.apk"
if (-not (Test-Path $ApkPath)) {
    Write-Error "APK not found: $ApkPath"
    exit 1
}

adb connect $Serial | Out-Null

# Cleanly close open StreamWindowActivity tasks before replacing the package so Android XR Home Space does not retain stale snapshots
try {
    adb -s $Serial shell "am start -n com.k_root.kokage_desk/.LauncherActivity --ez close_all_streams true" 2>$null | Out-Null
    Start-Sleep -Milliseconds 600
} catch {
}

adb -s $Serial install -r $ApkPath
if ($LASTEXITCODE -ne 0) {
    Write-Error "adb install -r failed with exit code $LASTEXITCODE"
    exit $LASTEXITCODE
}

adb -s $Serial shell "am start -n com.k_root.kokage_desk/.LauncherActivity" | Out-Null
Write-Host "Deployed and launched Kokage Desk on $Serial"
