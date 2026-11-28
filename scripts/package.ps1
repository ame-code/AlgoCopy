# Packages a release zip: CLI + clang builtin headers + the VS Code extension.
param([string]$Version = "0.1.0")
$ErrorActionPreference = "Stop"

$root = Split-Path -Parent $PSScriptRoot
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
& powershell.exe -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot "package-vsix.ps1") -Version $Version
$vsix = Join-Path $dist ("algocopy-" + $Version + ".vsix")
if (Test-Path $vsix) { Copy-Item $vsix (Join-Path $stage ("vscode-algocopy-" + $Version + ".vsix")) }
Copy-Item (Join-Path $root "README.md") $stage
Copy-Item (Join-Path $root "FEATURES.md") $stage
Copy-Item -Recurse (Join-Path $root "docs") (Join-Path $stage "docs")

$zip = Join-Path $dist ("algocopy-" + $Version + "-win64.zip")
if (Test-Path $zip) { Remove-Item $zip }
Compress-Archive -Path (Join-Path $stage "*") -DestinationPath $zip
Write-Host ("packaged " + $zip)
