[CmdletBinding()]
param(
    [switch]$StageOnly,
    [switch]$InstallOnly,
    [switch]$CheckOnly,
    [string]$StagingDir = "$env:ProgramData\Desk2XR\drivers\vigem"
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

$ViGEmVersion = "1.22.0"
$ViGEmFileName = "ViGEmBus_1.22.0_x64_x86_arm64.exe"
$ViGEmAssetUrl = "https://github.com/nefarius/ViGEmBus/releases/download/v$ViGEmVersion/$ViGEmFileName"
$ViGEmExpectedSha256 = "89220A7865076B342892F98865F3499FB7C4CFD673159E89D352C360FD014C6A"
$ViGEmExpectedSigner = "Nefarius Software Solutions"

function Test-ViGEmInstalled {
    try {
        $svc = Get-CimInstance Win32_SystemDriver -Filter "Name='ViGEmBus'" -ErrorAction SilentlyContinue
        if ($null -ne $svc) {
            return $true
        }
    } catch {}
    try {
        if (Test-Path "HKLM:\SYSTEM\CurrentControlSet\Services\ViGEmBus") {
            return $true
        }
    } catch {}
    try {
        $pnp = Get-PnpDevice -FriendlyName "*ViGEm*Bus*" -ErrorAction SilentlyContinue | Where-Object { $_.Status -eq "OK" }
        if ($null -ne $pnp) {
            return $true
        }
    } catch {}
    return $false
}

function Test-IsAdministrator {
    $identity = [Security.Principal.WindowsIdentity]::GetCurrent()
    $principal = New-Object Security.Principal.WindowsPrincipal($identity)
    return $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
}

function Test-VerifiedInstaller {
    param([Parameter(Mandatory = $true)][string]$Path)

    if (-not (Test-Path -LiteralPath $Path)) {
        return $false
    }
    $hash = (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash.ToUpperInvariant()
    if ($hash -ne $ViGEmExpectedSha256) {
        Write-Warning "ViGEmBus hash mismatch: got $hash, expected $ViGEmExpectedSha256"
        return $false
    }
    $sig = Get-AuthenticodeSignature -FilePath $Path
    if ($sig.Status -ne [System.Management.Automation.SignatureStatus]::Valid) {
        Write-Warning "ViGEmBus Authenticode signature invalid: $($sig.Status)"
        return $false
    }
    $subject = if ($sig.SignerCertificate) { [string]$sig.SignerCertificate.Subject } else { "" }
    if ($subject -notlike "*$ViGEmExpectedSigner*") {
        Write-Warning "ViGEmBus signer subject unexpected: $subject"
        return $false
    }
    return $true
}

if ($CheckOnly) {
    $installed = Test-ViGEmInstalled
    $stagedPath = Join-Path $StagingDir $ViGEmFileName
    $stagedValid = Test-VerifiedInstaller -Path $stagedPath
    Write-Output ("VIGEM_INSTALLED={0};VIGEM_VERSION={1};STAGED_VALID={2}" -f $installed, $ViGEmVersion, $stagedValid)
    exit 0
}

if (Test-ViGEmInstalled) {
    Write-Output "ViGEmBus driver is already installed."
    exit 0
}

New-Item -ItemType Directory -Force -Path $StagingDir | Out-Null
$InstallerPath = Join-Path $StagingDir $ViGEmFileName

if (-not (Test-VerifiedInstaller -Path $InstallerPath)) {
    if ($InstallOnly -and -not (Test-Path -LiteralPath $InstallerPath)) {
        throw "Staged ViGEmBus installer missing at $InstallerPath"
    }
    $TempPath = "$InstallerPath.download"
    if (Test-Path -LiteralPath $TempPath) {
        Remove-Item -LiteralPath $TempPath -Force -ErrorAction SilentlyContinue
    }
    [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12 -bor [Net.SecurityProtocolType]::Tls13
    Write-Output "Downloading verified ViGEmBus v$ViGEmVersion installer..."
    Invoke-WebRequest -UseBasicParsing -Uri $ViGEmAssetUrl -OutFile $TempPath
    if (-not (Test-VerifiedInstaller -Path $TempPath)) {
        Remove-Item -LiteralPath $TempPath -Force -ErrorAction SilentlyContinue
        throw "Downloaded ViGEmBus installer failed SHA-256 or Authenticode verification."
    }
    Move-Item -LiteralPath $TempPath -Destination $InstallerPath -Force
}

if ($StageOnly) {
    Write-Output "ViGEmBus installer staged and verified at $InstallerPath"
    exit 0
}

if (-not (Test-IsAdministrator)) {
    if ($InstallOnly) {
        throw "Administrator privileges required for ViGEmBus installation."
    }
    Write-Output "Requesting UAC elevation to install ViGEmBus v$ViGEmVersion..."
    $argList = @(
        "-NoProfile",
        "-ExecutionPolicy", "Bypass",
        "-File", "`"$PSCommandPath`"",
        "-InstallOnly",
        "-StagingDir", "`"$StagingDir`""
    )
    $proc = Start-Process -FilePath "powershell.exe" -Verb RunAs -Wait -PassThru -ArgumentList $argList
    if ($proc.ExitCode -ne 0 -and $proc.ExitCode -ne 3010) {
        throw "Elevated ViGEmBus installer exited with code $($proc.ExitCode)"
    }
    exit 0
}

Write-Output "Installing ViGEmBus v$ViGEmVersion silently..."
$installProc = Start-Process -FilePath $InstallerPath -Wait -PassThru -ArgumentList @("/exenoui", "/qn", "/norestart")
if ($installProc.ExitCode -ne 0 -and $installProc.ExitCode -ne 3010) {
    throw "ViGEmBus installer exited with code $($installProc.ExitCode)"
}

if (-not (Test-ViGEmInstalled)) {
    Write-Warning "ViGEmBus installer completed (exit $($installProc.ExitCode)), driver service not yet visible."
} else {
    Write-Output "ViGEmBus v$ViGEmVersion installed successfully."
}
exit 0
