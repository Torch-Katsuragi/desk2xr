param(
    [string]$Serial = "",
    [switch]$Release,
    [switch]$SkipLaunch,
    [string]$ApkPath = ""
)

$ErrorActionPreference = "Stop"

$SdkToolCandidates = @()
if (-not [string]::IsNullOrWhiteSpace($env:LOCALAPPDATA)) {
    $SdkToolCandidates += (Join-Path $env:LOCALAPPDATA "Android\Sdk\platform-tools")
}
if (-not [string]::IsNullOrWhiteSpace($env:ANDROID_HOME)) {
    $SdkToolCandidates += (Join-Path $env:ANDROID_HOME "platform-tools")
}
$SdkToolCandidates += "C:\Android\Sdk\platform-tools"
foreach ($candDir in $SdkToolCandidates) {
    if ((Test-Path $candDir) -and ($env:Path -notlike "*$candDir*")) {
        $env:Path = "$candDir;" + $env:Path
    }
}

$RepoRoot = Split-Path -Parent $PSScriptRoot
if ([string]::IsNullOrWhiteSpace($ApkPath)) {
    if ($Release) {
        $ApkPath = Join-Path $RepoRoot "android-xr\app\build\outputs\apk\release\app-release.apk"
    } else {
        $ApkPath = Join-Path $RepoRoot "android-xr\app\build\outputs\apk\debug\app-debug.apk"
    }
}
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

# Gracefully stop Desk2XR and release all hardware MediaCodec instances before install
# to avoid Qualcomm Codec2/V4L2 zombie poll threads after force-stop during installPackageLI.
$deskPid = ""
try { $deskPid = ((adb -s $Serial shell pidof com.k_root.desk2xr 2>$null) -join "").Trim() } catch {}
if (-not [string]::IsNullOrWhiteSpace($deskPid)) {
    Write-Host "Stopping running Desk2XR (pid=$deskPid) gracefully to release MediaCodec..."
    $bcastOk = $false
    try {
        $bcastOut = (adb -s $Serial shell "am broadcast -a com.k_root.desk2xr.action.TEST_CONTROL -n com.k_root.desk2xr/.Desk2XRTestReceiver --ez graceful_shutdown true" 2>$null) -join "`n"
        if ($LASTEXITCODE -eq 0 -and $bcastOut -match 'Broadcast completed') {
            $bcastOk = $true
        }
    } catch {}
    if (-not $bcastOk) {
        try {
            adb -s $Serial shell "am start -n com.k_root.desk2xr/.LauncherActivity --ez close_all_streams true" 2>$null | Out-Null
        } catch {}
    }

    $deadline = (Get-Date).AddMilliseconds(2500)
    $codecFreeSince = $null
    while ((Get-Date) -lt $deadline) {
        Start-Sleep -Milliseconds 250
        $curPid = ""
        try { $curPid = ((adb -s $Serial shell pidof com.k_root.desk2xr 2>$null) -join "").Trim() } catch {}
        if ([string]::IsNullOrWhiteSpace($curPid)) {
            Write-Host "Desk2XR exited cleanly before install."
            break
        }
        $rmText = ""
        try { $rmText = (adb -s $Serial shell dumpsys media.resource_manager 2>$null) -join "`n" } catch {}
        $hasVideoCodec = $false
        $inTargetPid = $false
        foreach ($ln in ($rmText -split "`r?`n")) {
            if ($ln -match '^\s*Pid:\s*(\d+)\s*$') {
                $inTargetPid = ($Matches[1] -eq $curPid)
            } elseif ($inTargetPid -and $ln -match 'video-codec') {
                $hasVideoCodec = $true
                break
            }
        }
        if (-not $hasVideoCodec) {
            if ($null -eq $codecFreeSince) {
                $codecFreeSince = Get-Date
            } elseif (((Get-Date) - $codecFreeSince).TotalMilliseconds -ge 1500) {
                Write-Host "No active video codecs held by Desk2XR (pid=$curPid)."
                break
            }
        } else {
            $codecFreeSince = $null
        }
    }
}

# Check for spinning Qualcomm V4L2 poll threads in media.hwcodec while Desk2XR is stopped.
try {
    $codecThreads = adb -s $Serial shell 'p=$(pidof media.hwcodec); [ -n "$p" ] && ps -T -p "$p" -o TID,%CPU,TIME,CMD' 2>$null
    $zombies = @($codecThreads | Where-Object { $_ -match 'vPlv4l' })
    if ($zombies.Count -gt 0) {
        Write-Warning "Detected active/spinning V4L2 poll thread(s) in media.hwcodec:"
        foreach ($z in $zombies) { Write-Warning "  $z" }
        Write-Warning "If device is hot or idle, reboot the device to clear zombie codec threads."
    }
} catch {}

adb -s $Serial install -r $ApkPath
if ($LASTEXITCODE -ne 0) {
    Write-Error "adb install -r failed with exit code $LASTEXITCODE"
    exit $LASTEXITCODE
}

adb -s $Serial shell cmd package compile -m verify -f com.k_root.desk2xr
if ($LASTEXITCODE -ne 0) {
    Write-Warning "ART verify compile returned exit code $LASTEXITCODE"
}

if (-not $SkipLaunch) {
    adb -s $Serial shell "am start -n com.k_root.desk2xr/.LauncherActivity" | Out-Null
    Write-Host "Deployed and launched Desk2XR on $Serial ($ApkPath)"
} else {
    Write-Host "Deployed Desk2XR on $Serial ($ApkPath, launch skipped)"
}
