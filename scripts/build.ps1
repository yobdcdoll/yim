#requires -Version 5.1
<#
.SYNOPSIS
  Configure, build and test YIM (x64 preferred).

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File scripts\build.ps1
  powershell -ExecutionPolicy Bypass -File scripts\build.ps1 -Config Debug -Clean
  powershell -ExecutionPolicy Bypass -File scripts\build.ps1 -SkipTests
#>
param(
    [ValidateSet("x64", "Win32")]
    [string]$Arch = "x64",
    [ValidateSet("Debug", "Release")]
    [string]$Config = "Release",
    [switch]$Clean,
    [switch]$SkipTests
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$buildDir = Join-Path $root "build"

function Find-CMake {
    if ($env:YIM_CMAKE -and (Test-Path $env:YIM_CMAKE)) { return $env:YIM_CMAKE }
    $cmd = Get-Command cmake.exe -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    $vswhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
    if (Test-Path $vswhere) {
        $installs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
        foreach ($install in $installs) {
            $candidate = Join-Path $install "Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
            if (Test-Path $candidate) { return $candidate }
        }
    }
    return $null
}

$cmake = Find-CMake
if (-not $cmake) {
    throw "CMake was not found. Install Visual Studio 2022 Build Tools with the MSVC C++ workload (includes CMake), or install CMake 3.20+ and add it to PATH."
}
$ctest = Join-Path (Split-Path -Parent $cmake) "ctest.exe"
if (-not (Test-Path $ctest)) {
    $ctestCmd = Get-Command ctest.exe -ErrorAction SilentlyContinue
    if ($ctestCmd) { $ctest = $ctestCmd.Source }
}

Write-Host "YIM build"
Write-Host "  root:    $root"
Write-Host "  cmake:   $cmake"
Write-Host "  arch:    $Arch"
Write-Host "  config:  $Config"

if ($Clean -and (Test-Path $buildDir)) {
    Write-Host "Removing $buildDir"
    Remove-Item $buildDir -Recurse -Force
}

& $cmake -S $root -B $buildDir -G "Visual Studio 17 2022" -A $Arch
if ($LASTEXITCODE -ne 0) { throw "CMake configure failed with exit code $LASTEXITCODE" }

& $cmake --build $buildDir --config $Config
if ($LASTEXITCODE -ne 0) { throw "Build failed with exit code $LASTEXITCODE" }

if (-not $SkipTests) {
    if (-not (Test-Path $ctest)) { throw "ctest.exe not found next to CMake; re-run with -SkipTests or fix PATH." }
    & $ctest --test-dir $buildDir -C $Config --output-on-failure
    if ($LASTEXITCODE -ne 0) { throw "Tests failed with exit code $LASTEXITCODE" }
}

$outDir = Join-Path $buildDir $Config
Write-Host ""
Write-Host "Build complete. Outputs in $outDir :"
Write-Host "  YimIme.dll       - x64 TSF text service (TIP)"
Write-Host "  yim_service.exe  - background hotword updater + IPC server"
Write-Host "  yim_tipctl.exe   - profile activation/diagnostic helper"
Write-Host "  yim_core_tests.exe"
Write-Host ""
Write-Host "Next: run scripts\register.ps1 from an elevated PowerShell."
