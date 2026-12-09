#!/usr/bin/env bash
# Installs the extension from a VSIX (a copied folder can be marked obsolete).
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
if [ ! -f "$root/build/algocopy.exe" ] && [ ! -f "$root/build/algocopy" ]; then
  echo "build/algocopy not found; run scripts/build.bat first" >&2
  exit 1
fi
if ! command -v code >/dev/null 2>&1; then
  echo "the 'code' CLI is not on PATH; enable it from VS Code's command palette" >&2
  exit 1
fi
# 优先用 PowerShell 7；没有 pwsh 时才回退到 Windows PowerShell。
psh=pwsh
command -v pwsh >/dev/null 2>&1 || psh=powershell.exe
"$psh" -NoProfile -ExecutionPolicy Bypass -File "$root/scripts/package-vsix.ps1"
version=$(tr -d '[:space:]' < "$root/version.txt")
code --install-extension "$root/dist/algocopy-$version.vsix" --force
echo "installed; reload the VS Code window to activate it"
