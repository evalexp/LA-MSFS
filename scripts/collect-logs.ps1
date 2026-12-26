# Collects LA-MSFS diagnostics, history and CSV exports into a zip on the Desktop.
#
#   pwsh -File scripts/collect-logs.ps1
#   pwsh -File scripts/collect-logs.ps1 -OutDir "D:\temp\la-logs"
param([string]$OutDir)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
if (-not $OutDir) {
  $desktop = [Environment]::GetFolderPath('Desktop')
  $stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
  $OutDir = Join-Path $desktop "LA-MSFS-logs-$stamp"
}
New-Item -ItemType Directory -Force $OutDir | Out-Null

$wasmRoots = @(
  (Join-Path $env:LOCALAPPDATA 'Packages\Microsoft.Limitless_8wekyb3d8bbwe\LocalState\WASM\MSFS2020'),
  (Join-Path $env:LOCALAPPDATA 'Packages\Microsoft.Limitless_8wekyb3d8bbwe\LocalState\WASM\MSFS2024'),
  (Join-Path $env:APPDATA 'Microsoft Flight Simulator 2024\WASM\MSFS2020'),
  (Join-Path $env:APPDATA 'Microsoft Flight Simulator 2024\WASM\MSFS2024')
) | Where-Object { Test-Path $_ }

$copied = 0
foreach ($rootDir in $wasmRoots) {
  $files = Get-ChildItem $rootDir -Recurse -File -ErrorAction SilentlyContinue |
    Where-Object { $_.Name -like 'la-diagnostics.log*' -or $_.Name -like 'landings.jsonl*' -or $_.Name -like 'la-export-*.csv' }
  foreach ($f in $files) {
    $rel = $f.FullName.Substring($rootDir.Length).TrimStart('\', '/')
    $dest = Join-Path $OutDir $rel
    New-Item -ItemType Directory -Force (Split-Path $dest -Parent) | Out-Null
    # Read/write bytes so EFS-encrypted source files do not fail on another volume.
    [IO.File]::WriteAllBytes($dest, [IO.File]::ReadAllBytes($f.FullName))
    $copied++
  }
}

$community = @(
  (Join-Path $env:LOCALAPPDATA 'Packages\Microsoft.Limitless_8wekyb3d8bbwe\LocalCache\Packages\Community2024\LA-MSFS'),
  (Join-Path $env:APPDATA 'Microsoft Flight Simulator 2024\Packages\Community2024\LA-MSFS')
) | Where-Object { Test-Path $_ } | Select-Object -First 1
if ($community) {
  foreach ($name in @('manifest.json', 'layout.json')) {
    $src = Join-Path $community $name
    if (Test-Path $src) {
      [IO.File]::WriteAllBytes((Join-Path $OutDir $name), [IO.File]::ReadAllBytes($src))
      $copied++
    }
  }
}

if ($copied -eq 0) {
  Write-Host "No LA-MSFS files found. Looked under: $($wasmRoots -join '; ')"
  Write-Host 'Launch the sim once with the package installed, then run this script again.'
  exit 1
}

$zip = "$OutDir.zip"
if (Test-Path $zip) { Remove-Item -Force $zip }
Compress-Archive -Path (Join-Path $OutDir '*') -DestinationPath $zip
Write-Host "collected $copied file(s)"
Write-Host "zip: $zip"
