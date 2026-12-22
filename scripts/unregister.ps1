#requires -Version 5.1
<#
.SYNOPSIS
  Stop the YIM service, remove the TSF TIP registration and clean up registry keys.

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File scripts\unregister.ps1
  powershell -ExecutionPolicy Bypass -File scripts\unregister.ps1 -RemoveFiles -PurgeData
#>
param(
    [switch]$RemoveFiles,
    [switch]$PurgeData
)

$ErrorActionPreference = "Stop"
$installRoot = Join-Path $env:LOCALAPPDATA "YIM"
$binDir = Join-Path $installRoot "bin"
$dataDir = Join-Path $installRoot "data"
$logDir = Join-Path $installRoot "logs"
$clsid = "{00902698-F97E-4ED9-9BD3-55CCB3CCDAD8}"

$identity = [Security.Principal.WindowsIdentity]::GetCurrent()
$principal = New-Object Security.Principal.WindowsPrincipal($identity)
$isAdmin = $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $isAdmin) {
    Write-Warning "Not running elevated: HKLM/HKCR cleanup may be incomplete. Re-run from an Administrator PowerShell if needed."
}

# 1. Remove autostart entry and stop the service.
$serviceExe = Join-Path $binDir "yim_service.exe"
if (Test-Path $serviceExe) {
    try { & $serviceExe uninstall-autostart | Out-Null } catch {}
    try { & $serviceExe shutdown | Out-Null } catch {}
    Start-Sleep -Milliseconds 700
    Get-Process -Name "yim_service" -ErrorAction SilentlyContinue | Where-Object {
        try { $_.Path -ieq $serviceExe } catch { $false }
    } | ForEach-Object { Stop-Process -Id $_.Id -Force -ErrorAction SilentlyContinue }
    Start-Sleep -Milliseconds 300
}

# 2. Unregister via the DLL that is currently registered, then clean up any leftovers.
$dllPath = $null
try { $dllPath = (Get-ItemProperty -Path "Registry::HKEY_CLASSES_ROOT\CLSID\$clsid\InprocServer32" -ErrorAction Stop).'(default)' } catch {}
$regsvr = Join-Path $env:SystemRoot "System32\regsvr32.exe"

if ($dllPath -and (Test-Path $dllPath)) {
    Write-Host "Unregistering $dllPath"
    & $regsvr /s /u $dllPath
} else {
    Write-Host "Registered DLL not found at [$dllPath]; cleaning registry directly."
    Get-ChildItem -Path $binDir -Filter "YimIme_*.dll" -ErrorAction SilentlyContinue | ForEach-Object {
        & $regsvr /s /u $_.FullName
    }
}

# Direct registry cleanup is idempotent and covers a missing DLL / partial unregistration.
function Remove-RegTree($root, [string]$subKey) {
    try { $root.DeleteSubKeyTree($subKey, $false) } catch {}
}
Remove-RegTree ([Microsoft.Win32.Registry]::ClassesRoot) "CLSID\$clsid"
Remove-RegTree ([Microsoft.Win32.Registry]::LocalMachine) "SOFTWARE\Microsoft\CTF\TIP\$clsid"
Remove-RegTree ([Microsoft.Win32.Registry]::CurrentUser) "SOFTWARE\Microsoft\CTF\TIP\$clsid"

Write-Host "YIM TIP unregistered. Restart open applications (or sign out/in) to release loaded copies of YimIme_*.dll."

# 3. Optional cleanup.
if ($PurgeData) {
    foreach ($file in @("personal.json", "hotwords.json", "service.state.json")) {
        $p = Join-Path $dataDir $file
        if (Test-Path $p) { Remove-Item -Path $p -Force -ErrorAction SilentlyContinue }
    }
    if (Test-Path $logDir) {
        Get-ChildItem -Path $logDir -File -ErrorAction SilentlyContinue | Remove-Item -Force -ErrorAction SilentlyContinue
    }
    Write-Host "Personal dictionary, hotword snapshot, service state and logs removed (seeds kept)."
}

if ($RemoveFiles) {
    $locked = $false
    foreach ($dir in @($binDir, $dataDir, $logDir)) {
        if (-not (Test-Path $dir)) { continue }
        try {
            Remove-Item -Path $dir -Recurse -Force -ErrorAction Stop
        } catch {
            $locked = $true
            Write-Warning "Could not fully remove $dir (files in use by running apps). Close apps using YIM or sign out, then delete it."
        }
    }
    if (-not $locked) {
        try { Remove-Item -Path $installRoot -Force -ErrorAction SilentlyContinue } catch {}
        Write-Host "Installed files removed."
    }
}
