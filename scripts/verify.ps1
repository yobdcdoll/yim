#requires -Version 5.1
<#
.SYNOPSIS
  Non-GUI verification: core unit tests + service hotword update / validation / rollback checks.

.DESCRIPTION
  Uses only temporary directories, so it does not modify your installed YIM data.
  If no yim_service daemon is running, it also starts a temporary daemon and checks the
  named-pipe IPC (ping/status/refresh/shutdown).

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File scripts\verify.ps1
#>
param(
    [ValidateSet("Release", "Debug")]
    [string]$Config = "Release"
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$outDir = Join-Path $root "build\$Config"
$dataDir = Join-Path $root "data"
$script:checks = 0
$script:failures = 0

function Check([string]$name, [bool]$condition, [string]$detail = "") {
    $script:checks++
    if ($condition) {
        Write-Host "PASS: $name"
    } else {
        $script:failures++
        Write-Host "FAIL: $name $detail" -ForegroundColor Red
    }
}

$testsExe = Join-Path $outDir "yim_core_tests.exe"
$serviceExe = Join-Path $outDir "yim_service.exe"
if (-not (Test-Path $testsExe) -or -not (Test-Path $serviceExe)) {
    Write-Error "Build outputs not found in $outDir. Run scripts\build.ps1 first."
    exit 1
}

Write-Host "== Core unit tests =="
& $testsExe
Check "core_tests exit code" ($LASTEXITCODE -eq 0) "exit=$LASTEXITCODE"

Write-Host ""
Write-Host "== Service hotword update checks (isolated temp data dir) =="
$temp = Join-Path $env:TEMP ("yim_verify_" + [guid]::NewGuid().ToString("N").Substring(0, 8))
New-Item -ItemType Directory -Force -Path $temp | Out-Null
$tempWin = (Resolve-Path $temp).Path

function Invoke-Once([string]$sourcePath) {
    $output = & $serviceExe once --data-dir $tempWin --source-file $sourcePath 2>&1
    $code = $LASTEXITCODE
    $json = $null
    try { $json = ($output -join "`n") | ConvertFrom-Json } catch {}
    return [PSCustomObject]@{ Code = $code; Json = $json; Raw = ($output -join "`n") }
}

function Read-Hotwords {
    $path = Join-Path $temp "hotwords.json"
    if (-not (Test-Path $path)) { return $null }
    return ([System.IO.File]::ReadAllText($path, [System.Text.Encoding]::UTF8) | ConvertFrom-Json)
}

try {
    Copy-Item (Join-Path $dataDir "base_dict.json") (Join-Path $temp "base_dict.json") -Force
    if (Test-Path (Join-Path $dataDir "base_dict.tsv")) { Copy-Item (Join-Path $dataDir "base_dict.tsv") (Join-Path $temp "base_dict.tsv") -Force }
    Copy-Item (Join-Path $dataDir "hotwords.seed.json") (Join-Path $temp "hotwords.seed.json") -Force
    Copy-Item (Join-Path $dataDir "hotwords.seed.json") (Join-Path $temp "hotwords.json") -Force

    $v2 = Join-Path $dataDir "hotwords.v2.sample.json"
    $r1 = Invoke-Once $v2
    Check "v2 update exit code 0" ($r1.Code -eq 0) "exit=$($r1.Code) raw=$($r1.Raw)"
    Check "v2 update ok=true" ($r1.Json -and $r1.Json.ok -eq $true)
    Check "v2 update actually wrote file" ($r1.Json -and $r1.Json.updated -eq $true)
    Check "v2 version reported" ($r1.Json -and [int]$r1.Json.hotword_version -eq 2)
    $hw = Read-Hotwords
    Check "hotwords.json version=2" ($hw -and [int]$hw.version -eq 2)
    $keys = @($hw.entries | ForEach-Object { $_.pinyin })
    Check "new hotword citywalk present" ($keys -contains "citywalk")
    Check "new hotword qingxu present" ($keys -contains "qingxu")
    Check "service.state.json written" (Test-Path (Join-Path $temp "service.state.json"))

    $r2 = Invoke-Once $v2
    Check "same version is a no-op (exit 0, updated=false)" ($r2.Code -eq 0 -and $r2.Json -and $r2.Json.updated -eq $false)

    $r3 = Invoke-Once (Join-Path $temp "hotwords.seed.json")
    $hw3 = Read-Hotwords
    Check "older v1 feed does not downgrade v2" ($r3.Code -eq 0 -and $r3.Json -and $r3.Json.updated -eq $false -and [int]$hw3.version -eq 2)

    # Invalid feed (schema mismatch) must fail without touching the current snapshot.
    $badFeed = Join-Path $temp "bad_feed.json"
    [System.IO.File]::WriteAllText($badFeed, '{"schema":2,"version":99,"entries":[{"pinyin":"test","word":"x","weight":1}]}')
    $r4 = Invoke-Once $badFeed
    $hw4 = Read-Hotwords
    Check "invalid feed exit code 2" ($r4.Code -eq 2) "exit=$($r4.Code)"
    Check "invalid feed ok=false" ($r4.Json -and $r4.Json.ok -eq $false)
    Check "invalid feed kept v2 snapshot" ($hw4 -and [int]$hw4.version -eq 2)

    # Missing source file must fail cleanly.
    $r5 = Invoke-Once (Join-Path $temp "does_not_exist.json")
    Check "missing feed fails cleanly" ($r5.Code -eq 2 -and $r5.Json -and $r5.Json.ok -eq $false)

    Write-Host ""
    Write-Host "== Named-pipe IPC =="
    $ping = & $serviceExe ping 2>$null
    if ($LASTEXITCODE -eq 0 -and ($ping -join "") -match '"ok":true') {
        Write-Host "PASS: running yim_service answered ping over named pipe"
        $script:checks++
    } else {
        Write-Host "No running service detected; starting temporary daemon..."
        $proc = Start-Process -FilePath $serviceExe -ArgumentList @("run", "--data-dir", $tempWin, "--source-file", $v2, "--interval", "2") -PassThru -WindowStyle Hidden
        try {
            $started = $false
            for ($i = 0; $i -lt 25; $i++) {
                Start-Sleep -Milliseconds 200
                $p = & $serviceExe ping 2>$null
                if ($LASTEXITCODE -eq 0 -and ($p -join "") -match '"ok":true') { $started = $true; break }
            }
            Check "temporary daemon started and answered ping" $started
            if ($started) {
                $status = (& $serviceExe status 2>$null) -join ""
                Check "IPC status reports service" ($status -match '"service":"yim_service"')
                $refresh = (& $serviceExe refresh 2>$null) -join ""
                Check "IPC refresh succeeds" ($LASTEXITCODE -eq 0 -and $refresh -match '"refresh_ok":true')
            }
        } finally {
            try { & $serviceExe shutdown 2>$null | Out-Null } catch {}
            Start-Sleep -Milliseconds 500
            if (-not $proc.HasExited) { Stop-Process -Id $proc.Id -Force -ErrorAction SilentlyContinue }
        }
    }

    Write-Host ""
    Write-Host "== Boundary checks =="
    # Ensure the TIP DLL imports no networking DLLs (networking stays in yim_service.exe).
    $dllBytes = [System.IO.File]::ReadAllBytes((Join-Path $outDir "YimIme.dll"))
    $ascii = [System.Text.Encoding]::ASCII.GetString($dllBytes)
    Check "YimIme.dll does not import winhttp.dll" (-not ($ascii -match '(?i)winhttp\.dll'))
    Check "YimIme.dll does not import ws2_32.dll" (-not ($ascii -match '(?i)ws2_32\.dll'))
    Check "YimIme.dll does not import wininet.dll" (-not ($ascii -match '(?i)wininet\.dll'))
} finally {
    Remove-Item -Path $temp -Recurse -Force -ErrorAction SilentlyContinue
}

Write-Host ""
Write-Host "$($script:checks) checks, $($script:failures) failures"
if ($script:failures -gt 0) { exit 1 }
exit 0
