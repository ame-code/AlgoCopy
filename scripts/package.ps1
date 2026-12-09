# Packages a release zip: CLI + clang builtin headers + the VS Code extension.
param([string]$Version = "")
$ErrorActionPreference = "Stop"

$root = Split-Path -Parent $PSScriptRoot
if (-not $Version) {
  $Version = (Get-Content -Raw (Join-Path $root "version.txt")).Trim()
}
& (Join-Path $PSScriptRoot "check-version.ps1") -Version $Version

$exe = Join-Path $root "build\algocopy.exe"
if (-not (Test-Path $exe)) { throw "build\algocopy.exe not found; run scripts\build.bat first" }

$stage = Join-Path $root "dist\algocopy"
$dist = Join-Path $root "dist"
if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
New-Item -ItemType Directory -Force -Path $stage | Out-Null

Copy-Item $exe $stage
$resource = Join-Path $root "build\clang-resource"
if (Test-Path $resource) { Copy-Item -Recurse $resource (Join-Path $stage "clang-resource") }
# Ship the packaged VSIX, not a bare folder: VS Code marks hand-copied folders
# as obsolete and refuses to load them.
# 直接在当前进程里调用，不再启动子 PowerShell：省掉「用 5.1 还是 7」的选择，
# 也避免子进程失败时被静默忽略（原写法不检查 $LASTEXITCODE）。
& (Join-Path $PSScriptRoot "package-vsix.ps1") -Version $Version
$vsix = Join-Path $dist ("algocopy-" + $Version + ".vsix")
if (Test-Path $vsix) { Copy-Item $vsix (Join-Path $stage ("vscode-algocopy-" + $Version + ".vsix")) }
Copy-Item (Join-Path $root "README.md") $stage
Copy-Item (Join-Path $root "FEATURES.md") $stage
Copy-Item -Recurse (Join-Path $root "docs") (Join-Path $stage "docs")

# 许可证与归属材料：项目 MIT 许可 + 第三方组件许可正文（取自实际依赖版本）。
Copy-Item (Join-Path $root "LICENSE") $stage
Copy-Item (Join-Path $root "THIRD-PARTY-NOTICES.txt") $stage
$licenses = Join-Path $root "third_party\licenses"
if (-not (Test-Path $licenses)) {
  throw "third_party\licenses not found; licence texts are required for distribution"
}
$licDest = Join-Path $stage "third_party\licenses"
New-Item -ItemType Directory -Force -Path $licDest | Out-Null
Copy-Item (Join-Path $licenses "*") $licDest -Recurse

$zip = Join-Path $dist ("algocopy-" + $Version + "-win64.zip")
if (Test-Path $zip) { Remove-Item $zip }
Compress-Archive -Path (Join-Path $stage "*") -DestinationPath $zip
Write-Host ("packaged " + $zip)
