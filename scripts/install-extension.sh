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
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "$root/scripts/package-vsix.ps1"
code --install-extension "$root/dist/algocopy-0.1.0.vsix" --force
echo "installed; reload the VS Code window to activate it"
