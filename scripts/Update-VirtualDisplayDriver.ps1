param(
    [switch]$StageOnly,
    [switch]$InstallOnly
)

$ErrorActionPreference = "Stop"

$url = "https://github.com/VirtualDrivers/Virtual-Display-Driver/releases/download/26.12.3/VirtualDisplayDriver-x64.Driver.Only.zip"
$downloadsDir = Join-Path $env:USERPROFILE "Downloads"
$zipPath = Join-Path $downloadsDir "VirtualDisplayDriver-26.12.3-x64.zip"
$extractDir = Join-Path $downloadsDir "VirtualDisplayDriver-26.12.3-x64"

if (-not (Test-Path $zipPath)) {
    [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
    Invoke-WebRequest -Uri $url -OutFile $zipPath -UseBasicParsing
}

if (-not (Test-Path $extractDir)) {
    Expand-Archive -Path $zipPath -DestinationPath $extractDir -Force
}

$inf = Get-ChildItem -Path $extractDir -Filter "MttVDD.inf" -Recurse | Select-Object -First 1
$cat = Get-ChildItem -Path $extractDir -Filter "MttVDD.cat" -Recurse | Select-Object -First 1
if (-not $inf -or -not $cat) {
    throw "MttVDD.inf or MttVDD.cat not found in $extractDir"
}

$sig = Get-AuthenticodeSignature -FilePath $cat.FullName
if ($sig.Status -ne "Valid") {
    throw "Invalid Authenticode signature on $($cat.FullName): $($sig.Status)"
}

Write-Host "STAGE_OK inf=$($inf.FullName) signer=$($sig.SignerCertificate.Subject)"
if ($StageOnly) {
    exit 0
}

$logPath = Join-Path $extractDir "install.log"
$principal = New-Object Security.Principal.WindowsPrincipal([Security.Principal.WindowsIdentity]::GetCurrent())
if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    Remove-Item -Path $logPath -Force -ErrorAction SilentlyContinue
    try {
        $proc = Start-Process -FilePath "powershell.exe" -Verb RunAs -Wait -PassThru -ArgumentList "-NoProfile -ExecutionPolicy Bypass -File `"$PSCommandPath`" -InstallOnly"
    } catch {
        Write-Error "UAC_CANCELLED_OR_FAILED: $_"
        exit 1
    }
    if ($proc.ExitCode -ne 0) {
        Write-Error "ELEVATED_INSTALL_FAILED: ExitCode=$($proc.ExitCode)"
        exit $proc.ExitCode
    }
    if (Test-Path $logPath) {
        Get-Content -Path $logPath
    }
    $startHost = Join-Path $PSScriptRoot "Start-KokageDeskHost.ps1"
    if (Test-Path $startHost) {
        & powershell.exe -NoProfile -ExecutionPolicy Bypass -File $startHost
    }
    exit 0
}

$settingsPath = "C:\VirtualDisplayDriver\vdd_settings.xml"
$backupPath = Join-Path $env:TEMP "vdd_settings_backup.xml"
$hadSettings = Test-Path $settingsPath
if ($hadSettings) {
    Copy-Item -Path $settingsPath -Destination $backupPath -Force
}

$logPath = Join-Path $extractDir "install.log"
$pnpOut = & pnputil.exe /add-driver "$($inf.FullName)" /install 2>&1
$pnpExit = $LASTEXITCODE

if ($hadSettings -and (Test-Path $backupPath)) {
    $needRestore = -not (Test-Path $settingsPath)
    if (-not $needRestore) {
        $origHash = (Get-FileHash -Path $backupPath -Algorithm SHA256).Hash
        $curHash = (Get-FileHash -Path $settingsPath -Algorithm SHA256).Hash
        if ($origHash -ne $curHash) {
            $needRestore = $true
        }
    }
    if ($needRestore) {
        Copy-Item -Path $backupPath -Destination $settingsPath -Force
    }
}

$drv = Get-CimInstance Win32_PnPSignedDriver |
    Where-Object { $_.HardWareID -match "MttVDD" } |
    Select-Object DeviceName, DriverVersion, DriverDate, InfName, HardWareID

@(
    "PNPUTIL_EXIT=$pnpExit"
    $pnpOut
    "--- Installed Driver ---"
    ($drv | Format-List | Out-String)
) | Set-Content -Path $logPath -Encoding UTF8

Get-Content -Path $logPath
if (-not $InstallOnly) {
    $startHost = Join-Path $PSScriptRoot "Start-KokageDeskHost.ps1"
    if (Test-Path $startHost) {
        & powershell.exe -NoProfile -ExecutionPolicy Bypass -File $startHost
    }
}
Start-Sleep -Seconds 2
