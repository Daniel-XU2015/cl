@echo off
REM ============================================================
REM  disable_devsign_driver.bat - turn OFF test signing mode
REM  and remove the test driver service.
REM  MUST be run from an Administrator command prompt.
REM ============================================================
setlocal
set SVC_NAME=mycl_devsign_wdm

net session >nul 2>&1
if errorlevel 1 goto NOADMIN

echo === 1. Stop and remove driver service (if present) ===
sc.exe stop %SVC_NAME% >nul 2>&1
sc.exe delete %SVC_NAME% >nul 2>&1
echo [OK] service cleanup done.

echo === 2. Turn OFF testsigning ===
bcdedit /set testsigning off
if errorlevel 1 goto TS_FAIL
echo [OK] testsigning turned off.
echo.
echo [REBOOT REQUIRED] Restart Windows for the change to take effect.
goto END

:TS_FAIL
echo [ERROR] Could not turn off testsigning. Run as Administrator.
goto END

:NOADMIN
echo [ERROR] Administrator privileges required.
echo Right-click this file and choose "Run as administrator".
goto END

:END
endlocal
