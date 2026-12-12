param(
    [string]$HostIp = "127.0.0.1",
    [int]$Port = 49152,
    [string]$Pin = "246810"
)

$ErrorActionPreference = "Stop"

$info = Invoke-RestMethod -Uri "http://${HostIp}:${Port}/api/info" -Method Get
Write-Host ("API_INFO=" + ($info | ConvertTo-Json -Compress))
if (-not $info.usb_wired) {
    throw "Expected usb_wired=true on ${HostIp}:${Port}, got $($info.usb_wired)"
}

$pair = Invoke-RestMethod -Uri "http://${HostIp}:${Port}/api/pair" -Method Post -ContentType "application/json" -Body "{`"pin`":`"$Pin`"}"
$token = $pair.token
$hdr = @{ "Authorization" = "Bearer $token" }

$repoRoot = Split-Path -Parent $PSScriptRoot
$logPath = Join-Path $repoRoot "host-windows\build\host.log"
$logStart = (Get-Content $logPath | Measure-Object -Line).Lines

$initDisp = Invoke-RestMethod -Uri "http://${HostIp}:${Port}/api/display/state" -Headers $hdr
$restoreZero = ([int]$initDisp.virtual_count -eq 0)

try {
    if ([int]$initDisp.virtual_count -lt 2) {
        $null = Invoke-RestMethod -Uri "http://${HostIp}:${Port}/api/display/virtual_count" -Method Post -Headers $hdr -ContentType "application/json" -Body '{"count":2}'
        Start-Sleep -Milliseconds 600
    }

    $sockets = @()
    $streams = @()
    foreach ($id in @("VIRTUAL1", "VIRTUAL2")) {
        $cli = New-Object System.Net.Sockets.TcpClient($HostIp, $Port)
        $cli.ReceiveTimeout = 500
        $ns = $cli.GetStream()
        $encTok = [Uri]::EscapeDataString($token)
        $req = "GET /stream?type=monitor&id=$id&codec=h264&fps=60&bitrate=100000000&token=$encTok HTTP/1.1`r`nHost: ${HostIp}:${Port}`r`n`r`n"
        $reqBytes = [System.Text.Encoding]::ASCII.GetBytes($req)
        $ns.Write($reqBytes, 0, $reqBytes.Length)
        $ns.Flush()
        $sockets += $cli
        $streams += $ns
    }

    $buf = New-Object byte[] 65536
    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    while ($sw.ElapsedMilliseconds -lt 2200) {
        foreach ($ns in $streams) {
            while ($ns.DataAvailable) {
                $null = $ns.Read($buf, 0, $buf.Length)
            }
        }
        Start-Sleep -Milliseconds 15
    }

    foreach ($ns in $streams) { $ns.Close() }
    foreach ($cli in $sockets) { $cli.Close() }
} finally {
    if ($restoreZero) {
        $null = Invoke-RestMethod -Uri "http://${HostIp}:${Port}/api/display/virtual_count" -Method Post -Headers $hdr -ContentType "application/json" -Body '{"count":0}'
    }
}

Start-Sleep -Milliseconds 300
$newLines = Get-Content $logPath | Select-Object -Skip $logStart
$streamLines = @($newLines | Where-Object { $_ -match '\[stream\] monitor:VIRTUAL' })
$streamLines | ForEach-Object { Write-Host $_ }

$usbMatches = @($streamLines | Where-Object { $_ -match 'transport=USB' -and $_ -match '100000000 bps' })
if ($usbMatches.Count -lt 2) {
    throw "Expected 2 streams with transport=USB and 100000000 bps, found $($usbMatches.Count)"
}
Write-Host "USB_WIRED_TEST_PASS"
