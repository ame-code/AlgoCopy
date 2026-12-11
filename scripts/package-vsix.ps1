# Builds a VSIX (a zip with extension.vsixmanifest) so the extension can be
# installed with `code --install-extension`, which also updates the extension
# host cache. Hand-copying a folder into ~/.vscode/extensions is not enough:
# VS Code may mark it obsolete and never load it.
param([string]$Version = "", [switch]$NoBundle)
$ErrorActionPreference = "Stop"

$root = Split-Path -Parent $PSScriptRoot
if (-not $Version) {
  $Version = (Get-Content -Raw (Join-Path $root "version.txt")).Trim()
}
& (Join-Path $PSScriptRoot "check-version.ps1") -Version $Version

$dist = Join-Path $root "dist"
$stage = Join-Path $dist "vsix"
$ext = Join-Path $root "extensions\vscode"
if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
New-Item -ItemType Directory -Force -Path (Join-Path $stage "extension\lib") | Out-Null

Copy-Item (Join-Path $ext "package.json") (Join-Path $stage "extension")
Copy-Item (Join-Path $ext "extension.js") (Join-Path $stage "extension")
Copy-Item (Join-Path $ext "README.md") (Join-Path $stage "extension")
Copy-Item (Join-Path $ext "icon.png") (Join-Path $stage "extension")
Copy-Item (Join-Path $ext "lib\expand.js") (Join-Path $stage "extension\lib")

# 许可证与归属材料：项目 MIT 许可 + 第三方组件许可正文。
# 放在 extension/ 下，用户安装后可在扩展目录内找到；内容取自实际依赖版本。
Copy-Item (Join-Path $root "LICENSE") (Join-Path $stage "extension\LICENSE.txt")
Copy-Item (Join-Path $root "THIRD-PARTY-NOTICES.txt") (Join-Path $stage "extension")
$licenses = Join-Path $root "third_party\licenses"
if (-not (Test-Path $licenses)) {
  throw "third_party\licenses not found; licence texts are required for distribution"
}
$licDest = Join-Path $stage "extension\third_party\licenses"
New-Item -ItemType Directory -Force -Path $licDest | Out-Null
Copy-Item (Join-Path $licenses "*") $licDest -Recurse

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
  <Default Extension=".png" ContentType="image/png"/>
  <Default Extension=".txt" ContentType="text/plain"/>
  <Default Extension=".vsixmanifest" ContentType="text/xml"/>
</Types>
'@

$manifest = @"
<?xml version="1.0" encoding="utf-8"?>
<PackageManifest Version="2.0.0" xmlns="http://schemas.microsoft.com/developer/vsx-schema/2011">
  <Metadata>
    <Identity Language="en-US" Id="algocopy" Version="$Version" Publisher="reed" />
    <DisplayName>AlgoCopy</DisplayName>
    <Description xml:space="preserve">Expand local headers into a single submit-ready C++ file.</Description>
    <Tags>cpp,competitive-programming</Tags>
    <Icon>extension/icon.png</Icon>
    <GalleryFlags>Public</GalleryFlags>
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
    <Asset Type="Microsoft.VisualStudio.Services.Icons.Default" Path="extension/icon.png" Addressable="true" />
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
