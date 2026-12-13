@echo off
sc.exe stop MCLDEL >nul 2>&1
sc.exe delete MCLDEL >nul 2>&1
sc.exe create MCLDEL type= kernel start= demand binPath= E:\cl\force_delete.sys
if errorlevel 1 exit /b 1
sc.exe start MCLDEL
if errorlevel 1 exit /b 1
echo MCLDEL loaded. Run force_delete_ui.exe as administrator.
