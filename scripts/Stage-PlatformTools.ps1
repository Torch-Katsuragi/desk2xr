param(
    [string]$OutDir = "",
    [switch]$Force
)

$ErrorActionPreference = "Stop"

$repoRoot = Split-Path -Parent $PSScriptRoot
if ([string]::IsNullOrWhiteSpace($OutDir)) {
    $OutDir = Join-Path $repoRoot "host-windows\build\adb"
}

$requiredFiles = @("adb.exe", "AdbWinApi.dll", "AdbWinUsbApi.dll")
$optionalFiles = @("NOTICE.txt")

$allPresent = $true
foreach ($f in $requiredFiles) {
    if (-not (Test-Path (Join-Path $OutDir $f))) {
        $allPresent = $false
        break
    }
}

if ($allPresent -and (-not $Force)) {
    Write-Host "[adb-stage] Already staged in $OutDir"
    exit 0
}

New-Item -ItemType Directory -Force -Path $OutDir | Out-Null

$candidates = New-Object System.Collections.Generic.List[string]
if ($env:LOCALAPPDATA) { $candidates.Add((Join-Path $env:LOCALAPPDATA "Android\Sdk\platform-tools")) }
if ($env:ANDROID_HOME) { $candidates.Add((Join-Path $env:ANDROID_HOME "platform-tools")) }
if ($env:ANDROID_SDK_ROOT) { $candidates.Add((Join-Path $env:ANDROID_SDK_ROOT "platform-tools")) }
$candidates.Add("C:\Android\Sdk\platform-tools")
$pf86 = ${env:ProgramFiles(x86)}
if ($pf86) { $candidates.Add((Join-Path $pf86 "Android\android-sdk\platform-tools")) }
$cmd = Get-Command adb.exe -ErrorAction SilentlyContinue
if ($cmd -and $cmd.Source) {
    $candidates.Add((Split-Path -Parent $cmd.Source))
}

$sourceDir = $null
foreach ($dir in $candidates) {
    if ([string]::IsNullOrWhiteSpace($dir) -or (-not (Test-Path $dir))) { continue }
    $ok = $true
    foreach ($f in $requiredFiles) {
        if (-not (Test-Path (Join-Path $dir $f))) {
            $ok = $false
            break
        }
    }
    if ($ok) {
        $sourceDir = $dir
        break
    }
}

if ($sourceDir) {
    Write-Host "[adb-stage] Copying minimal platform-tools from $sourceDir"
    foreach ($f in ($requiredFiles + $optionalFiles)) {
        $src = Join-Path $sourceDir $f
        if (Test-Path $src) {
            Copy-Item -Force -Path $src -Destination (Join-Path $OutDir $f)
        }
    }
    if (-not (Test-Path (Join-Path $OutDir "NOTICE.txt"))) {
        Set-Content -Encoding UTF8 -Path (Join-Path $OutDir "NOTICE.txt") -Value "Android SDK Platform-Tools (adb) - Licensed under the Apache License, Version 2.0."
    }
    Write-Host "[adb-stage] Staged successfully from local SDK"
    exit 0
}

# Offline-first fallback: only download if no local Android SDK platform-tools exist
$zipUrl = "https://dl.google.com/android/repository/platform-tools-latest-windows.zip"
$tmpZip = Join-Path $env:TEMP ("desk2xr-platform-tools-" + [guid]::NewGuid().ToString("N") + ".zip")
$tmpExtract = Join-Path $env:TEMP ("desk2xr-platform-tools-" + [guid]::NewGuid().ToString("N"))

try {
    Write-Host "[adb-stage] Local platform-tools not found; downloading official Android platform-tools..."
    [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
    Invoke-WebRequest -Uri $zipUrl -OutFile $tmpZip -UseBasicParsing
    Expand-Archive -Path $tmpZip -DestinationPath $tmpExtract -Force
    $extractedPt = Join-Path $tmpExtract "platform-tools"
    foreach ($f in ($requiredFiles + $optionalFiles)) {
        $src = Join-Path $extractedPt $f
        if (Test-Path $src) {
            Copy-Item -Force -Path $src -Destination (Join-Path $OutDir $f)
        }
    }
    foreach ($f in $requiredFiles) {
        if (-not (Test-Path (Join-Path $OutDir $f))) {
            throw "Missing required file after extraction: $f"
        }
    }
    if (-not (Test-Path (Join-Path $OutDir "NOTICE.txt"))) {
        Set-Content -Encoding UTF8 -Path (Join-Path $OutDir "NOTICE.txt") -Value "Android SDK Platform-Tools (adb) - Licensed under the Apache License, Version 2.0."
    }
    Write-Host "[adb-stage] Staged successfully from official archive"
} finally {
    Remove-Item -Force -ErrorAction SilentlyContinue $tmpZip
    Remove-Item -Recurse -Force -ErrorAction SilentlyContinue $tmpExtract
}
