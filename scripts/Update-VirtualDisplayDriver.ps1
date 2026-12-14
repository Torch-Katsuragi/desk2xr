param(
    [switch]$StageOnly,
    [switch]$InstallOnly
)

$ErrorActionPreference = "Stop"

$rawArch = if ($env:PROCESSOR_ARCHITEW6432) { $env:PROCESSOR_ARCHITEW6432 } else { $env:PROCESSOR_ARCHITECTURE }
$isArm64 = ($rawArch -eq "ARM64")
if (-not $isArm64) {
    try {
        $osArch = (Get-CimInstance Win32_OperatingSystem -ErrorAction SilentlyContinue).OSArchitecture
        if ($osArch -match "ARM\s*64|ARM64") { $isArm64 = $true }
    } catch {}
}
$vddArch = if ($isArm64) { "ARM64" } else { "x64" }

$url = "https://github.com/VirtualDrivers/Virtual-Display-Driver/releases/download/26.12.3/VirtualDisplayDriver-$vddArch.Driver.Only.zip"
$downloadsDir = Join-Path $env:USERPROFILE "Downloads"
$zipPath = Join-Path $downloadsDir "VirtualDisplayDriver-26.12.3-$vddArch.zip"
$extractDir = Join-Path $downloadsDir "VirtualDisplayDriver-26.12.3-$vddArch"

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
    $startHost = Join-Path $PSScriptRoot "Start-Desk2XRHost.ps1"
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
$nodeCreateOut = ""

$hasNode = @(Get-CimInstance Win32_PnPEntity -ErrorAction SilentlyContinue | Where-Object { $_.HardwareID -contains "Root\MttVDD" }).Count -gt 0
if (-not $hasNode) {
    try {
        Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;

public static class Desk2XRVddDevNode {
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    struct SP_DEVINFO_DATA {
        public uint cbSize;
        public Guid ClassGuid;
        public uint DevInst;
        public IntPtr Reserved;
    }

    const uint DICD_GENERATE_ID = 0x00000001;
    const uint SPDRP_HARDWAREID = 0x00000001;
    const uint DIF_REGISTERDEVICE = 0x00000019;
    const uint INSTALLFLAG_FORCE = 0x00000001;

    [DllImport("setupapi.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern bool SetupDiGetINFClassW(string InfName, out Guid ClassGuid, System.Text.StringBuilder ClassName, uint ClassNameSize, out uint RequiredSize);

    [DllImport("setupapi.dll", SetLastError = true)]
    static extern IntPtr SetupDiCreateDeviceInfoList(ref Guid ClassGuid, IntPtr hwndParent);

    [DllImport("setupapi.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern bool SetupDiCreateDeviceInfoW(IntPtr DeviceInfoSet, string DeviceName, ref Guid ClassGuid, string DeviceDescription, IntPtr hwndParent, uint CreationFlags, ref SP_DEVINFO_DATA DeviceInfoData);

    [DllImport("setupapi.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern bool SetupDiSetDeviceRegistryPropertyW(IntPtr DeviceInfoSet, ref SP_DEVINFO_DATA DeviceInfoData, uint Property, byte[] PropertyBuffer, uint PropertyBufferSize);

    [DllImport("setupapi.dll", SetLastError = true)]
    static extern bool SetupDiCallClassInstaller(uint InstallFunction, IntPtr DeviceInfoSet, ref SP_DEVINFO_DATA DeviceInfoData);

    [DllImport("setupapi.dll", SetLastError = true)]
    static extern bool SetupDiDestroyDeviceInfoList(IntPtr DeviceInfoSet);

    [DllImport("newdev.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern bool UpdateDriverForPlugAndPlayDevicesW(IntPtr hwndParent, string HardwareId, string FullInfPath, uint InstallFlags, out bool bRebootRequired);

    public static string EnsureDeviceNode(string infPath, string hardwareId) {
        Guid classGuid;
        var className = new System.Text.StringBuilder(64);
        uint req;
        if (!SetupDiGetINFClassW(infPath, out classGuid, className, (uint)className.Capacity, out req)) {
            return "SetupDiGetINFClassW failed: " + Marshal.GetLastWin32Error();
        }
        IntPtr devInfoSet = SetupDiCreateDeviceInfoList(ref classGuid, IntPtr.Zero);
        if (devInfoSet == IntPtr.Zero || devInfoSet.ToInt64() == -1) {
            return "SetupDiCreateDeviceInfoList failed: " + Marshal.GetLastWin32Error();
        }
        try {
            var devData = new SP_DEVINFO_DATA();
            devData.cbSize = (uint)Marshal.SizeOf(typeof(SP_DEVINFO_DATA));
            if (!SetupDiCreateDeviceInfoW(devInfoSet, className.ToString(), ref classGuid, null, IntPtr.Zero, DICD_GENERATE_ID, ref devData)) {
                return "SetupDiCreateDeviceInfoW failed: " + Marshal.GetLastWin32Error();
            }
            byte[] hwBytes = System.Text.Encoding.Unicode.GetBytes(hardwareId + "\0\0");
            if (!SetupDiSetDeviceRegistryPropertyW(devInfoSet, ref devData, SPDRP_HARDWAREID, hwBytes, (uint)hwBytes.Length)) {
                return "SetupDiSetDeviceRegistryPropertyW failed: " + Marshal.GetLastWin32Error();
            }
            if (!SetupDiCallClassInstaller(DIF_REGISTERDEVICE, devInfoSet, ref devData)) {
                return "SetupDiCallClassInstaller failed: " + Marshal.GetLastWin32Error();
            }
        } finally {
            SetupDiDestroyDeviceInfoList(devInfoSet);
        }
        bool reboot;
        if (!UpdateDriverForPlugAndPlayDevicesW(IntPtr.Zero, hardwareId, infPath, INSTALLFLAG_FORCE, out reboot)) {
            return "UpdateDriverForPlugAndPlayDevicesW failed: " + Marshal.GetLastWin32Error();
        }
        return "Created Root\\MttVDD node cleanly (reboot=" + reboot + ")";
    }
}
"@ -ErrorAction SilentlyContinue
        $nodeCreateOut = [Desk2XRVddDevNode]::EnsureDeviceNode($inf.FullName, "Root\MttVDD")
    } catch {
        $nodeCreateOut = "EnsureDeviceNode exception: $_"
    }
} else {
    $nodeCreateOut = "Root\MttVDD node already present"
}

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
    "DEVNODE=$nodeCreateOut"
    $pnpOut
    "--- Installed Driver ---"
    ($drv | Format-List | Out-String)
) | Set-Content -Path $logPath -Encoding UTF8

Get-Content -Path $logPath
if (-not $InstallOnly) {
    $startHost = Join-Path $PSScriptRoot "Start-Desk2XRHost.ps1"
    if (Test-Path $startHost) {
        & powershell.exe -NoProfile -ExecutionPolicy Bypass -File $startHost
    }
}
Start-Sleep -Seconds 2
