# Copies dist\LA-MSFS into the MSFS 2024 Community2024 folder.
#
#   pwsh -File scripts/install.ps1 -CommunityDir "D:\MSFS\Community2024"
#
# The Community folder can also be supplied through $env:MSFS2024_COMMUNITY.
param([string]$CommunityDir = $env:MSFS2024_COMMUNITY)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$src = Join-Path $root 'dist\LA-MSFS'

if (-not (Test-Path $src)) { throw "package not found at $src; run scripts/package.ps1 first" }
if (-not $CommunityDir) {
  # MSFS 2024 loads both Community and Community2024, but native 2024 packages
  # belong in Community2024 (see the SDK VFS documentation).
  $candidates = @(
    (Join-Path $env:LOCALAPPDATA 'Packages\Microsoft.Limitless_8wekyb3d8bbwe\LocalCache\Packages\Community2024'),
    (Join-Path $env:APPDATA 'Microsoft Flight Simulator 2024\Packages\Community2024')
  )
  foreach ($c in $candidates) {
    if (Test-Path $c) { $CommunityDir = $c; break }
  }
}
if (-not $CommunityDir) {
  throw 'Community2024 folder not found. Pass -CommunityDir (or set MSFS2024_COMMUNITY). In MSFS 2024 open Dev Mode > Tools > Virtual File System > Open Community 2024 Folder to find it.'
}
if (-not (Test-Path $CommunityDir)) { throw "Community folder not found: $CommunityDir" }

$dst = Join-Path $CommunityDir 'LA-MSFS'
if (Test-Path $dst) { Remove-Item -Recurse -Force $dst }
Copy-Item -Recurse -Force $src $dst
Write-Host "installed: $dst"
Write-Host 'Restart Microsoft Flight Simulator 2024 and keep the Landing Analysis toolbar icon enabled.'
