@echo off
setlocal
cd /d "%~dp0.."
if not exist "tools\mycl_ide.exe" (
  powershell -ExecutionPolicy Bypass -File tools\build_toolchain.ps1
)
tools\mycl_ide.exe
endlocal
