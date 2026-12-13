@echo off
REM ============================================================
REM  load_devsign_driver.bat - load the test-signed WDM driver
REM  MUST be run from an Administrator command prompt.
REM  NOTE: test signing must be ON and the PC rebooted once first.
REM        (bcdedit /set testsigning on  ->  reboot)
REM ============================================================
setlocal
set DRV_PATH=E:\cl\devsign_wdm.sys
set SVC_NAME=mycl_devsign_wdm

net session >nul 2>&1
if errorlevel 1 goto NOADMIN

if not exist "%DRV_PATH%" goto NODRV

echo === 1. Remove any previous service ===
sc.exe delete %SVC_NAME% >nul 2>&1

echo === 2. Create kernel driver service ===
sc.exe create %SVC_NAME% type= kernel start= demand binPath= "%DRV_PATH%"
if errorlevel 1 goto CREATE_FAIL

echo === 3. Start the driver - this invokes DriverEntry ===
sc.exe start %SVC_NAME%
if errorlevel 1 goto START_FAIL

echo === 4. Driver status ===
sc.exe query %SVC_NAME%
echo.
echo [DONE] Driver loaded successfully.
echo To unload later, run as Administrator:
echo   sc.exe stop %SVC_NAME%   then   sc.exe delete %SVC_NAME%
goto END

:CREATE_FAIL
echo [ERROR] sc create failed. Run as Administrator.
goto END

:START_FAIL
echo [ERROR] sc start failed. Usually one of:
echo   - PC was NOT rebooted after  bcdedit /set testsigning on
echo   - Secure Boot is still enabled
echo   - test root certificate missing from Trusted Root
echo Check status with:  sc.exe query %SVC_NAME%
goto END

:NOADMIN
echo [ERROR] Administrator privileges required.
echo Right-click this file and choose "Run as administrator".
goto END

:NODRV
echo [ERROR] Driver file not found: %DRV_PATH%
goto END

:END
endlocal
