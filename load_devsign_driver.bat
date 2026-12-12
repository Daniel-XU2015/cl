@echo off
REM ============================================================
REM  load_devsign_driver.bat - load the test-signed WDM driver
REM  MUST be run from an Administrator command prompt.
REM ============================================================
setlocal
set DRV_PATH=E:\cl\devsign_wdm.sys
set SVC_NAME=mycl_devsign_wdm

net session >nul 2>&1
if errorlevel 1 goto NOADMIN

echo === 1. Check test signing mode ===
bcdedit /get {current} > "%TEMP%\mycl_bcd.txt" 2>nul
findstr /i /c:"testsigning           Yes" "%TEMP%\mycl_bcd.txt" >nul
if not errorlevel 1 goto TS_ON
findstr /i /c:"testsigning Yes" "%TEMP%\mycl_bcd.txt" >nul
if not errorlevel 1 goto TS_ON

echo [INFO] testsigning is OFF, enabling it now...
bcdedit /set testsigning on
if errorlevel 1 goto TS_FAIL
echo [OK] testsigning enabled.
echo.
echo [REBOOT REQUIRED] Please restart Windows, then run this script again.
goto END

:TS_ON
echo [OK] testsigning is already ON.
goto INSTALL

:TS_FAIL
echo [ERROR] Could not enable testsigning. Secure Boot may be blocking it.
echo         Disable Secure Boot in BIOS/UEFI, then run as Administrator again.
goto END

:INSTALL
echo === 2. Remove any previous service ===
sc.exe delete %SVC_NAME% >nul 2>&1

echo === 3. Create kernel driver service ===
sc.exe create %SVC_NAME% type= kernel start= demand binPath= "%DRV_PATH%"
if errorlevel 1 goto CREATE_FAIL

echo === 4. Start the driver - this invokes DriverEntry ===
sc.exe start %SVC_NAME%
if errorlevel 1 goto START_FAIL

echo === 5. Driver status ===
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
echo [ERROR] sc start failed. Possible causes:
echo   - system was not rebooted after enabling testsigning
echo   - Secure Boot is still on
echo   - test root certificate missing from Trusted Root
echo Run this to diagnose:  sc.exe query %SVC_NAME%
goto END

:NOADMIN
echo [ERROR] Administrator privileges required.
echo Right-click this file and choose "Run as administrator".
goto END

:END
endlocal
