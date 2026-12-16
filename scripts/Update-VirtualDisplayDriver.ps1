param(
    [switch]$StageOnly,
    [switch]$InstallOnly,
    [switch]$TestArchOnly
)

$ErrorActionPreference = "Stop"

function Test-IsNativeArm64Os {
    try {
        Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;

public static class Desk2XRHostArchProbe {
    [StructLayout(LayoutKind.Sequential)]
    struct SYSTEM_INFO {
        public ushort wProcessorArchitecture;
        public ushort wReserved;
        public uint dwPageSize;
        public IntPtr lpMinimumApplicationAddress;
        public IntPtr lpMaximumApplicationAddress;
        public IntPtr dwActiveProcessorMask;
        public uint dwNumberOfProcessors;
        public uint dwProcessorType;
        public uint dwAllocationGranularity;
        public ushort wProcessorLevel;
        public ushort wProcessorRevision;
    }

    [DllImport("kernel32.dll", SetLastError = true)]
    static extern IntPtr GetModuleHandle(string lpModuleName);

    [DllImport("kernel32.dll", CharSet = CharSet.Ansi, SetLastError = true)]
    static extern IntPtr GetProcAddress(IntPtr hModule, string lpProcName);

    [DllImport("kernel32.dll")]
    static extern IntPtr GetCurrentProcess();

    [DllImport("kernel32.dll")]
    static extern void GetNativeSystemInfo(out SYSTEM_INFO lpSystemInfo);

    [UnmanagedFunctionPointer(CallingConvention.Winapi, SetLastError = true)]
    delegate bool IsWow64Process2Delegate(IntPtr hProcess, out ushort pProcessMachine, out ushort pNativeMachine);

    public static ushort GetNativeMachine() {
        IntPtr hK32 = GetModuleHandle("kernel32.dll");
        if (hK32 != IntPtr.Zero) {
            IntPtr pFn = GetProcAddress(hK32, "IsWow64Process2");
            if (pFn != IntPtr.Zero) {
                IsWow64Process2Delegate fn = (IsWow64Process2Delegate)Marshal.GetDelegateForFunctionPointer(
                    pFn, typeof(IsWow64Process2Delegate)
                );
                ushort procMachine = 0;
                ushort nativeMachine = 0;
                if (fn(GetCurrentProcess(), out procMachine, out nativeMachine) && nativeMachine != 0) {
                    return nativeMachine;
                }
            }
        }
        SYSTEM_INFO si;
        GetNativeSystemInfo(out si);
        if (si.wProcessorArchitecture == 12) return 0xAA64;
        if (si.wProcessorArchitecture == 9) return 0x8664;
        if (si.wProcessorArchitecture == 0) return 0x014C;
        return 0;
    }
}
"@ -ErrorAction Stop | Out-Null
        $nativeMachine = [Desk2XRHostArchProbe]::GetNativeMachine()
        if ($nativeMachine -eq 0xAA64) { return $true }
        if ($nativeMachine -ne 0) { return $false }
    } catch {}

    try {
        $cpuArch = Get-CimInstance Win32_Processor -ErrorAction SilentlyContinue | Select-Object -First 1 -ExpandProperty Architecture
        if ($cpuArch -eq 12) { return $true }
    } catch {}

    $rawArch = if ($env:PROCESSOR_ARCHITEW6432) { $env:PROCESSOR_ARCHITEW6432 } else { $env:PROCESSOR_ARCHITECTURE }
    return ($rawArch -eq "ARM64")
}

function Invoke-NativeVddNodeHelper {
    param(
        [string]$InfPath = "",
        [string]$HardwareId = "Root\MttVDD",
        [switch]$DryRun
    )

    $cscCandidates = @(
        "$env:WINDIR\Microsoft.NET\FrameworkArm64\v4.0.30319\csc.exe",
        "$env:WINDIR\Microsoft.NET\Framework64\v4.0.30319\csc.exe",
        "$env:WINDIR\Microsoft.NET\Framework\v4.0.30319\csc.exe"
    )
    $csc = $cscCandidates | Where-Object { Test-Path $_ } | Select-Object -First 1
    if (-not $csc) {
        throw "csc.exe not found in .NET Framework directories"
    }

    $uid = [Guid]::NewGuid().ToString("N")
    $helperCs = Join-Path $env:TEMP "Desk2XRVddNodeHelper_$uid.cs"
    $helperExe = Join-Path $env:TEMP "Desk2XRVddNodeHelper_$uid.exe"

    $csSource = @'
using System;
using System.Runtime.InteropServices;
using System.Text;

public static class Program {
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    struct SP_DEVINFO_DATA {
        public uint cbSize;
        public Guid ClassGuid;
        public uint DevInst;
        public IntPtr Reserved;
    }

    [StructLayout(LayoutKind.Sequential)]
    struct PROCESS_MACHINE_INFORMATION {
        public ushort ProcessMachine;
        public ushort Res0;
        public uint MachineAttributes;
    }

    const uint DICD_GENERATE_ID = 0x00000001;
    const uint SPDRP_HARDWAREID = 0x00000001;
    const uint DIF_REGISTERDEVICE = 0x00000019;
    const uint INSTALLFLAG_FORCE = 0x00000001;
    const int ProcessMachineTypeInfo = 9;

    [DllImport("kernel32.dll", SetLastError = true)]
    static extern IntPtr GetModuleHandle(string lpModuleName);

    [DllImport("kernel32.dll", CharSet = CharSet.Ansi, SetLastError = true)]
    static extern IntPtr GetProcAddress(IntPtr hModule, string lpProcName);

    [DllImport("kernel32.dll")]
    static extern IntPtr GetCurrentProcess();

    [UnmanagedFunctionPointer(CallingConvention.Winapi, SetLastError = true)]
    delegate bool IsWow64Process2Delegate(IntPtr hProcess, out ushort pProcessMachine, out ushort pNativeMachine);

    [UnmanagedFunctionPointer(CallingConvention.Winapi, SetLastError = true)]
    delegate bool GetProcessInformationDelegate(IntPtr hProcess, int ProcessInformationClass, out PROCESS_MACHINE_INFORMATION ProcessInformation, int ProcessInformationSize);

    [DllImport("setupapi.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern bool SetupDiGetINFClassW(string InfName, out Guid ClassGuid, StringBuilder ClassName, uint ClassNameSize, out uint RequiredSize);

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

    static string ProbeSelfArch() {
        ushort nativeM = 0;
        ushort wowProcM = 0;
        ushort infoProcM = 0;
        IntPtr hK32 = GetModuleHandle("kernel32.dll");
        if (hK32 != IntPtr.Zero) {
            IntPtr pWow = GetProcAddress(hK32, "IsWow64Process2");
            if (pWow != IntPtr.Zero) {
                IsWow64Process2Delegate fnWow = (IsWow64Process2Delegate)Marshal.GetDelegateForFunctionPointer(
                    pWow, typeof(IsWow64Process2Delegate)
                );
                fnWow(GetCurrentProcess(), out wowProcM, out nativeM);
            }
            IntPtr pGpi = GetProcAddress(hK32, "GetProcessInformation");
            if (pGpi != IntPtr.Zero) {
                GetProcessInformationDelegate fnGpi = (GetProcessInformationDelegate)Marshal.GetDelegateForFunctionPointer(
                    pGpi, typeof(GetProcessInformationDelegate)
                );
                PROCESS_MACHINE_INFORMATION pmi;
                if (fnGpi(GetCurrentProcess(), ProcessMachineTypeInfo, out pmi, Marshal.SizeOf(typeof(PROCESS_MACHINE_INFORMATION)))) {
                    infoProcM = pmi.ProcessMachine;
                }
            }
        }
        ushort effProc = (infoProcM != 0) ? infoProcM : ((wowProcM != 0) ? wowProcM : nativeM);
        return string.Format("arch(ptr={0}, native=0x{1:X4}, proc=0x{2:X4})", IntPtr.Size * 8, nativeM, effProc);
    }

    static bool EnsureDeviceNode(string infPath, string hardwareId, out string detail) {
        Guid classGuid;
        StringBuilder className = new StringBuilder(64);
        uint req;
        if (!SetupDiGetINFClassW(infPath, out classGuid, className, (uint)className.Capacity, out req)) {
            detail = "SetupDiGetINFClassW failed: " + Marshal.GetLastWin32Error();
            return false;
        }
        IntPtr devInfoSet = SetupDiCreateDeviceInfoList(ref classGuid, IntPtr.Zero);
        if (devInfoSet == IntPtr.Zero || devInfoSet.ToInt64() == -1) {
            detail = "SetupDiCreateDeviceInfoList failed: " + Marshal.GetLastWin32Error();
            return false;
        }
        try {
            SP_DEVINFO_DATA devData = new SP_DEVINFO_DATA();
            devData.cbSize = (uint)Marshal.SizeOf(typeof(SP_DEVINFO_DATA));
            if (!SetupDiCreateDeviceInfoW(devInfoSet, className.ToString(), ref classGuid, null, IntPtr.Zero, DICD_GENERATE_ID, ref devData)) {
                detail = "SetupDiCreateDeviceInfoW failed: " + Marshal.GetLastWin32Error();
                return false;
            }
            byte[] hwBytes = Encoding.Unicode.GetBytes(hardwareId + "\0\0");
            if (!SetupDiSetDeviceRegistryPropertyW(devInfoSet, ref devData, SPDRP_HARDWAREID, hwBytes, (uint)hwBytes.Length)) {
                detail = "SetupDiSetDeviceRegistryPropertyW failed: " + Marshal.GetLastWin32Error();
                return false;
            }
            if (!SetupDiCallClassInstaller(DIF_REGISTERDEVICE, devInfoSet, ref devData)) {
                detail = "SetupDiCallClassInstaller failed: " + Marshal.GetLastWin32Error();
                return false;
            }
        } finally {
            SetupDiDestroyDeviceInfoList(devInfoSet);
        }
        bool reboot;
        if (!UpdateDriverForPlugAndPlayDevicesW(IntPtr.Zero, hardwareId, infPath, INSTALLFLAG_FORCE, out reboot)) {
            detail = "UpdateDriverForPlugAndPlayDevicesW failed: " + Marshal.GetLastWin32Error();
            return false;
        }
        detail = "Created " + hardwareId + " node cleanly (reboot=" + reboot + ")";
        return true;
    }

    public static int Main(string[] args) {
        string arch = ProbeSelfArch();
        if (args.Length > 0 && args[0] == "--dry-run") {
            Console.WriteLine("DRY_RUN_OK " + arch);
            return 0;
        }
        if (args.Length < 2) {
            Console.WriteLine("Usage: helper <infPath> <hardwareId> " + arch);
            return 2;
        }
        string detail;
        bool ok = EnsureDeviceNode(args[0], args[1], out detail);
        Console.WriteLine(detail + " | " + arch);
        return ok ? 0 : 2;
    }
}
'@

    try {
        Set-Content -Path $helperCs -Value $csSource -Encoding UTF8
        $compileOut = & $csc /nologo /optimize+ /platform:anycpu /target:exe "/out:$helperExe" $helperCs 2>&1
        if ($LASTEXITCODE -ne 0 -or -not (Test-Path $helperExe)) {
            throw ("csc compile failed ($LASTEXITCODE): " + ($compileOut -join "`n"))
        }
        if ($DryRun) {
            $runOut = & $helperExe "--dry-run" 2>&1
        } else {
            $runOut = & $helperExe $InfPath $HardwareId 2>&1
        }
        $runRc = $LASTEXITCODE
        $joined = ($runOut -join " | ").Trim()
        if ($runRc -ne 0) {
            throw "Native helper exited $runRc`: $joined"
        }
        return $joined
    } finally {
        Remove-Item -Path $helperCs -Force -ErrorAction SilentlyContinue
        Remove-Item -Path $helperExe -Force -ErrorAction SilentlyContinue
    }
}

$isArm64 = Test-IsNativeArm64Os
$vddArch = if ($isArm64) { "ARM64" } else { "x64" }

if ($TestArchOnly) {
    $helperOut = Invoke-NativeVddNodeHelper -DryRun
    Write-Host "ARCH_DETECTED=$vddArch HELPER=$helperOut"
    exit 0
}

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
} else {
    $bundledXml = Get-ChildItem -Path $extractDir -Filter "vdd_settings.xml" -Recurse | Select-Object -First 1
    if ($bundledXml) {
        $vddDir = Split-Path -Parent $settingsPath
        if (-not (Test-Path $vddDir)) {
            New-Item -ItemType Directory -Path $vddDir -Force | Out-Null
        }
        $xmlText = Get-Content -Path $bundledXml.FullName -Raw -Encoding UTF8
        $xmlText = [regex]::Replace($xmlText, "<count>\s*\d+\s*</count>", "<count>4</count>", 1)
        [System.IO.File]::WriteAllText($settingsPath, $xmlText, (New-Object System.Text.UTF8Encoding($false)))
    }
}

$logPath = Join-Path $extractDir "install.log"
$pnpOut = & pnputil.exe /add-driver "$($inf.FullName)" /install 2>&1
$pnpExit = $LASTEXITCODE
$nodeCreateOut = ""

$hasNode = @(Get-CimInstance Win32_PnPEntity -ErrorAction SilentlyContinue | Where-Object { $_.HardwareID -contains "Root\MttVDD" }).Count -gt 0
if (-not $hasNode) {
    try {
        $nodeCreateOut = Invoke-NativeVddNodeHelper -InfPath $inf.FullName -HardwareId "Root\MttVDD"
    } catch {
        $nodeCreateOut = "Invoke-NativeVddNodeHelper exception: $_"
    }
    if ($nodeCreateOut -match "Created Root\\MttVDD node cleanly") {
        $hostCandidates = @(
            (Join-Path $PSScriptRoot "desk2xr-host.exe"),
            (Join-Path $PSScriptRoot "Desk2XRHost.exe"),
            (Join-Path $PSScriptRoot "..\host-windows\build\desk2xr-host.exe")
        )
        $hostBin = $hostCandidates | Where-Object { Test-Path $_ } | Select-Object -First 1
        if ($hostBin) {
            try {
                & $hostBin --restore-displays | Out-Null
            } catch {}
        }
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
