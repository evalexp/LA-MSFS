# Assembles the Community package in dist\LA-MSFS and a release zip.
#
#   pwsh -File scripts/package.ps1                 # UI + WASM + package
#   pwsh -File scripts/package.ps1 -SkipWasm       # reuse build\wasm\la-core.wasm
#   pwsh -File scripts/package.ps1 -RebuildSpb     # recompiles the panel .spb
param(
  [switch]$SkipUi,
  [switch]$SkipWasm,
  [switch]$RebuildSpb,
  [string]$Sdk = $env:MSFS2024_SDK
)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$pkgName = 'LA-MSFS'
$dist = Join-Path $root "dist\$pkgName"
$uiBuild = Join-Path $root 'build\ui'
$wasm = Join-Path $root 'build\wasm\la-core.wasm'
$spb = Join-Path $root 'package\prebuilt\InGamePanels\la-msfs-panel.spb'

if (-not $Sdk) {
  foreach ($c in @('D:\msfs-sdk\MSFS 2024 SDK') + @(Get-ChildItem "$env:LOCALAPPDATA\MSFS2024SDK-*\MSFS 2024 SDK" -Directory -ErrorAction SilentlyContinue | Sort-Object FullName -Descending | ForEach-Object { $_.FullName })) {
    if (Test-Path (Join-Path $c 'Tools\bin\fspackagetool.exe')) { $Sdk = $c; break }
  }
}

if (-not $SkipUi) {
  Push-Location (Join-Path $root 'ui')
  try {
    if (-not (Test-Path 'node_modules')) { npm ci --no-audit --no-fund }
    npm run build
    if ($LASTEXITCODE) { throw 'UI build failed' }
  } finally { Pop-Location }
}

if (-not $SkipWasm) {
  & (Join-Path $PSScriptRoot 'build-wasm.ps1') -Sdk $Sdk
}

if ($RebuildSpb) {
  if (-not $Sdk) { throw 'MSFS SDK not found; cannot rebuild the panel .spb' }
  Write-Host 'Rebuilding SPB with the SDK. This launches MSFS 2024.'
  Push-Location (Join-Path $root 'package\panel')
  try {
    & (Join-Path $Sdk 'Tools\bin\fspackagetool.exe') (Join-Path $root 'package\panel\la-panel-spb.xml') -nopause -rebuild
    if ($LASTEXITCODE) {
      throw "fspackagetool exited with code $LASTEXITCODE. Inspect package\panel\_Temp\_RPTErrors.xml and package\panel\Packages. The prebuilt SPB has been left unchanged."
    }
    Copy-Item (Join-Path $root 'package\panel\Packages\la-msfs-panel\InGamePanels\la-msfs-panel.spb') $spb -Force
  } finally {
    Pop-Location
  }
  Remove-Item -Recurse -Force (Join-Path $root 'package\panel\Packages') -ErrorAction SilentlyContinue
  Remove-Item -Recurse -Force (Join-Path $root 'package\panel\_Temp') -ErrorAction SilentlyContinue
}

foreach ($required in @($wasm, $spb, (Join-Path $uiBuild 'panel.js'), (Join-Path $uiBuild 'panel.css'))) {
  if (-not (Test-Path $required)) { throw "missing build artifact: $required" }
}

if (Test-Path $dist) { Remove-Item -Recurse -Force $dist }
New-Item -ItemType Directory -Force $dist | Out-Null
New-Item -ItemType Directory -Force (Join-Path $dist 'InGamePanels') | Out-Null
New-Item -ItemType Directory -Force (Join-Path $dist 'modules') | Out-Null
New-Item -ItemType Directory -Force (Join-Path $dist 'html_ui\InGamePanels\LA-MSFS') | Out-Null
New-Item -ItemType Directory -Force (Join-Path $dist 'html_ui\icons\toolbar') | Out-Null

Copy-Item (Join-Path $root 'package\manifest.json') (Join-Path $dist 'manifest.json') -Force
Copy-Item $spb (Join-Path $dist 'InGamePanels\la-msfs-panel.spb') -Force
Copy-Item $wasm (Join-Path $dist 'modules\la-core.wasm') -Force
Copy-Item (Join-Path $root 'package\static\html_ui\InGamePanels\LA-MSFS\Panel.html') (Join-Path $dist 'html_ui\InGamePanels\LA-MSFS\Panel.html') -Force
Copy-Item (Join-Path $root 'package\static\html_ui\InGamePanels\LA-MSFS\panel-boot.js') (Join-Path $dist 'html_ui\InGamePanels\LA-MSFS\panel-boot.js') -Force
Copy-Item (Join-Path $uiBuild 'panel.js') (Join-Path $dist 'html_ui\InGamePanels\LA-MSFS\panel.js') -Force
Copy-Item (Join-Path $uiBuild 'panel.css') (Join-Path $dist 'html_ui\InGamePanels\LA-MSFS\panel.css') -Force
Copy-Item (Join-Path $root 'package\static\html_ui\icons\toolbar\ICON_TOOLBAR_LA_MSFS.svg') (Join-Path $dist 'html_ui\icons\toolbar\ICON_TOOLBAR_LA_MSFS.svg') -Force

# layout.json: every file except manifest.json and layout.json itself.
$entries = Get-ChildItem $dist -Recurse -File |
  Where-Object { $_.Name -notin @('layout.json', 'manifest.json') } |
  Sort-Object FullName |
  ForEach-Object {
    [ordered]@{
      path = $_.FullName.Substring($dist.Length + 1).Replace('\', '/')
      size = $_.Length
      date = $_.LastWriteTimeUtc.ToFileTimeUtc()
    }
  }
$layout = [ordered]@{ content = @($entries) } | ConvertTo-Json -Depth 4
[IO.File]::WriteAllText((Join-Path $dist 'layout.json'), $layout, (New-Object Text.UTF8Encoding $false))

$version = (Get-Content (Join-Path $root 'package\manifest.json') -Raw | ConvertFrom-Json).package_version
$zip = Join-Path $root "dist\$pkgName-v$version.zip"
if (Test-Path $zip) { Remove-Item -Force $zip }
Compress-Archive -Path $dist -DestinationPath $zip
Write-Host "package: $dist"
Write-Host "release: $zip"
