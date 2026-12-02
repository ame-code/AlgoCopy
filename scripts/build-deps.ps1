# Builds the zlib and zstd static libraries that LLVMSupport needs.
# Must be run from an MSVC environment (vcvars64.bat).
#
#   pwsh scripts/build-deps.ps1 [-CacheDir D:/llvm23/dl]
param(
  [string]$CacheDir = "$PSScriptRoot/../third_party/cache",
  [string]$ZLIB_VERSION = "1.3.1",
  [string]$ZSTD_VERSION = "1.5.7"
)

$ErrorActionPreference = "Stop"
$root = Resolve-Path "$PSScriptRoot/.."
$dist = Join-Path $root "third_party/dist"
$zp   = Join-Path $root "third_party/zstd"
New-Item -ItemType Directory -Force -Path $CacheDir, $dist, $zp | Out-Null

function Get-Cached([string]$url, [string]$name) {
  $dest = Join-Path $CacheDir $name
  if (-not (Test-Path $dest)) { Write-Host "downloading $url"; Invoke-WebRequest -Uri $url -OutFile $dest }
  return $dest
}

# --- zlib ---------------------------------------------------------------
$zlibZip = Get-Cached "https://github.com/madler/zlib/releases/download/v$ZLIB_VERSION/zlib131.zip" "zlib-$ZLIB_VERSION.zip"
$zlibDir = Join-Path $CacheDir "zlib-$ZLIB_VERSION"
if (-not (Test-Path $zlibDir)) { Expand-Archive -Path $zlibZip -DestinationPath $CacheDir -Force }
Push-Location $zlibDir
nmake -nologo -f win32/Makefile.msc zlib.lib
if ($LASTEXITCODE -ne 0) { throw "zlib build failed" }
Copy-Item zlib.lib (Join-Path $dist "zlib.lib") -Force
Pop-Location

# --- zstd --------------------------------------------------------------
$zstdTar = Get-Cached "https://github.com/facebook/zstd/releases/download/v$ZSTD_VERSION/zstd-$ZSTD_VERSION.tar.gz" "zstd-$ZSTD_VERSION.tar.gz"
$zstdDir = Join-Path $CacheDir "zstd-$ZSTD_VERSION"
if (-not (Test-Path $zstdDir)) {
  tar -xzf $zstdTar -C $CacheDir
  if ($LASTEXITCODE -ne 0) { throw "zstd extract failed" }
}
$out = Join-Path $zstdDir "out-msvc"
New-Item -ItemType Directory -Force -Path $out | Out-Null
Push-Location $zstdDir
cl /nologo /c /MT /O2 /DZSTD_MULTITHREAD /Fo"out-msvc\\" lib/compress/*.c lib/decompress/*.c lib/dictBuilder/*.c lib/common/*.c
if ($LASTEXITCODE -ne 0) { throw "zstd compile failed" }
lib /nologo /out:"out-msvc/zstd.lib" out-msvc/*.obj
if ($LASTEXITCODE -ne 0) { throw "zstd lib failed" }
Copy-Item "out-msvc/zstd.lib" (Join-Path $dist "zstd.lib") -Force
Pop-Location

New-Item -ItemType Directory -Force -Path (Join-Path $zp "include") | Out-Null
Copy-Item (Join-Path $zstdDir "lib/*.h") (Join-Path $zp "include") -Force

Write-Host "OK: $dist/zlib.lib, $dist/zstd.lib"
