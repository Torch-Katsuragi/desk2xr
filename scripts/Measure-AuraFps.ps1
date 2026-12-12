param(
    [string]$Serial = "",
    [int]$DurationSec = 3,
    [double]$MinFps = 25.0,
    [int]$CenterX = [int]::MinValue,
    [int]$CenterY = [int]::MinValue
)

$ErrorActionPreference = "Stop"
$env:Path = "C:\Android\Sdk\platform-tools;" + $env:Path

if ([string]::IsNullOrWhiteSpace($Serial)) {
    $devLines = adb devices | Select-Object -Skip 1 | Where-Object { $_ -match '\S+\s+device\b' }
    if (-not $devLines) { throw "No ADB device connected" }
    $Serial = (($devLines | Select-Object -First 1) -split '\s+')[0]
}
if ($Serial -match '^\d+\.\d+\.\d+\.\d+:\d+$') {
    adb connect $Serial | Out-Null
}

# Launch an Interactive Session-1 WinForms animator across ALL active screens so DWM emits genuine 60Hz updates
# simultaneously on every physical and virtual monitor without hijacking the user's cursor.
$stimScript = Join-Path $env:TEMP "kokage_fps_stimulus.ps1"
$readyFile = Join-Path $env:TEMP "kokage_fps_ready.flag"
Remove-Item $readyFile -Force -ErrorAction SilentlyContinue
$runMs = ($DurationSec + 3) * 1000
@"
Add-Type -AssemblyName System.Windows.Forms
Add-Type -AssemblyName System.Drawing
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
using System.Windows.Forms;
public static class KokageWin32 {
    [DllImport("kernel32.dll")] public static extern IntPtr GetConsoleWindow();
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr hWnd, int nCmdShow);
    [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
}
public class KokageNoActivateForm : Form {
    protected override bool ShowWithoutActivation { get { return true; } }
}
'@ -ReferencedAssemblies ([System.Windows.Forms.Form].Assembly.Location, [System.Drawing.Point].Assembly.Location)
[KokageWin32]::SetProcessDPIAware() | Out-Null
`$con = [KokageWin32]::GetConsoleWindow()
if (`$con -ne [IntPtr]::Zero) { [KokageWin32]::ShowWindow(`$con, 0) | Out-Null }

`$forms = @()
`$phase = 0
foreach (`$scr in [System.Windows.Forms.Screen]::AllScreens) {
    `$f = New-Object KokageNoActivateForm
    `$f.FormBorderStyle = 'None'
    `$f.ShowInTaskbar = `$false
    `$f.TopMost = `$true
    `$f.StartPosition = 'Manual'
    `$f.Location = New-Object System.Drawing.Point((`$scr.Bounds.Left + 80), (`$scr.Bounds.Top + 80))
    `$f.Size = New-Object System.Drawing.Size(260, 100)
    `$f.BackColor = [System.Drawing.Color]::FromArgb(15, 23, 42)
    `$prop = `$f.GetType().GetProperty('DoubleBuffered', [System.Reflection.BindingFlags]'NonPublic,Instance')
    `$prop.SetValue(`$f, `$true, `$null)
    `$f.Add_Paint({
        param(`$sender, `$e)
        `$x = (`$script:phase * 13) % 210
        `$brush = New-Object System.Drawing.SolidBrush([System.Drawing.Color]::FromArgb(56, 189, 248))
        `$e.Graphics.FillRectangle(`$brush, `$x, 16, 42, 68)
        `$brush.Dispose()
    })
    `$f.Show()
    `$forms += `$f
}
Set-Content -Path '$readyFile' -Value 'READY' -Encoding ASCII
`$sw = [System.Diagnostics.Stopwatch]::StartNew()
`$timer = New-Object System.Windows.Forms.Timer
`$timer.Interval = 15
`$timer.Add_Tick({
    `$script:phase++
    foreach (`$f in `$forms) { `$f.Invalidate(); `$f.Update() }
    if (`$sw.ElapsedMilliseconds -ge $runMs) {
        `$timer.Stop()
        foreach (`$f in `$forms) { `$f.Close() }
        [System.Windows.Forms.Application]::ExitThread()
    }
})
`$timer.Start()
[System.Windows.Forms.Application]::Run()
"@ | Set-Content -Path $stimScript -Encoding UTF8

$taskName = "KokageFpsStimulus"
$principal = New-ScheduledTaskPrincipal -UserId ([Security.Principal.WindowsIdentity]::GetCurrent().Name) -LogonType Interactive
$action = New-ScheduledTaskAction -Execute "powershell.exe" -Argument "-NoProfile -ExecutionPolicy Bypass -File `"$stimScript`""
Register-ScheduledTask -TaskName $taskName -Action $action -Principal $principal -Force | Out-Null
Start-ScheduledTask -TaskName $taskName

$waitStart = [System.Diagnostics.Stopwatch]::StartNew()
while (-not (Test-Path $readyFile) -and $waitStart.ElapsedMilliseconds -lt 5000) {
    Start-Sleep -Milliseconds 100
}
if (-not (Test-Path $readyFile)) {
    Unregister-ScheduledTask -TaskName $taskName -Confirm:$false -ErrorAction SilentlyContinue
    throw "KokageFpsStimulus failed to signal READY within 5s"
}
adb -s $Serial logcat -c
Start-Sleep -Seconds $DurationSec
Unregister-ScheduledTask -TaskName $taskName -Confirm:$false -ErrorAction SilentlyContinue
Remove-Item $stimScript, $readyFile -Force -ErrorAction SilentlyContinue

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
