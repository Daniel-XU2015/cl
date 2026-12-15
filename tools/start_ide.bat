@echo off
setlocal
cd /d "%~dp0.."
powershell -ExecutionPolicy Bypass -File tools\build_toolchain.ps1 >nul
python tools\ide.py
endlocal
