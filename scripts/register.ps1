#requires -Version 5.1
<#
.SYNOPSIS
  Install YIM to %LOCALAPPDATA%\YIM, register the x64 TSF TIP and (optionally) start the service.

.DESCRIPTION
  Must be run from an elevated PowerShell (Administrator): COM/TSF registration writes HKLM/HKCR.
  The DLL is installed under a content-hashed file name (YimIme_<hash>.dll) and registered from there.
  This lets you upgrade while existing applications still have an older YIM DLL loaded; those apps
  keep the old DLL until restarted, and every new process loads the new DLL.

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File scripts\register.ps1
  powershell -ExecutionPolicy Bypass -File scripts\register.ps1 -NoStartService -Autostart
#>
param(
    [ValidateSet("Release", "Debug")]
    [string]$Config = "Release",
    [string]$BuildDir = "",
    [switch]$NoStartService,
    [switch]$Autostart
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$installRoot = Join-Path $env:LOCALAPPDATA "YIM"
$binDir = Join-Path $installRoot "bin"
$dataDir = Join-Path $installRoot "data"
$logDir = Join-Path $installRoot "logs"
$clsid = "{00902698-F97E-4ED9-9BD3-55CCB3CCDAD8}"

$identity = [Security.Principal.WindowsIdentity]::GetCurrent()
$principal = New-Object Security.Principal.WindowsPrincipal($identity)
if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    Write-Error "Registration needs Administrator rights (HKLM/HKCR). Open an elevated PowerShell and run this script again."
    exit 1
}

if (-not $BuildDir) { $BuildDir = Join-Path $root "build\$Config" }
$srcDll = Join-Path $BuildDir "YimIme.dll"
$srcService = Join-Path $BuildDir "yim_service.exe"
$srcTipctl = Join-Path $BuildDir "yim_tipctl.exe"
$srcData = Join-Path $root "data"
foreach ($required in @($srcDll, $srcService, (Join-Path $srcData "base_dict.json"), (Join-Path $srcData "base_dict.tsv"), (Join-Path $srcData "hotwords.seed.json"))) {
    if (-not (Test-Path $required)) {
        Write-Error "Missing build input: $required. Run scripts\build.ps1 first."
        exit 1
    }
}

New-Item -ItemType Directory -Force -Path $binDir, $dataDir, $logDir | Out-Null

# 1. Stop a previously running service so yim_service.exe can be replaced cleanly.
$serviceExe = Join-Path $binDir "yim_service.exe"
if (Test-Path $serviceExe) {
    try { & $serviceExe shutdown | Out-Null } catch {}
    Start-Sleep -Milliseconds 700
    Get-Process -Name "yim_service" -ErrorAction SilentlyContinue | Where-Object {
        try { $_.Path -ieq $serviceExe } catch { $false }
    } | ForEach-Object { Stop-Process -Id $_.Id -Force -ErrorAction SilentlyContinue }
    Start-Sleep -Milliseconds 300
}

# 2. Install the DLL under a content-hashed name and register it.
$hash = (Get-FileHash -Algorithm SHA256 -Path $srcDll).Hash.Substring(0, 8).ToLowerInvariant()
$dllName = "YimIme_$hash.dll"
$dllDest = Join-Path $binDir $dllName
$needCopy = $true
if (Test-Path $dllDest) {
    $existingHash = (Get-FileHash -Algorithm SHA256 -Path $dllDest).Hash.Substring(0, 8).ToLowerInvariant()
    if ($existingHash -eq $hash) { $needCopy = $false }
}
if ($needCopy) {
    try {
        Copy-Item -Path $srcDll -Destination $dllDest -Force
    } catch {
        if (-not (Test-Path $dllDest)) { throw "Failed to copy $dllName : $($_.Exception.Message)" }
    }
}

# Optional canonical copy for discoverability (best effort; skipped if loaded by a running app).
$canonicalDll = Join-Path $binDir "YimIme.dll"
try { Copy-Item -Path $srcDll -Destination $canonicalDll -Force -ErrorAction Stop } catch {}

Write-Host "Registering $dllDest"
$regsvr = Join-Path $env:SystemRoot "System32\regsvr32.exe"
$inprocKey = "Registry::HKEY_CLASSES_ROOT\CLSID\$clsid\InprocServer32"
$registeredPath = $null
$regOk = $false
for ($attempt = 1; $attempt -le 3 -and -not $regOk; $attempt++) {
    & $regsvr /s $dllDest
    $regExit = $LASTEXITCODE
    # TSF/COM registration can take a moment to become visible; poll briefly.
    for ($i = 0; $i -lt 20; $i++) {
        Start-Sleep -Milliseconds 150
        try { $registeredPath = (Get-ItemProperty -Path $inprocKey -ErrorAction Stop).'(default)' } catch { $registeredPath = $null }
        if ($registeredPath -and ($registeredPath -ieq $dllDest)) { $regOk = $true; break }
    }
    if (-not $regOk) {
        Write-Host "regsvr32 attempt $attempt returned exit code $regExit; retrying..."
        Start-Sleep -Milliseconds 300
    }
}
if (-not $regOk) {
    Write-Error "Registration verification failed: regsvr32 exit=$regExit, InprocServer32 points to [$registeredPath], expected [$dllDest]. See $logDir\ime.log."
    exit 1
}

# Remove older hashed DLLs when they are not locked by running processes (best effort).
Get-ChildItem -Path $binDir -Filter "YimIme_*.dll" -ErrorAction SilentlyContinue | Where-Object {
    $_.Name -ine $dllName
} | ForEach-Object {
    try { Remove-Item -Path $_.FullName -Force -ErrorAction Stop } catch {}
}

# 3. Install service + helper executables.
Copy-Item -Path $srcService -Destination $serviceExe -Force
if (Test-Path $srcTipctl) {
    Copy-Item -Path $srcTipctl -Destination (Join-Path $binDir "yim_tipctl.exe") -Force
}

# 4. Install data files; never overwrite the user's personal dictionary or current hotword snapshot.
Copy-Item -Path (Join-Path $srcData "base_dict.json") -Destination (Join-Path $dataDir "base_dict.json") -Force
if (Test-Path (Join-Path $srcData "base_dict.tsv")) {
    Copy-Item -Path (Join-Path $srcData "base_dict.tsv") -Destination (Join-Path $dataDir "base_dict.tsv") -Force
}
Copy-Item -Path (Join-Path $srcData "hotwords.seed.json") -Destination (Join-Path $dataDir "hotwords.seed.json") -Force
foreach ($sample in @("hotwords.v2.sample.json")) {
    $sampleSrc = Join-Path $srcData $sample
    if (Test-Path $sampleSrc) { Copy-Item -Path $sampleSrc -Destination (Join-Path $dataDir $sample) -Force }
}
$hotPath = Join-Path $dataDir "hotwords.json"
if (-not (Test-Path $hotPath)) {
    Copy-Item -Path (Join-Path $dataDir "hotwords.seed.json") -Destination $hotPath
}

# 5. Optional per-user autostart entry (HKCU Run).
if ($Autostart) {
    & $serviceExe install-autostart | Out-Null
}

# 6. Start the background service (unless requested otherwise).
$serviceState = "not started"
if (-not $NoStartService) {
    $serviceState = "start failed"
    $serviceExe = Join-Path $binDir "yim_service.exe"
    Start-Process -FilePath $serviceExe -ArgumentList "run" -WindowStyle Hidden
    for ($i = 0; $i -lt 20; $i++) {
        Start-Sleep -Milliseconds 200
        $ping = & $serviceExe ping 2>$null
        if ($LASTEXITCODE -eq 0 -and $ping -match '"ok":true') { $serviceState = "running"; break }
    }
    if ($serviceState -ne "running") {
        Write-Warning "yim_service.exe did not answer ping; check $logDir\service.log. The TIP still works without the service."
    }
}

Write-Host ""
Write-Host "YIM installed successfully."
Write-Host "  Install root : $installRoot"
Write-Host "  TIP DLL      : $dllDest"
Write-Host "  Service      : $serviceState"
Write-Host "  Data         : $dataDir"
Write-Host ""
Write-Host "Activate YIM:"
Write-Host "  * In Notepad (or any app), press Win+Space and choose 'YIM' / run:"
Write-Host "      & '$binDir\yim_tipctl.exe' activate"
Write-Host "  * Already-running apps keep the previous DLL/profile until restarted."
Write-Host "  * Type pinyin like 'nihao' (inline composition), Space/1-5 selects, PageUp/PageDown pages,"
Write-Host "    Up/Down moves highlight, Enter commits raw letters, Shift toggles CN/EN, Ctrl+. toggles punctuation."
