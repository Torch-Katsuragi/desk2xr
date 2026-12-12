param(
    [switch]$SelfTest,
    [switch]$Stop,
    [switch]$NoAutoStart,
    [switch]$UnregisterAutoStart,
    [switch]$ShowUi,
    [string]$Pin = ""
)

$ErrorActionPreference = "Stop"
$RepoRoot = Split-Path -Parent $PSScriptRoot
$ExePath = Join-Path $RepoRoot "host-windows\build\kokage-desk-host.exe"
$LogDir = Join-Path $RepoRoot "host-windows\build"
$LogPath = Join-Path $LogDir "host.log"
$SelfTestLogPath = Join-Path $LogDir "selftest.log"
$RunRegPath = "HKCU:\Software\Microsoft\Windows\CurrentVersion\Run"
$RunValueName = "KokageDeskHost"

if ($UnregisterAutoStart) {
    Remove-ItemProperty -Path $RunRegPath -Name $RunValueName -ErrorAction SilentlyContinue
    Write-Host "Unregistered logon auto-start: $RunValueName"
    if (-not $Stop) {
        exit 0
    }
}

if ($Stop) {
    Get-Process -Name "kokage-desk-host" -ErrorAction SilentlyContinue | Stop-Process -Force
    Write-Host "Stopped kokage-desk-host.exe"
    exit 0
}

if (-not (Test-Path $ExePath)) {
    Write-Error "Executable not found: $ExePath"
    exit 1
}

$principal = New-ScheduledTaskPrincipal -UserId ([Security.Principal.WindowsIdentity]::GetCurrent().Name) -LogonType Interactive

if ($SelfTest) {
    Remove-Item $SelfTestLogPath -Force -ErrorAction SilentlyContinue
    $taskName = "KokageDeskSelfTest"
    $arg = "/c start `"`" /wait conhost.exe --headless cmd.exe /c `"`"$ExePath`" --self-test > `"$SelfTestLogPath`" 2>&1`""
    $action = New-ScheduledTaskAction -Execute "cmd.exe" -Argument $arg
    Register-ScheduledTask -TaskName $taskName -Action $action -Principal $principal -Force | Out-Null
    Start-ScheduledTask -TaskName $taskName
    $deadline = (Get-Date).AddSeconds(25)
    while ((Get-Date) -lt $deadline) {
        if ((Test-Path $SelfTestLogPath) -and ((Get-Content $SelfTestLogPath -Raw -ErrorAction SilentlyContinue) -match "ALL SELF-TESTS PASSED|FAIL")) {
            Start-Sleep -Milliseconds 300
            break
        }
        Start-Sleep -Milliseconds 400
    }
    Unregister-ScheduledTask -TaskName $taskName -Confirm:$false -ErrorAction SilentlyContinue
    if (Test-Path $SelfTestLogPath) {
        Get-Content $SelfTestLogPath -Encoding UTF8
    } else {
        Write-Error "Self-test log was not created."
        exit 1
    }
    exit 0
}

Get-Process -Name "kokage-desk-host" -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 300
try {
    $fs = [IO.File]::Open($LogPath, [IO.FileMode]::Create, [IO.FileAccess]::Write, [IO.FileShare]::ReadWrite)
    $fs.Close()
} catch {
    $fallback = Join-Path $LogDir "host_live.log"
    try {
        $fs2 = [IO.File]::Open($fallback, [IO.FileMode]::Create, [IO.FileAccess]::Write, [IO.FileShare]::ReadWrite)
        $fs2.Close()
        $LogPath = $fallback
    } catch {
        $LogPath = Join-Path $LogDir ("host_" + (Get-Date -Format "yyyyMMdd_HHmmss") + ".log")
    }
    Write-Host "host.log is locked by another process; using fallback log: $LogPath"
}

$pinArg = if ([string]::IsNullOrWhiteSpace($Pin)) { "" } else { "--pin $Pin " }
$uiArg = if ($ShowUi) { "--show-ui" } else { "--minimized" }

if (-not $NoAutoStart) {
    $runCmd = "`"$ExePath`" --minimized"
    if (-not (Test-Path $RunRegPath)) {
        New-Item -Path $RunRegPath -Force | Out-Null
    }
    Set-ItemProperty -Path $RunRegPath -Name $RunValueName -Value $runCmd -Type String
}

$taskName = "KokageDeskHost"
$arg = "/c start `"`" `"$ExePath`" $pinArg$uiArg"
$action = New-ScheduledTaskAction -Execute "cmd.exe" -Argument $arg
Register-ScheduledTask -TaskName $taskName -Action $action -Principal $principal -Force | Out-Null
Start-ScheduledTask -TaskName $taskName

$proc = $null
for ($i = 0; $i -lt 10; $i++) {
    Start-Sleep -Milliseconds 500
    $proc = Get-Process -Name "kokage-desk-host" -ErrorAction SilentlyContinue
    if ($proc) { break }
}
Unregister-ScheduledTask -TaskName $taskName -Confirm:$false -ErrorAction SilentlyContinue

if (-not $proc) {
    Write-Error "kokage-desk-host.exe failed to stay running."
    if (Test-Path $LogPath) { Get-Content $LogPath -Encoding UTF8 }
    exit 1
}
Write-Host ("Started kokage-desk-host.exe (PID: " + ($proc.Id -join ",") + ")")
if (Test-Path $LogPath) {
    Get-Content $LogPath -Encoding UTF8
}
