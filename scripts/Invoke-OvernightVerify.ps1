param(
    [string]$Serial = "",
    [string]$Pin = ""
)

$ErrorActionPreference = "Stop"
$env:Path = "C:\Android\Sdk\platform-tools;" + $env:Path

$root = Split-Path -Parent $PSScriptRoot
$hostExe = Join-Path $root "host-windows\build\kokage-desk-host.exe"
$startScript = Join-Path $PSScriptRoot "Start-KokageDeskHost.ps1"
$fpsScript = Join-Path $PSScriptRoot "Measure-AuraFps.ps1"
$inputScript = Join-Path $PSScriptRoot "Test-KokageInput.ps1"

if ([string]::IsNullOrWhiteSpace($Pin)) {
    $cfgPath = Join-Path $root "host-windows\build\host_config.json"
    if (Test-Path $cfgPath) {
        $cfg = Get-Content $cfgPath -Raw | ConvertFrom-Json
        $Pin = $cfg.pairing_pin
    }
    if ([string]::IsNullOrWhiteSpace($Pin)) {
        $Pin = "246810"
    }
}
if ([string]::IsNullOrWhiteSpace($Serial)) {
    $devLines = adb devices | Select-Object -Skip 1 | Where-Object { $_ -match '\S+\s+device\b' }
    if ($devLines) { $Serial = (($devLines | Select-Object -First 1) -split '\s+')[0] }
}
Write-Host "=== 1. Host Self-Test ==="
Stop-Process -Name "kokage-desk-host" -Force -ErrorAction SilentlyContinue
Start-Sleep -Milliseconds 300
& $hostExe --self-test
if ($LASTEXITCODE -ne 0) { throw "Self-test failed ($LASTEXITCODE)" }

Write-Host "=== 2. Start Host & Verify Headless Dark-Room State ==="
$startTime = Get-Date
& $startScript -Pin $Pin
$hostProc = Get-Process kokage-desk-host -ErrorAction Stop
$hostPid = $hostProc.Id

$pair = Invoke-RestMethod -Uri "http://127.0.0.1:49152/api/pair" -Method Post -ContentType "application/json" -Body "{`"pin`":`"$Pin`"}"
$headers = @{ "Authorization" = "Bearer $($pair.token)" }
$st = Invoke-RestMethod -Uri "http://127.0.0.1:49152/api/display/state" -Headers $headers
Write-Host "DISPLAY_STATE=$($st | ConvertTo-Json -Compress)"
if ($st.physical_active_count -ne 0 -or $st.virtual_count -ne 1) {
    throw "Unexpected headless display state: $($st | ConvertTo-Json -Compress)"
}

Write-Host "=== 3. Live XREAL AURA H.264 & HEVC Verification ==="
adb connect $Serial | Out-Null

function Open-AllFromLauncher([bool]$useHevc) {
    adb -s $Serial shell am force-stop com.k_root.kokage_desk | Out-Null
    Start-Sleep -Seconds 1
    adb -s $Serial shell am start -n com.k_root.kokage_desk/.LauncherActivity | Out-Null
    $xml = ""
    for ($i = 0; $i -lt 10; $i++) {
        Start-Sleep -Seconds 1
        adb -s $Serial shell uiautomator dump /sdcard/ui.xml | Out-Null
        $xml = adb -s $Serial shell cat /sdcard/ui.xml
        if ($xml -match '接続中 \(') { break }
    }
    if ($xml -notmatch '接続中 \(') { throw "LauncherActivity did not finish connecting within 10s" }
    if ($useHevc -and ($xml -match 'text="コーデック: H264"[^>]*bounds="\[(\d+),(\d+)\]\[(\d+),(\d+)\]"')) {
        $cx2 = [int](([int]$Matches[1] + [int]$Matches[3]) / 2)
        $cy2 = [int](([int]$Matches[2] + [int]$Matches[4]) / 2)
        adb -s $Serial shell input tap $cx2 $cy2
        Start-Sleep -Milliseconds 400
    }
    if ($xml -match 'text="全モニターを一括展開"[^>]*bounds="\[(\d+),(\d+)\]\[(\d+),(\d+)\]"') {
        $cx = [int](([int]$Matches[1] + [int]$Matches[3]) / 2)
        $cy = [int](([int]$Matches[2] + [int]$Matches[4]) / 2)
        adb -s $Serial shell input tap $cx $cy
    } else {
        throw "Could not find bulk open button"
    }
    Start-Sleep -Seconds 3.5
}

Write-Host "--- H.264 ---"
Open-AllFromLauncher $false
& $fpsScript -Serial $Serial -DurationSec 4 -MinFps 40
if ($LASTEXITCODE -ne 0) { throw "H264 FPS check failed" }

Write-Host "--- HEVC ---"
Open-AllFromLauncher $true
& $fpsScript -Serial $Serial -DurationSec 4 -MinFps 40
if ($LASTEXITCODE -ne 0) { throw "HEVC FPS check failed" }

adb -s $Serial shell am force-stop com.k_root.kokage_desk | Out-Null

Write-Host "=== 4. Input, IME, Held-Key & Clipboard Verification ==="
& $inputScript -Pin $Pin
if ($LASTEXITCODE -ne 0) { throw "Test-KokageInput.ps1 failed" }

Write-Host "=== 5. Health Audit ==="
Start-Sleep -Seconds 1
$alive = Get-Process -Id $hostPid -ErrorAction SilentlyContinue
if (-not $alive) { throw "kokage-desk-host (PID $hostPid) died during verification!" }
Write-Host "HOST_ALIVE=True PID=$hostPid"

$fw2 = @(Get-NetTCPConnection -LocalPort 49152 -State FinWait2 -ErrorAction SilentlyContinue).Count
Write-Host "FIN_WAIT_2=$fw2"
if ($fw2 -ne 0) { throw "Leaked FIN_WAIT_2 sockets detected ($fw2)" }

$crashes = @(Get-WinEvent -FilterHashtable @{ LogName = 'Application'; Id = 1000; StartTime = $startTime } -ErrorAction SilentlyContinue |
    Where-Object { $_.Message -match 'kokage-desk-host\.exe' })
Write-Host "NEW_WER_CRASHES=$($crashes.Count)"
if ($crashes.Count -ne 0) { throw "WER crash detected during overnight verify!" }

Write-Host "OVERNIGHT_VERIFY_ALL_PASS"
