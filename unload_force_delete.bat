@echo off
sc.exe stop MCLDEL
if errorlevel 1 exit /b 1
sc.exe delete MCLDEL
echo MCLDEL unloaded and service removed.
