param(
    [string]$Version = "0.5.0"
)

$ErrorActionPreference = "Stop"
$RepoRoot = Split-Path -Parent $PSScriptRoot
$HostExe = Join-Path $RepoRoot "host-windows\build\desk2xr-host.exe"
if (-not (Test-Path $HostExe)) {
    throw "Host binary not found: $HostExe. Run host-windows\build.bat first."
}

$DistDir = Join-Path $RepoRoot "dist"
$StageDir = Join-Path $DistDir "Desk2XRHost-Windows-x64"
$ZipPath = Join-Path $DistDir "Desk2XRHost-Windows-x64.zip"

if (Test-Path $StageDir) { Remove-Item $StageDir -Recurse -Force }
if (Test-Path $ZipPath) { Remove-Item $ZipPath -Force }
New-Item -ItemType Directory -Path $StageDir -Force | Out-Null

Copy-Item $HostExe (Join-Path $StageDir "Desk2XRHost.exe") -Force
$VcamDll = Join-Path $RepoRoot "host-windows\build\desk2xr-vcam.dll"
if (Test-Path $VcamDll) {
    Copy-Item $VcamDll (Join-Path $StageDir "desk2xr-vcam.dll") -Force
}
$VrDriverBuildDir = Join-Path $RepoRoot "host-windows\build\vrdriver\desk2xr"
if (Test-Path (Join-Path $VrDriverBuildDir "driver.vrdrivermanifest")) {
    $StageVrDir = Join-Path $StageDir "vrdriver\desk2xr"
    New-Item -ItemType Directory -Path $StageVrDir -Force | Out-Null
    Copy-Item (Join-Path $VrDriverBuildDir "*") $StageVrDir -Recurse -Force
}
Copy-Item (Join-Path $RepoRoot "scripts\Update-VirtualDisplayDriver.ps1") (Join-Path $StageDir "Update-VirtualDisplayDriver.ps1") -Force
Copy-Item (Join-Path $RepoRoot "scripts\Install-ViGEmBusDriver.ps1") (Join-Path $StageDir "Install-ViGEmBusDriver.ps1") -Force
Copy-Item (Join-Path $RepoRoot "LICENSE") (Join-Path $StageDir "LICENSE.txt") -Force
Copy-Item (Join-Path $RepoRoot "README.md") (Join-Path $StageDir "README.md") -Force
$AdbBuildDir = Join-Path $RepoRoot "host-windows\build\adb"
if (Test-Path (Join-Path $AdbBuildDir "adb.exe")) {
    $StageAdbDir = Join-Path $StageDir "adb"
    New-Item -ItemType Directory -Path $StageAdbDir -Force | Out-Null
    Copy-Item (Join-Path $AdbBuildDir "*") $StageAdbDir -Force
}
$TsBuildDir = Join-Path $RepoRoot "host-windows\build\tsbridge"
if (Test-Path (Join-Path $TsBuildDir "desk2xr-tsbridge.exe")) {
    $StageTsDir = Join-Path $StageDir "tsbridge"
    New-Item -ItemType Directory -Path $StageTsDir -Force | Out-Null
    Copy-Item (Join-Path $TsBuildDir "desk2xr-tsbridge.exe") (Join-Path $StageTsDir "desk2xr-tsbridge.exe") -Force
    if (Test-Path (Join-Path $TsBuildDir "NOTICE.txt")) {
        Copy-Item (Join-Path $TsBuildDir "NOTICE.txt") (Join-Path $StageTsDir "NOTICE.txt") -Force
    }
}

@"
@echo off
setlocal
"%~dp0Desk2XRHost.exe" --install
"%~dp0Desk2XRHost.exe" --show-ui
"@ | Set-Content -Path (Join-Path $StageDir "Install-Desk2XRHost.cmd") -Encoding ASCII

@"
@echo off
setlocal
taskkill /IM Desk2XRHost.exe /F >nul 2>&1
taskkill /IM desk2xr-host.exe /F >nul 2>&1
"%~dp0Desk2XRHost.exe" --uninstall
echo Desk2XR Host autostart and shortcut removed.
pause
"@ | Set-Content -Path (Join-Path $StageDir "Uninstall-Desk2XRHost.cmd") -Encoding ASCII

Compress-Archive -Path (Join-Path $StageDir "*") -DestinationPath $ZipPath -CompressionLevel Optimal
Write-Host "PACKAGED: $ZipPath ($([Math]::Round((Get-Item $ZipPath).Length / 1KB, 1)) KB)"

$Arm64HostExe = Join-Path $RepoRoot "host-windows\build\desk2xr-host-arm64.exe"
if (Test-Path $Arm64HostExe) {
    $Arm64StageDir = Join-Path $DistDir "Desk2XRHost-Windows-arm64"
    $Arm64ZipPath = Join-Path $DistDir "Desk2XRHost-Windows-arm64.zip"
    if (Test-Path $Arm64StageDir) { Remove-Item $Arm64StageDir -Recurse -Force }
    if (Test-Path $Arm64ZipPath) { Remove-Item $Arm64ZipPath -Force }
    Copy-Item $StageDir $Arm64StageDir -Recurse -Force
    Copy-Item $Arm64HostExe (Join-Path $Arm64StageDir "Desk2XRHost.exe") -Force
    $Arm64VcamDll = Join-Path $RepoRoot "host-windows\build\desk2xr-vcam-arm64.dll"
    if (Test-Path $Arm64VcamDll) {
        Copy-Item $Arm64VcamDll (Join-Path $Arm64StageDir "desk2xr-vcam.dll") -Force
    }
    $Arm64TsExe = Join-Path $RepoRoot "host-windows\build\tsbridge\desk2xr-tsbridge-arm64.exe"
    if (Test-Path $Arm64TsExe) {
        $Arm64TsDir = Join-Path $Arm64StageDir "tsbridge"
        New-Item -ItemType Directory -Path $Arm64TsDir -Force | Out-Null
        Copy-Item $Arm64TsExe (Join-Path $Arm64TsDir "desk2xr-tsbridge.exe") -Force
    }
    Compress-Archive -Path (Join-Path $Arm64StageDir "*") -DestinationPath $Arm64ZipPath -CompressionLevel Optimal
    Write-Host "PACKAGED: $Arm64ZipPath ($([Math]::Round((Get-Item $Arm64ZipPath).Length / 1KB, 1)) KB)"
}

$IssPath = Join-Path $RepoRoot "host-windows\installer\desk2xr-host.iss"
$Iscc = @(
    "$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe",
    "C:\Program Files (x86)\Inno Setup 6\ISCC.exe",
    "C:\Program Files\Inno Setup 6\ISCC.exe"
) | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $Iscc) {
    $cmdIscc = Get-Command iscc -ErrorAction SilentlyContinue
    if ($cmdIscc) { $Iscc = $cmdIscc.Source }
}
if ($Iscc -and (Test-Path $IssPath)) {
    & $Iscc "/DMyAppVersion=$Version" $IssPath | Out-Null
    if ($LASTEXITCODE -ne 0) {
        throw "ISCC failed with exit code $LASTEXITCODE"
    }
    $OutSetup = Join-Path $DistDir "Desk2XR-Host-Setup-v$Version.exe"
    if (Test-Path $OutSetup) {
        Write-Host "PACKAGED: $OutSetup ($([Math]::Round((Get-Item $OutSetup).Length / 1KB, 1)) KB)"
    }
} else {
    Write-Host "NOTE: Inno Setup (ISCC.exe) not found; skipping Setup EXE packaging."
}

$SignedApk = Join-Path $RepoRoot "android-xr\app\build\outputs\apk\release\app-release.apk"
if (Test-Path $SignedApk) {
    $OutApk = Join-Path $DistDir "Desk2XR-AndroidXR-v$Version.apk"
    Copy-Item $SignedApk $OutApk -Force
    Write-Host "PACKAGED: $OutApk ($([Math]::Round((Get-Item $OutApk).Length / 1KB, 1)) KB)"
} else {
    Write-Host "NOTE: Signed release APK not found at $SignedApk (run .\android-xr\gradlew.bat -p android-xr assembleRelease first if needed)."
}

$SignedAab = Join-Path $RepoRoot "android-xr\app\build\outputs\bundle\release\app-release.aab"
if (Test-Path $SignedAab) {
    $OutAab = Join-Path $DistDir "Desk2XR-AndroidXR-v$Version.aab"
    Copy-Item $SignedAab $OutAab -Force
    Write-Host "PACKAGED: $OutAab ($([Math]::Round((Get-Item $OutAab).Length / 1KB, 1)) KB)"
} else {
    Write-Host "NOTE: Signed release AAB not found at $SignedAab (run .\android-xr\gradlew.bat -p android-xr bundleRelease first if needed)."
}
