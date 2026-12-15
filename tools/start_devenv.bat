@echo off
setlocal
cd /d "%~dp0.."
if not exist "tools\devenv.exe" (
  powershell -ExecutionPolicy Bypass -File tools\build_toolchain.ps1
)
start "" "tools\devenv.exe"
endlocal
