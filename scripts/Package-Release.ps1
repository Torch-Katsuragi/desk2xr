param(
    [string]$Version = "0.3.10"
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
Copy-Item (Join-Path $RepoRoot "scripts\Update-VirtualDisplayDriver.ps1") (Join-Path $StageDir "Update-VirtualDisplayDriver.ps1") -Force
Copy-Item (Join-Path $RepoRoot "LICENSE") (Join-Path $StageDir "LICENSE.txt") -Force
Copy-Item (Join-Path $RepoRoot "README.md") (Join-Path $StageDir "README.md") -Force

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
    Write-Host "NOTE: Signed release APK not found at $SignedApk (run gradle assembleRelease first if needed)."
}

$SignedAab = Join-Path $RepoRoot "android-xr\app\build\outputs\bundle\release\app-release.aab"
if (Test-Path $SignedAab) {
    $OutAab = Join-Path $DistDir "Desk2XR-AndroidXR-v$Version.aab"
    Copy-Item $SignedAab $OutAab -Force
    Write-Host "PACKAGED: $OutAab ($([Math]::Round((Get-Item $OutAab).Length / 1KB, 1)) KB)"
} else {
    Write-Host "NOTE: Signed release AAB not found at $SignedAab (run gradle bundleRelease first if needed)."
}
