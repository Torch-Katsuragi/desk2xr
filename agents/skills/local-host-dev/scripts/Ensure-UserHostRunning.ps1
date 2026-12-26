param(
    [switch]$StatusOnly,
    [switch]$StopBuildCopyOnly,
    [int]$Port = 49152
)

$ErrorActionPreference = "Stop"
$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..\..")).Path
$BuildExe = Join-Path $RepoRoot "host-windows\build\desk2xr-host.exe"
$InstalledExe = Join-Path $env:ProgramFiles "Desk2XR Host\desk2xr-host.exe"

if ($StopBuildCopyOnly) {
    $normBuild = [IO.Path]::GetFullPath($BuildExe)
    $targets = Get-Process -Name "desk2xr-host" -ErrorAction SilentlyContinue | Where-Object {
        $_.Path -and ([IO.Path]::GetFullPath($_.Path) -ieq $normBuild)
    }
    if ($targets) {
        $ids = ($targets | ForEach-Object { $_.Id }) -join ","
        $targets | Stop-Process -Force -ErrorAction Stop
        Write-Host "Stopped build-copy desk2xr-host.exe (PID: $ids)"
    } else {
        Write-Host "No running build-copy desk2xr-host.exe found ($normBuild)."
    }
    exit 0
}

function Get-HostState {
    $svc = Get-Service -Name "Desk2XRHostService" -ErrorAction SilentlyContinue
    $procs = @(Get-Process -Name "desk2xr-host" -ErrorAction SilentlyContinue)
    $svcProcs = @($procs | Where-Object { $_.SessionId -eq 0 })
    $userProcs = @($procs | Where-Object { $_.SessionId -ne 0 })
    $listening = $false
    try {
        $conns = Get-NetTCPConnection -LocalPort $Port -State Listen -ErrorAction SilentlyContinue
        if ($conns) { $listening = $true }
    } catch {
        $netstat = netstat -ano -p TCP 2>$null | Select-String ":$Port\s+.*LISTENING"
        if ($netstat) { $listening = $true }
    }
    [PSCustomObject]@{
        ServiceStatus     = if ($svc) { $svc.Status.ToString() } else { "NotInstalled" }
        Session0ServicePid = if ($svcProcs.Count -gt 0) { ($svcProcs.Id -join ",") } else { "None" }
        UserSessionPids   = if ($userProcs.Count -gt 0) { ($userProcs.Id -join ",") } else { "None" }
        UserSessionPaths  = if ($userProcs.Count -gt 0) { ($userProcs | ForEach-Object { if ($_.Path) { $_.Path } else { "(unknown)" } }) -join "; " } else { "None" }
        PortListening     = $listening
        HasUserHost       = ($userProcs.Count -gt 0)
    }
}

$state = Get-HostState
Write-Host "Desk2XRHostService : $($state.ServiceStatus)"
Write-Host "Session0ServicePid : $($state.Session0ServicePid)"
Write-Host "UserSessionPids    : $($state.UserSessionPids)"
Write-Host "UserSessionPaths   : $($state.UserSessionPaths)"
Write-Host "Port $Port Listen : $($state.PortListening)"

if ($StatusOnly) {
    exit 0
}

if ($state.HasUserHost -and $state.PortListening) {
    Write-Host "OK: Interactive user-session Desk2XR Host is already running and listening on port $Port."
    exit 0
}

if (-not (Test-Path $InstalledExe)) {
    Write-Error "Installed Desk2XR Host not found at: $InstalledExe"
    exit 1
}

if (-not $state.HasUserHost) {
    $taskName = "Desk2XRLaunchUserHost"
    $principal = New-ScheduledTaskPrincipal -UserId ([Security.Principal.WindowsIdentity]::GetCurrent().Name) -LogonType Interactive
    $action = New-ScheduledTaskAction -Execute "cmd.exe" -Argument "/c start `"`" `"$InstalledExe`" --minimized"
    Register-ScheduledTask -TaskName $taskName -Action $action -Principal $principal -Force | Out-Null
    try {
        Start-ScheduledTask -TaskName $taskName
    } finally {
        Start-Sleep -Milliseconds 300
        Unregister-ScheduledTask -TaskName $taskName -Confirm:$false -ErrorAction SilentlyContinue
    }
}

$deadline = (Get-Date).AddSeconds(5)
do {
    Start-Sleep -Milliseconds 500
    $state = Get-HostState
    if ($state.HasUserHost -and $state.PortListening) {
        Write-Host "Recovered user-session Desk2XR Host (PID: $($state.UserSessionPids), port $Port listening)."
        exit 0
    }
} while ((Get-Date) -lt $deadline)

Write-Error "User-session Desk2XR Host failed to come up cleanly (UserSessionPids=$($state.UserSessionPids), PortListening=$($state.PortListening))."
exit 1
