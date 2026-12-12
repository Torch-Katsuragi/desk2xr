param(
    [string]$HostIp = "127.0.0.1",
    [int]$Port = 49152,
    [string]$Pin = "246810"
)

$ErrorActionPreference = "Stop"

$pair = Invoke-RestMethod -Uri "http://${HostIp}:${Port}/api/pair" -Method Post -ContentType "application/json" -Body "{`"pin`":`"$Pin`"}"
$token = $pair.token
$hdr = @{ "Authorization" = "Bearer $token" }
$initDisp = Invoke-RestMethod -Uri "http://${HostIp}:${Port}/api/display/state" -Headers $hdr
$enabledTempVirtual = $false
if ([int]$initDisp.virtual_count -eq 0) {
    $null = Invoke-RestMethod -Uri "http://${HostIp}:${Port}/api/display/virtual_count" -Method Post -Headers $hdr -ContentType "application/json" -Body '{"count":1}'
    $enabledTempVirtual = $true
    Start-Sleep -Milliseconds 500
}

try {
$srcs = Invoke-RestMethod -Uri "http://${HostIp}:${Port}/api/sources" -Headers $hdr
$mon = $srcs.monitors | Where-Object { $_.id -eq "VIRTUAL1" } | Select-Object -First 1
if (-not $mon) { $mon = $srcs.monitors | Select-Object -First 1 }
if (-not $mon) { throw "No monitor found in /api/sources" }

$monW = [math]::Max(1, [int]$mon.width)
$monH = [math]::Max(1, [int]$mon.height)
$normX = [single](([double]($mon.x + 300) - $mon.x) / ($monW - 1))
$normY = [single](([double]($mon.y + 240) - $mon.y) / ($monH - 1))

$recvScript = Join-Path $env:TEMP "desk2xr_input_recv.ps1"
$readyFile = Join-Path $env:TEMP "desk2xr_input_recv.ready"
$resultFile = Join-Path $env:TEMP "desk2xr_input_recv.result"
Remove-Item $readyFile, $resultFile -Force -ErrorAction SilentlyContinue

@"
Add-Type -AssemblyName System.Windows.Forms,System.Drawing
Add-Type -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Windows.Forms;
public static class Desk2XRKeyState {
    [DllImport("kernel32.dll")] public static extern IntPtr GetConsoleWindow();
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr hWnd, int nCmdShow);
    [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
    [DllImport("user32.dll")] public static extern short GetAsyncKeyState(int vKey);
    [DllImport("user32.dll")] public static extern IntPtr WindowFromPoint(System.Drawing.Point pt);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetWindowText(IntPtr h, System.Text.StringBuilder sb, int max);
}
public class Desk2XRTouchProbeBox : TextBox {
    public int TouchDownCount = 0;
    public int TouchUpdateCount = 0;
    public int TouchUpCount = 0;
    public int MaxContacts = 0;
    private readonly HashSet<int> _activePtrs = new HashSet<int>();
    protected override void WndProc(ref Message m) {
        const int WM_POINTERUPDATE = 0x0245;
        const int WM_POINTERDOWN   = 0x0246;
        const int WM_POINTERUP     = 0x0247;
        if (m.Msg == WM_POINTERDOWN) {
            int pid = (int)(m.WParam.ToInt64() & 0xFFFF);
            _activePtrs.Add(pid);
            if (_activePtrs.Count > MaxContacts) MaxContacts = _activePtrs.Count;
            TouchDownCount++;
        } else if (m.Msg == WM_POINTERUPDATE) {
            TouchUpdateCount++;
        } else if (m.Msg == WM_POINTERUP) {
            int pid = (int)(m.WParam.ToInt64() & 0xFFFF);
            _activePtrs.Remove(pid);
            TouchUpCount++;
        }
        base.WndProc(ref m);
    }
}
'@ -ReferencedAssemblies ([System.Windows.Forms.Form].Assembly.Location, [System.Drawing.Point].Assembly.Location)
[Desk2XRKeyState]::SetProcessDPIAware() | Out-Null
`$con = [Desk2XRKeyState]::GetConsoleWindow()
if (`$con -ne [IntPtr]::Zero) { [Desk2XRKeyState]::ShowWindow(`$con, 0) | Out-Null }
`$leftCnt = 0
`$rightCnt = 0
`$wheelSum = 0

`$f = New-Object System.Windows.Forms.Form
`$f.Text = "Desk2XRInputTarget"
`$f.StartPosition = "Manual"
`$f.Location = New-Object System.Drawing.Point(([int]$($mon.x) + 100), ([int]$($mon.y) + 100))
`$f.Size = New-Object System.Drawing.Size(500, 340)
`$f.TopMost = `$true

`$tb = New-Object Desk2XRTouchProbeBox
`$tb.Multiline = `$true
`$tb.Dock = [System.Windows.Forms.DockStyle]::Fill
`$tb.ContextMenuStrip = New-Object System.Windows.Forms.ContextMenuStrip
`$tb.Add_MouseDown({
    param(`$s, `$e)
    if (`$e.Button -eq [System.Windows.Forms.MouseButtons]::Left) { `$script:leftCnt++ }
    elseif (`$e.Button -eq [System.Windows.Forms.MouseButtons]::Right) { `$script:rightCnt++ }
})
`$tb.Add_MouseWheel({
    param(`$s, `$e)
    `$script:wheelSum += `$e.Delta
})
`$f.Controls.Add(`$tb)
`$f.Add_Shown({
    `$f.Activate()
    `$tb.Focus() | Out-Null
    Set-Content -Path '$readyFile' -Value 'READY' -Encoding ASCII
})

`$sw = [System.Diagnostics.Stopwatch]::StartNew()
`$t = New-Object System.Windows.Forms.Timer
`$t.Interval = 50
`$t.Add_Tick({
    if (`$sw.ElapsedMilliseconds -ge 7000) {
        `$t.Stop()
        `$shiftDown = (([Desk2XRKeyState]::GetAsyncKeyState(0x10) -band 0x8000) -ne 0)
        `$pt = [System.Windows.Forms.Cursor]::Position
        `$hwAt = [Desk2XRKeyState]::WindowFromPoint(`$pt)
        `$fgHw = [Desk2XRKeyState]::GetForegroundWindow()
        `$sb1 = New-Object System.Text.StringBuilder 128; [Desk2XRKeyState]::GetWindowText(`$hwAt, `$sb1, 128) | Out-Null
        `$sb2 = New-Object System.Text.StringBuilder 128; [Desk2XRKeyState]::GetWindowText(`$fgHw, `$sb2, 128) | Out-Null
        @{
            left = `$script:leftCnt
            right = `$script:rightCnt
            wheel = `$script:wheelSum
            touchDown = `$tb.TouchDownCount
            touchMove = `$tb.TouchUpdateCount
            touchUp = `$tb.TouchUpCount
            maxContacts = `$tb.MaxContacts
            text = `$tb.Text
            shiftStuck = `$shiftDown
            cursor = `$pt.ToString()
            bounds = `$f.Bounds.ToString()
            focused = `$tb.Focused
            atPt = "`$hwAt (`$(`$sb1.ToString())) tb=`$(`$tb.Handle) f=`$(`$f.Handle)"
            fg = "`$fgHw (`$(`$sb2.ToString()))"
        } | ConvertTo-Json -Compress | Set-Content -Path '$resultFile' -Encoding UTF8
        `$f.Close()
        [System.Windows.Forms.Application]::ExitThread()
    }
})
`$t.Start()
[System.Windows.Forms.Application]::Run(`$f)
"@ | Set-Content -Path $recvScript -Encoding UTF8

$taskName = "Desk2XRInputRecvTest"
$principal = New-ScheduledTaskPrincipal -UserId ([Security.Principal.WindowsIdentity]::GetCurrent().Name) -LogonType Interactive
$action = New-ScheduledTaskAction -Execute "powershell.exe" -Argument "-NoProfile -ExecutionPolicy Bypass -File `"$recvScript`""
Register-ScheduledTask -TaskName $taskName -Action $action -Principal $principal -Force | Out-Null
Start-ScheduledTask -TaskName $taskName

$w0 = [System.Diagnostics.Stopwatch]::StartNew()
while (-not (Test-Path $readyFile) -and $w0.ElapsedMilliseconds -lt 6000) { Start-Sleep -Milliseconds 100 }
if (-not (Test-Path $readyFile)) {
    Unregister-ScheduledTask -TaskName $taskName -Confirm:$false -ErrorAction SilentlyContinue
    throw "Input receiver window failed to signal READY"
}
Start-Sleep -Milliseconds 250

function Send-Kdi([System.IO.Stream]$st, [uint16]$cmd, [int16]$btn, [single]$nx, [single]$ny) {
    $buf = New-Object byte[] 16
    [BitConverter]::GetBytes([uint32]0x4B444931).CopyTo($buf, 0)
    [BitConverter]::GetBytes($cmd).CopyTo($buf, 4)
    [BitConverter]::GetBytes($btn).CopyTo($buf, 6)
    [BitConverter]::GetBytes($nx).CopyTo($buf, 8)
    [BitConverter]::GetBytes($ny).CopyTo($buf, 12)
    $st.Write($buf, 0, 16)
    $st.Flush()
}

$tcp = New-Object System.Net.Sockets.TcpClient($HostIp, $Port)
$tcp.NoDelay = $true
$stream = $tcp.GetStream()
$encTok = [Uri]::EscapeDataString($token)
$reqBytes = [Text.Encoding]::ASCII.GetBytes("GET /stream?type=monitor&id=$($mon.id)&fps=60&bitrate=20000000&codec=h264&token=$encTok HTTP/1.1`r`nHost: ${HostIp}:${Port}`r`n`r`n")
$stream.Write($reqBytes, 0, $reqBytes.Length)
$stream.Flush()

$hdrBytes = New-Object System.Collections.Generic.List[byte]
while ($hdrBytes.Count -lt 2048) {
    $b = $stream.ReadByte()
    if ($b -lt 0) { break }
    $hdrBytes.Add([byte]$b)
    $n = $hdrBytes.Count
    if ($n -ge 4 -and $hdrBytes[$n-4] -eq 13 -and $hdrBytes[$n-3] -eq 10 -and $hdrBytes[$n-2] -eq 13 -and $hdrBytes[$n-1] -eq 10) { break }
}
$hdrStr = [Text.Encoding]::ASCII.GetString($hdrBytes.ToArray())
if ($hdrStr -notmatch "200 OK") { $tcp.Close(); throw "Stream handshake failed: $hdrStr" }

# 1. Left click, Right click, Wheel +120
Send-Kdi $stream 3 1 $normX $normY
Start-Sleep -Milliseconds 40
Send-Kdi $stream 4 1 $normX $normY
Start-Sleep -Milliseconds 40
Send-Kdi $stream 3 2 $normX $normY
Start-Sleep -Milliseconds 40
Send-Kdi $stream 4 2 $normX $normY
Start-Sleep -Milliseconds 40
Send-Kdi $stream 5 120 $normX $normY
Start-Sleep -Milliseconds 60

# 2. Shift+A -> Backspace -> B -> Unicode "こかげ"
Send-Kdi $stream 7 ([int16](0xA0 -bor 0x0100)) 0 0
Send-Kdi $stream 7 ([int16](0x41 -bor 0x0100)) 0 0
Send-Kdi $stream 7 ([int16]0x41) 0 0
Send-Kdi $stream 7 ([int16]0xA0) 0 0
Start-Sleep -Milliseconds 30
Send-Kdi $stream 7 ([int16](0x08 -bor 0x0100)) 0 0
Send-Kdi $stream 7 ([int16]0x08) 0 0
Send-Kdi $stream 7 ([int16](0x42 -bor 0x0100)) 0 0
Send-Kdi $stream 7 ([int16]0x42) 0 0
Start-Sleep -Milliseconds 30
foreach ($ch in @([char]0x3053, [char]0x304B, [char]0x3052)) {
    Send-Kdi $stream 8 ([int16][uint16]$ch) 0 0
    Start-Sleep -Milliseconds 25
}

# 2.5. Multi-touch PT_TOUCH 2-finger pinch/drag check (WM_POINTERDOWN/UPDATE/UP)
$normX2 = [single](([double]($mon.x + 380) - $mon.x) / ($monW - 1))
$normY2 = [single](([double]($mon.y + 280) - $mon.y) / ($monH - 1))
Send-Kdi $stream 10 ([int16](0 -bor 0x0100)) $normX $normY
Start-Sleep -Milliseconds 30
Send-Kdi $stream 10 ([int16](1 -bor 0x0100)) $normX2 $normY2
Start-Sleep -Milliseconds 30
Send-Kdi $stream 11 ([int16]0) ([single]($normX + 0.01)) ([single]($normY + 0.01))
Send-Kdi $stream 11 ([int16](1 -bor 0x0100)) ([single]($normX2 + 0.01)) ([single]($normY2 + 0.01))
Start-Sleep -Milliseconds 30
Send-Kdi $stream 12 ([int16](1 -bor 0x0100)) ([single]($normX2 + 0.01)) ([single]($normY2 + 0.01))
Start-Sleep -Milliseconds 30
Send-Kdi $stream 12 ([int16](0 -bor 0x0100)) ([single]($normX + 0.01)) ([single]($normY + 0.01))
Start-Sleep -Milliseconds 30

# 3. Hold LSHIFT and disconnect abruptly to verify HeldKeysTracker auto-release
Send-Kdi $stream 7 ([int16](0xA0 -bor 0x0100)) 0 0
Start-Sleep -Milliseconds 60
$tcp.Close()

$w1 = [System.Diagnostics.Stopwatch]::StartNew()
while (-not (Test-Path $resultFile) -and $w1.ElapsedMilliseconds -lt 7000) { Start-Sleep -Milliseconds 100 }
Unregister-ScheduledTask -TaskName $taskName -Confirm:$false -ErrorAction SilentlyContinue
if (-not (Test-Path $resultFile)) {
    Remove-Item $recvScript, $readyFile -Force -ErrorAction SilentlyContinue
    throw "Input receiver did not write result file"
}

$res = Get-Content $resultFile -Raw -Encoding UTF8 | ConvertFrom-Json
Remove-Item $recvScript, $readyFile, $resultFile -Force -ErrorAction SilentlyContinue
Write-Host ("INPUT_RESULT: left=" + $res.left + " right=" + $res.right + " wheel=" + $res.wheel + " touchDown=" + $res.touchDown + " touchMove=" + $res.touchMove + " touchUp=" + $res.touchUp + " maxContacts=" + $res.maxContacts + " shiftStuck=" + $res.shiftStuck + " cursor=" + $res.cursor + " bounds=" + $res.bounds + " focused=" + $res.focused + " atPt=" + $res.atPt + " fg=" + $res.fg + " text=" + $res.text)

if ($res.left -lt 1 -or $res.right -lt 1 -or $res.wheel -lt 120 -or $res.touchDown -lt 2 -or $res.touchMove -lt 2 -or $res.touchUp -lt 2 -or $res.maxContacts -lt 2 -or $res.shiftStuck -or ($res.text -notmatch "B") -or ($res.text.Length -lt 4)) {
    throw "Input verification failed!"
}

# 4. Bidirectional clipboard UTF-8 round-trip check
$clipSample = "こかげClipboard`nLine2 `"quote`""
$clipHeaders = @{ "Authorization" = "Bearer $token" }
$postBytes = [Text.Encoding]::UTF8.GetBytes($clipSample)
$postResp = Invoke-RestMethod -Uri "http://${HostIp}:${Port}/api/clipboard?paste=0" -Method Post -Headers $clipHeaders -ContentType "text/plain; charset=utf-8" -Body $postBytes
if (-not $postResp.ok) { throw "Clipboard POST failed" }
$getBytes = (Invoke-WebRequest -Uri "http://${HostIp}:${Port}/api/clipboard" -Headers $clipHeaders -UseBasicParsing).Content
$gotClip = if ($getBytes -is [byte[]]) { [Text.Encoding]::UTF8.GetString($getBytes) } else { [string]$getBytes }
if ($gotClip -ne $clipSample) {
    throw "Clipboard round-trip mismatch! expected=[$clipSample] got=[$gotClip]"
}
Write-Host "CLIPBOARD_ROUNDTRIP_PASS"
Write-Host "INPUT_TEST_PASS"
} finally {
    if ($enabledTempVirtual) {
        $null = Invoke-RestMethod -Uri "http://${HostIp}:${Port}/api/display/virtual_count" -Method Post -Headers $hdr -ContentType "application/json" -Body '{"count":0}'
    }
}
