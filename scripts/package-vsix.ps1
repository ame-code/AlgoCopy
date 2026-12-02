# Builds a VSIX (a zip with extension.vsixmanifest) so the extension can be
# installed with `code --install-extension`, which also updates the extension
# host cache. Hand-copying a folder into ~/.vscode/extensions is not enough:
# VS Code may mark it obsolete and never load it.
param([string]$Version = "0.1.0", [switch]$NoBundle)
$ErrorActionPreference = "Stop"

$root = Split-Path -Parent $PSScriptRoot
$dist = Join-Path $root "dist"
$stage = Join-Path $dist "vsix"
$ext = Join-Path $root "extensions\vscode"
if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
New-Item -ItemType Directory -Force -Path (Join-Path $stage "extension\lib") | Out-Null

Copy-Item (Join-Path $ext "package.json") (Join-Path $stage "extension")
Copy-Item (Join-Path $ext "extension.js") (Join-Path $stage "extension")
Copy-Item (Join-Path $ext "README.md") (Join-Path $stage "extension")
Copy-Item (Join-Path $ext "lib\expand.js") (Join-Path $stage "extension\lib")

if (-not $NoBundle) {
  # Bundling the CLI makes the extension usable right after install; the CLI
  # looks for clang-resource next to its own executable.
  $bin = Join-Path $stage "extension\bin"
  New-Item -ItemType Directory -Force -Path $bin | Out-Null
  $exe = Join-Path $root "build\algocopy.exe"
  if (-not (Test-Path $exe)) { throw "build\algocopy.exe not found; run scripts\build.bat first" }
  Copy-Item $exe (Join-Path $bin "algocopy.exe")
  $res = Join-Path $root "build\clang-resource"
  if (Test-Path $res) {
    Copy-Item $res $bin -Recurse
    $resDir = Join-Path $bin "clang-resource"
  } else {
    throw "build\clang-resource not found; run scripts\build.bat first"
  }
}

$Utf8NoBom = New-Object System.Text.UTF8Encoding($false)

$contentTypes = @'
<?xml version="1.0" encoding="utf-8"?>
<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types">
  <Default Extension=".json" ContentType="application/json"/>
  <Default Extension=".js" ContentType="application/javascript"/>
  <Default Extension=".md" ContentType="text/markdown"/>
  <Default Extension=".vsixmanifest" ContentType="text/xml"/>
</Types>
'@

$manifest = @"
<?xml version="1.0" encoding="utf-8"?>
<PackageManifest Version="2.0.0" xmlns="http://schemas.microsoft.com/developer/vsx-schema/2011">
  <Metadata>
    <Identity Language="en-US" Id="algocopy" Version="$Version" Publisher="algocopy" />
    <DisplayName>AlgoCopy</DisplayName>
    <Description xml:space="preserve">Expand local headers into a single submit-ready C++ file.</Description>
    <Tags>cpp,competitive-programming</Tags>
    <Properties>
      <Property Id="Microsoft.VisualStudio.Code.Engine" Value="^1.85.0" />
    </Properties>
  </Metadata>
  <Installation>
    <InstallationTarget Id="Microsoft.VisualStudio.Code" />
  </Installation>
  <Dependencies />
  <Assets>
    <Asset Type="Microsoft.VisualStudio.Code.Manifest" Path="extension/package.json" Addressable="true" />
  </Assets>
</PackageManifest>
"@

[System.IO.File]::WriteAllText((Join-Path $stage "[Content_Types].xml"), $contentTypes, $Utf8NoBom)
[System.IO.File]::WriteAllText((Join-Path $stage "extension.vsixmanifest"), $manifest, $Utf8NoBom)

$zip = Join-Path $dist ("algocopy-" + $Version + ".zip")
$vsix = Join-Path $dist ("algocopy-" + $Version + ".vsix")
foreach ($f in @($zip, $vsix)) { if (Test-Path $f) { Remove-Item $f } }
Compress-Archive -Path (Join-Path $stage "*") -DestinationPath $zip
Move-Item $zip $vsix
Write-Host ("vsix " + $vsix)
