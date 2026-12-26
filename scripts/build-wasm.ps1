# Builds the standalone WASM module against the MSFS 2024 SDK LLVM toolchain.
#
#   pwsh -File scripts/build-wasm.ps1 [-Sdk <path>]
#
# SDK lookup order: -Sdk, $env:MSFS2024_SDK, D:\msfs-sdk\MSFS 2024 SDK,
# %LOCALAPPDATA%\MSFS2024SDK-*\MSFS 2024 SDK.
param([string]$Sdk = $env:MSFS2024_SDK)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent

if (-not $Sdk) {
  $candidates = @('D:\msfs-sdk\MSFS 2024 SDK')
  $found = Get-ChildItem "$env:LOCALAPPDATA\MSFS2024SDK-*\MSFS 2024 SDK" -Directory -ErrorAction SilentlyContinue |
    Sort-Object FullName -Descending
  if ($found) { $candidates = @($found[0].FullName) + $candidates }
  foreach ($c in $candidates) {
    if (Test-Path (Join-Path $c 'WASM\llvm\bin\clang-cl.exe')) { $Sdk = $c; break }
  }
}
if (-not $Sdk -or -not (Test-Path (Join-Path $Sdk 'WASM\llvm\bin\clang-cl.exe'))) {
  throw 'MSFS 2024 SDK not found. Set MSFS2024_SDK or pass -Sdk.'
}

$llvm = Join-Path $Sdk 'WASM\llvm\bin'
$sysroot = Join-Path $Sdk 'WASM\wasi-sysroot'
$outDir = Join-Path $root 'build\wasm'
New-Item -ItemType Directory -Force $outDir | Out-Null

$sources = @(
  'core\src\detector.cpp',
  'core\src\json.cpp',
  'core\src\rating.cpp',
  'core\src\record.cpp',
  'core\src\runway.cpp',
  'core\src\store.cpp',
  'sim\src\module.cpp'
)

$cflags = @(
  '--target=wasm32-unknown-wasi', '/std:c++17', '/O2', '/Zc:__cplusplus', '/EHs-c-', '/GR-', '/GS-',
  "/clang:--sysroot=$sysroot", '/clang:-fstack-size-section', '/clang:-mbulk-memory',
  '/clang:-fvisibility=hidden', '/clang:-ffunction-sections', '/clang:-fdata-sections',
  '/clang:-fno-stack-protector', '/clang:-fno-exceptions', '/clang:-fms-extensions',
  '-Werror=return-type', '-Wno-unused-command-line-argument',
  '/D__wasi__', '/D_STRING_H_CPLUSPLUS_98_CONFORMANCE_', '/D_WCHAR_H_CPLUSPLUS_98_CONFORMANCE_',
  '/D_LIBCPP_HAS_NO_THREADS', '/D_WINDLL', '/DNDEBUG',
  "/I$(Join-Path $Sdk 'WASM\include')",
  "/I$(Join-Path $Sdk 'SimConnect SDK\include')",
  "/I$(Join-Path $root 'core\include')",
  "/I$(Join-Path $root 'third_party')"
)

$objs = @()
foreach ($rel in $sources) {
  $src = Join-Path $root $rel
  $obj = Join-Path $outDir (([IO.Path]::GetFileNameWithoutExtension($rel)) + '.o')
  & (Join-Path $llvm 'clang-cl.exe') @cflags /c $src "/Fo$obj"
  if ($LASTEXITCODE) { throw "compile failed: $rel" }
  $objs += $obj
}

$lib = Join-Path $sysroot 'lib\wasm32-wasi'
$wasm = Join-Path $outDir 'la-core.wasm'
& (Join-Path $llvm 'wasm-ld.exe') --no-entry --stack-guard-page --allow-undefined --export-dynamic `
  --export malloc --export free --export __wasm_call_ctors --export-table --export mallinfo `
  --export mchunkit_begin --export mchunkit_next --export get_pages_state --export mark_decommit_pages `
  --export GetSimConnectVersion --export GetExtensionVersion --export GetExtensionVersionBuffer `
  --gc-sections -O3 --strip-debug `
  @objs -L $lib -lc++ -lc++abi -lc (Join-Path $lib 'libclang_rt.builtins-wasm32.a') -lc `
  (Join-Path $Sdk 'WASM\WasmVersions\MSFS_WasmVersions.a') -o $wasm
if ($LASTEXITCODE) { throw 'WASM link failed' }
Write-Host "wasm: $wasm ($((Get-Item $wasm).Length) bytes)"
