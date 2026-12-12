param(
    [string]$Version = "0.2.0"
)

$ErrorActionPreference = "Stop"
$RepoRoot = Split-Path -Parent $PSScriptRoot
$HostExe = Join-Path $RepoRoot "host-windows\build\kokage-desk-host.exe"
if (-not (Test-Path $HostExe)) {
    throw "Host binary not found: $HostExe. Run host-windows\build.bat first."
}

$DistDir = Join-Path $RepoRoot "dist"
$StageDir = Join-Path $DistDir "KokageDeskHost-Windows-x64"
$ZipPath = Join-Path $DistDir "KokageDeskHost-Windows-x64.zip"

if (Test-Path $StageDir) { Remove-Item $StageDir -Recurse -Force }
if (Test-Path $ZipPath) { Remove-Item $ZipPath -Force }
New-Item -ItemType Directory -Path $StageDir -Force | Out-Null

Copy-Item $HostExe (Join-Path $StageDir "KokageDeskHost.exe") -Force
Copy-Item (Join-Path $RepoRoot "scripts\Update-VirtualDisplayDriver.ps1") (Join-Path $StageDir "Update-VirtualDisplayDriver.ps1") -Force
Copy-Item (Join-Path $RepoRoot "LICENSE") (Join-Path $StageDir "LICENSE.txt") -Force
Copy-Item (Join-Path $RepoRoot "README.md") (Join-Path $StageDir "README.md") -Force

@"
@echo off
setlocal
"%~dp0KokageDeskHost.exe" --install
"%~dp0KokageDeskHost.exe" --show-ui
"@ | Set-Content -Path (Join-Path $StageDir "Install-KokageDeskHost.cmd") -Encoding ASCII

@"
@echo off
setlocal
taskkill /IM KokageDeskHost.exe /F >nul 2>&1
taskkill /IM kokage-desk-host.exe /F >nul 2>&1
"%~dp0KokageDeskHost.exe" --uninstall
echo Kokage Desk Host autostart and shortcut removed.
pause
"@ | Set-Content -Path (Join-Path $StageDir "Uninstall-KokageDeskHost.cmd") -Encoding ASCII

Compress-Archive -Path (Join-Path $StageDir "*") -DestinationPath $ZipPath -CompressionLevel Optimal
Write-Host "PACKAGED: $ZipPath ($([Math]::Round((Get-Item $ZipPath).Length / 1KB, 1)) KB)"

$SignedApk = Join-Path $RepoRoot "android-xr\app\build\outputs\apk\release\app-release.apk"
if (Test-Path $SignedApk) {
    $OutApk = Join-Path $DistDir "KokageDesk-AndroidXR-v$Version.apk"
    Copy-Item $SignedApk $OutApk -Force
    Write-Host "PACKAGED: $OutApk ($([Math]::Round((Get-Item $OutApk).Length / 1KB, 1)) KB)"
} else {
    Write-Host "NOTE: Signed release APK not found at $SignedApk (run gradle assembleRelease first if needed)."
}
