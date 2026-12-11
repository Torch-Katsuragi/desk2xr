param(
    [string]$Serial = "198.51.100.2:44333",
    [int]$DurationSec = 3,
    [double]$MinFps = 25.0,
    [int]$CenterX = [int]::MinValue,
    [int]$CenterY = [int]::MinValue
)

$ErrorActionPreference = "Stop"
$env:Path = "C:\Android\Sdk\platform-tools;" + $env:Path

adb connect $Serial | Out-Null

Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;
public static class CursorJitter {
    [DllImport("user32.dll")] public static extern bool GetCursorPos(out POINT lpPoint);
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int X, int Y);
    public struct POINT { public int X; public int Y; }
}
"@

$orig = New-Object CursorJitter+POINT
[void][CursorJitter]::GetCursorPos([ref]$orig)

$baseX = if ($CenterX -ne [int]::MinValue) { $CenterX } else { $orig.X }
$baseY = if ($CenterY -ne [int]::MinValue) { $CenterY } else { $orig.Y }

adb -s $Serial logcat -c

# Animate subtle cursor motion across target monitor for DurationSec so DWM emits live 60Hz frames
$sw = [System.Diagnostics.Stopwatch]::StartNew()
$step = 0
while ($sw.Elapsed.TotalSeconds -lt $DurationSec) {
    $dx = [int]([Math]::Round(24 * [Math]::Sin($step * 0.35)))
    $dy = [int]([Math]::Round(12 * [Math]::Cos($step * 0.35)))
    [void][CursorJitter]::SetCursorPos($baseX + $dx, $baseY + $dy)
    $step++
    Start-Sleep -Milliseconds 15
}
[void][CursorJitter]::SetCursorPos($orig.X, $orig.Y)

Write-Host "=== 1. KokageDesk Decoder Render Telemetry (logcat) ==="
$stats = adb -s $Serial logcat -d -s KokageDesk:I | Select-String -Pattern "STATS "
if ($stats) {
    $stats | ForEach-Object { Write-Host $_.Line }
} else {
    Write-Host "(No STATS lines recorded yet)"
}

Write-Host "=== 2. SurfaceFlinger --latency Hardware Presentation FPS ==="
$layersRaw = adb -s $Serial shell "dumpsys SurfaceFlinger --list"
$layers = $layersRaw | Where-Object {
    $_ -match '^SurfaceView\[com\.k_root\.kokage_desk/com\.k_root\.kokage_desk\.StreamWindowActivity\]\(BLAST\)' -and $_ -notmatch '\(Mirror\)'
}

if (-not $layers -or $layers.Count -eq 0) {
    Write-Error "No active StreamWindowActivity SurfaceFlinger layers found."
    exit 2
}

$allFps = @()
foreach ($layerLine in $layers) {
    $layer = $layerLine.Trim()
    $latRaw = adb -s $Serial shell "dumpsys SurfaceFlinger --latency '$layer'"
    $times = @()
    foreach ($row in $latRaw) {
        if ($row -match '^\s*(\d+)\s+(\d+)\s+(\d+)\s*$') {
            $t1 = [int64]$Matches[1]
            $t2 = [int64]$Matches[2]
            if ($t1 -gt 0 -and $t2 -gt 0 -and $t2 -lt 9223372036854775807) {
                $times += $t2
            }
        }
    }
    if ($times.Count -lt 2) {
        Write-Host ("Layer {0}: insufficient frames ({1})" -f $layer, $times.Count)
        $allFps += 0.0
        continue
    }
    $times = $times | Sort-Object
    $tLast = $times[-1]
    $cutoff = $tLast - ([int64]$DurationSec * 1000000000L)
    $recent = $times | Where-Object { $_ -ge $cutoff }
    if ($recent.Count -lt 2) {
        $recent = $times
    }
    $spanSec = ($recent[-1] - $recent[0]) / 1e9
    $fps = if ($spanSec -gt 0) { ($recent.Count - 1) / $spanSec } else { 0.0 }
    $maxGapMs = 0.0
    for ($i = 1; $i -lt $recent.Count; $i++) {
        $gapMs = ($recent[$i] - $recent[$i - 1]) / 1e6
        if ($gapMs -gt $maxGapMs) { $maxGapMs = $gapMs }
    }
    Write-Host ("Layer {0}: frames={1} | span={2:F2}s | presented={3:F1} FPS | max_gap={4:F1} ms" -f $layer, $recent.Count, $spanSec, $fps, $maxGapMs)
    $allFps += $fps
}

$minMeasured = ($allFps | Measure-Object -Minimum).Minimum
if ($minMeasured -lt $MinFps) {
    Write-Error ("FAIL: Minimum presented FPS on AURA was {0:F1} FPS (threshold {1:F1} FPS)" -f $minMeasured, $MinFps)
    exit 1
}
Write-Host ("PASS: All {0} spatial windows on AURA presented >= {1:F1} FPS (min={2:F1} FPS)" -f $allFps.Count, $MinFps, $minMeasured)
exit 0
