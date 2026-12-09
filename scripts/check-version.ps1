# 校验版本号在各处一致。唯一的版本来源是仓库根 version.txt；
# CMakeLists 与打包/安装脚本都读它，只有插件 package.json 仍手写版本，因此这里把关。
param([string]$Version = "")

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot

$versionFile = Join-Path $root "version.txt"
if (-not (Test-Path $versionFile)) { throw "version.txt not found at $versionFile" }

$source = (Get-Content -Raw $versionFile).Trim()
if ($source -notmatch '^\d+\.\d+\.\d+$') {
  throw "version.txt must be a plain x.y.z version, got '$source'"
}

$problems = @()

$pkgPath = Join-Path $root "extensions\vscode\package.json"
if (-not (Test-Path $pkgPath)) { throw "extension package.json not found at $pkgPath" }
$pkg = Get-Content -Raw $pkgPath | ConvertFrom-Json
if ($pkg.version -ne $source) {
  $problems += "extensions/vscode/package.json has $($pkg.version)"
}

if ($Version -and $Version -ne $source) {
  $problems += "requested version is $Version"
}

if ($problems.Count -gt 0) {
  throw ("version mismatch against version.txt ($source): " + ($problems -join "; ") +
         ". Update version.txt, extensions/vscode/package.json and the requested version together.")
}

Write-Host ("version " + $source + " ok")