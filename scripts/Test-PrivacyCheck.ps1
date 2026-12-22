param(
    [switch]$IncludeHistory
)

$ErrorActionPreference = "Stop"
$RepoRoot = Split-Path -Parent $PSScriptRoot
$findings = New-Object System.Collections.Generic.List[string]

function Add-Finding([string]$msg) {
    $findings.Add($msg)
}

# 1. Dynamic machine-specific identifiers gathered only at runtime (never hardcoded in repo)
$dynTerms = New-Object System.Collections.Generic.List[string]
if ($env:USERNAME -and $env:USERNAME.Length -ge 3) { $dynTerms.Add($env:USERNAME) }
if ($env:COMPUTERNAME -and $env:COMPUTERNAME.Length -ge 4) { $dynTerms.Add($env:COMPUTERNAME) }

try {
    $ips = Get-NetIPAddress -AddressFamily IPv4 -ErrorAction SilentlyContinue |
        Where-Object { $_.IPAddress -notmatch '^(127\.|169\.254\.)' } |
        Select-Object -ExpandProperty IPAddress
    foreach ($ip in $ips) {
        if ($ip -and $ip.Length -ge 7) { $dynTerms.Add($ip) }
    }
} catch {}

try {
    $tcp = New-Object System.Net.Sockets.TcpClient
    if ($tcp.ConnectAsync("127.0.0.1", 5037).Wait(1500)) {
        $tcp.ReceiveTimeout = 1500
        $tcp.SendTimeout = 1500
        $ns = $tcp.GetStream()
        $cmdBytes = [System.Text.Encoding]::ASCII.GetBytes("000Chost:devices")
        $ns.Write($cmdBytes, 0, $cmdBytes.Length)
        $ns.Flush()
        $resp = New-Object byte[] 4096
        $total = 0
        while ($total -lt $resp.Length) {
            $n = $ns.Read($resp, $total, $resp.Length - $total)
            if ($n -le 0) { break }
            $total += $n
            if ($total -ge 8) {
                $statusStr = [System.Text.Encoding]::ASCII.GetString($resp, 0, 4)
                if ($statusStr -ne "OKAY") { break }
                $lenHex = [System.Text.Encoding]::ASCII.GetString($resp, 4, 4)
                $bodyLen = [Convert]::ToInt32($lenHex, 16)
                if ($total -ge (8 + $bodyLen)) { break }
            }
        }
        if ($total -ge 8 -and [System.Text.Encoding]::ASCII.GetString($resp, 0, 4) -eq "OKAY") {
            $body = [System.Text.Encoding]::ASCII.GetString($resp, 8, $total - 8)
            foreach ($ln in ($body -split "`r?`n")) {
                if ($ln -match '^\s*(\S+)\s+(device|offline|unauthorized)\b') {
                    $serial = $Matches[1]
                    if ($serial -and $serial -notmatch '^127\.0\.0\.1:' -and $serial.Length -ge 6) {
                        $dynTerms.Add($serial)
                    }
                }
            }
        }
    }
    $tcp.Close()
} catch {}

$localTermsPath = Join-Path $RepoRoot ".privacy-terms.local"
if (Test-Path $localTermsPath) {
    foreach ($line in (Get-Content $localTermsPath -Encoding UTF8)) {
        $t = $line.Trim()
        if ($t.Length -ge 3 -and -not $t.StartsWith("#")) {
            $dynTerms.Add($t)
        }
    }
}
$dynTerms = @($dynTerms | Select-Object -Unique)

# 2. Generic sensitive patterns
$genericPatterns = @(
    @{ Name = "WindowsUserPath"; Pattern = 'C:\\Users\\[A-Za-z0-9_.-]{2,}' },
    @{ Name = "MacUserPath"; Pattern = '/Users/[A-Za-z0-9_.-]{2,}' },
    @{ Name = "LinuxUserPath"; Pattern = '/home/[A-Za-z0-9_.-]{2,}' },
    @{ Name = "JpPhone"; Pattern = '\b0[5789]0-\d{4}-\d{4}\b' },
    @{ Name = "JpPostal"; Pattern = '〒\s*\d{3}-\d{4}' },
    @{ Name = "PrivateKey"; Pattern = '-----BEGIN [A-Z ]*PRIVATE KEY-----' },
    @{ Name = "PairedTokens"; Pattern = '"paired_tokens"\s*:\s*\[\s*"[0-9a-f]{16,}"' },
    @{ Name = "HardcodedLanIp"; Pattern = '\b192\.168\.\d{1,3}\.\d{1,3}\b' }
)

# 3. Scan all tracked and uncommitted non-ignored files
$tracked = & git -C $RepoRoot ls-files --cached --others --exclude-standard
foreach ($rel in $tracked) {
    $full = Join-Path $RepoRoot $rel
    if (-not (Test-Path $full -PathType Leaf)) { continue }
    $ext = [IO.Path]::GetExtension($rel).ToLowerInvariant()
    if ($ext -in @('.png', '.jpg', '.jpeg', '.gif', '.webp', '.ico', '.exe', '.dll', '.lib', '.jar', '.zip', '.apk', '.aab', '.deb', '.dmg', '.gz', '.tgz')) { continue }

    $lines = @(Get-Content $full -Encoding UTF8 -ErrorAction SilentlyContinue)
    if (-not $lines) { continue }
    for ($idx = 0; $idx -lt $lines.Count; $idx++) {
        $ln = $lines[$idx]
        $lineNo = $idx + 1
        foreach ($term in $dynTerms) {
            if ($ln.IndexOf($term, [System.StringComparison]::OrdinalIgnoreCase) -ge 0) {
                Add-Finding "${rel}:${lineNo} matched dynamic local identifier ($($term.Substring(0, [Math]::Min(3, $term.Length)))...)"
            }
        }
        foreach ($gp in $genericPatterns) {
            if ($ln -match $gp.Pattern) {
                if ($gp.Name -eq "HardcodedLanIp" -and ($ln -match '192\.168\.x\.x')) { continue }
                Add-Finding "${rel}:${lineNo} matched $($gp.Name)"
            }
        }
    }
}

# 4. Check git commit authors
$commits = & git -C $RepoRoot log --all --format="%h|%an|%ae|%s"
foreach ($c in $commits) {
    $parts = $c -split '\|', 4
    if ($parts.Count -lt 3) { continue }
    $hash = $parts[0]
    $email = $parts[2]
    if ($email -notmatch '@users\.noreply\.github\.com$') {
        Add-Finding "git commit $hash has non-noreply author email: $email"
    }
}

if ($IncludeHistory) {
    foreach ($term in $dynTerms) {
        $histMatches = & git -C $RepoRoot log --all -S $term --oneline 2>$null
        foreach ($hm in $histMatches) {
            Add-Finding "git history matched dynamic term in commit: $hm"
        }
    }
}

# 5. Scan compiled binaries and release archives in dist/ and host-windows/build/
Add-Type -AssemblyName System.IO.Compression.FileSystem
$binTerms = New-Object System.Collections.Generic.List[string]
foreach ($t in $dynTerms) { $binTerms.Add($t) }
$binTerms.Add("C:\Users\")
$binTerms.Add("/Users/")
$binTerms = @($binTerms | Select-Object -Unique)

function Test-ByteBuffer([byte[]]$bytes, [string]$label) {
    if (-not $bytes -or $bytes.Length -eq 0) { return }
    $ascii = [System.Text.Encoding]::ASCII.GetString($bytes)
    $utf16 = [System.Text.Encoding]::Unicode.GetString($bytes)
    foreach ($term in $binTerms) {
        if ($ascii.IndexOf($term, [System.StringComparison]::OrdinalIgnoreCase) -ge 0 -or
            $utf16.IndexOf($term, [System.StringComparison]::OrdinalIgnoreCase) -ge 0) {
            Add-Finding "Binary/archive $label matched sensitive term ($($term.Substring(0, [Math]::Min(4, $term.Length)))...)"
        }
    }
}

$binTargets = New-Object System.Collections.Generic.List[string]
$builtExe = Join-Path $RepoRoot "host-windows\build\desk2xr-host.exe"
if (Test-Path $builtExe) { $binTargets.Add($builtExe) }
$distDir = Join-Path $RepoRoot "dist"
if (Test-Path $distDir) {
    Get-ChildItem $distDir -File | Where-Object { $_.Extension -in @('.exe', '.apk', '.aab', '.zip') } | ForEach-Object {
        $binTargets.Add($_.FullName)
    }
}
foreach ($target in $binTargets) {
    $ext = [IO.Path]::GetExtension($target).ToLowerInvariant()
    $relName = Split-Path $target -Leaf
    if ($ext -in @('.zip', '.apk', '.aab')) {
        try {
            $zip = [System.IO.Compression.ZipFile]::OpenRead($target)
            foreach ($entry in $zip.Entries) {
                if ($entry.Length -le 0 -or $entry.Length -gt 64MB) { continue }
                $ms = New-Object System.IO.MemoryStream
                $es = $entry.Open()
                $es.CopyTo($ms)
                $es.Close()
                Test-ByteBuffer $ms.ToArray() "$relName!$($entry.FullName)"
                $ms.Dispose()
            }
            $zip.Dispose()
        } catch {
            Add-Finding "Failed to inspect archive ${relName}: $_"
        }
    } else {
        Test-ByteBuffer ([System.IO.File]::ReadAllBytes($target)) $relName
    }
}

if ($findings.Count -gt 0) {
    Write-Host "PRIVACY_CHECK_FAILED ($($findings.Count) issue(s)):"
    foreach ($f in $findings) {
        Write-Host "  - $f"
    }
    exit 1
}

Write-Host "PRIVACY_CHECK_PASSED (tracked files=$($tracked.Count), commits=$($commits.Count))"
exit 0
