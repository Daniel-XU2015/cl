@echo off
REM ============================================================
REM  load_devsign_driver.bat - load the test-signed WDM driver
REM  MUST be run from an Administrator command prompt.
REM ============================================================
setlocal
set DRV_PATH=E:\cl\devsign_wdm.sys
set SVC_NAME=mycl_devsign_wdm

net session >nul 2>&1
if errorlevel 1 (
  echo [ERROR] Administrator privileges required.
  echo Right-click this file -^> Run as administrator.
  exit /b 1
)

echo === 1. Enable test signing mode ===
bcdedit /set testsigning on
if errorlevel 1 (
  echo [WARN] Could not set testsigning (may already be on, or Secure Boot blocks it).
) else (
  echo [OK] testsigning enabled. A REBOOT IS REQUIRED before loading.
  echo      After reboot, run this script again to install/start the driver.
  exit /b 0
)

echo === 2. Remove any previous service ===
sc.exe delete %SVC_NAME% >nul 2>&1

echo === 3. Create kernel driver service ===
sc.exe create %SVC_NAME% type= kernel start= demand binPath= "%DRV_PATH%"
if errorlevel 1 (
  echo [ERROR] sc create failed.
  exit /b 1
)

echo === 4. Start the driver (invokes DriverEntry) ===
sc.exe start %SVC_NAME%
if errorlevel 1 (
  echo [ERROR] sc start failed. Check:
  echo   - testsigning is ON and system was rebooted
  echo   - Secure Boot is OFF
  echo   - the test root certificate is in Trusted Root
  exit /b 1
)

echo === 5. Driver status ===
sc.exe query %SVC_NAME%

echo.
echo [DONE] Driver loaded. To unload later:
echo   sc.exe stop %SVC_NAME% ^&^& sc.exe delete %SVC_NAME%
endlocal
