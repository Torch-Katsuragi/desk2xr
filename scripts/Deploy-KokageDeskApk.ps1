param(
    [string]$Serial = ""
)

$ErrorActionPreference = "Stop"
$env:Path = "C:\Android\Sdk\platform-tools;" + $env:Path

$RepoRoot = Split-Path -Parent $PSScriptRoot
$ApkPath = Join-Path $RepoRoot "android-xr\app\build\outputs\apk\debug\app-debug.apk"
if (-not (Test-Path $ApkPath)) {
    Write-Error "APK not found: $ApkPath"
    exit 1
}

if (-not [string]::IsNullOrWhiteSpace($Serial)) {
    try { adb connect $Serial 2>$null | Out-Null } catch {}
}

$devLines = adb devices | Select-Object -Skip 1 | Where-Object { $_ -match '\S+\s+device\b' }
$onlineSerials = @($devLines | ForEach-Object { ($_ -split '\s+')[0] })
if ($onlineSerials.Count -eq 0) {
    $mdnsOut = adb mdns services 2>$null
    foreach ($line in $mdnsOut) {
        if ($line -match '_adb-tls-connect\._tcp\s+(\d+\.\d+\.\d+\.\d+:\d+)') {
            $cand = $Matches[1]
            Write-Host "Connecting via mDNS wireless ADB: $cand"
            try { adb connect $cand 2>$null | Out-Null } catch {}
        }
    }
    $devLines = adb devices | Select-Object -Skip 1 | Where-Object { $_ -match '\S+\s+device\b' }
    $onlineSerials = @($devLines | ForEach-Object { ($_ -split '\s+')[0] })
}
if ($Serial -notin $onlineSerials) {
    $usbFirst = $onlineSerials | Where-Object { $_ -notmatch ':' -and $_ -notmatch '\._adb-' } | Select-Object -First 1
    if ($usbFirst) {
        $Serial = $usbFirst
        Write-Host "Auto-selected USB ADB device: $Serial"
    } elseif ($onlineSerials.Count -gt 0) {
        $Serial = $onlineSerials[0]
        Write-Host "Auto-selected online ADB device: $Serial"
    } else {
        Write-Error "No online ADB device found (checked $Serial and adb devices)"
        exit 1
    }
}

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
