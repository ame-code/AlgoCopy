@echo off
rem Installs the VS Code extension from a VSIX. Copying a folder into
rem ~/.vscode/extensions is not enough: VS Code may mark it obsolete and skip it.
setlocal
set ROOT=%~dp0..
if not exist "%ROOT%\build\algocopy.exe" (
  echo build\algocopy.exe not found; run scripts\build.bat first
  exit /b 1
)
where code >nul 2>nul
if errorlevel 1 (
  echo The 'code' command is not on PATH. Open VS Code, run
  echo   Shell Command: Install 'code' command in PATH
  echo then retry this script.
  exit /b 1
)
rem 优先用 PowerShell 7；机器上没有 pwsh 时才回退到 Windows PowerShell 5.1。
where pwsh >nul 2>nul
if errorlevel 1 (
  set "PSH=powershell"
) else (
  set "PSH=pwsh"
)
"%PSH%" -NoProfile -ExecutionPolicy Bypass -File "%ROOT%\scripts\package-vsix.ps1" || exit /b 1
call code --install-extension "%ROOT%\dist\algocopy-0.1.0.vsix" --force
echo.
echo Installed. Reload the VS Code window (Ctrl+Shift+P -^> Developer: Reload Window).
endlocal
