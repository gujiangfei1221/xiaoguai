@echo off
setlocal EnableDelayedExpansion

REM XiaoguAI one-click: activate IDF + build + flash + monitor
REM   build_flash.bat
REM   build_flash.bat COM5
REM   build_flash.bat COM5 no

set "IDF_PATH=C:\esp\esp-idf-v5.4.1"
set "IDF_TOOLS_PATH=%USERPROFILE%\.espressif"
set "IDF_PYTHON=%USERPROFILE%\.espressif\python_env\idf5.4_py3.11_env\Scripts"
set "GIT_BIN=C:\Program Files\Git\cmd"

set "PROJECT_DIR=%~dp0"
set "ESP_PORT=%~1"
set "SKIP_MONITOR=%~2"

set "PATH=%IDF_PYTHON%;%GIT_BIN%;%PATH%"
set "IDF_TOOLS_PATH=%IDF_TOOLS_PATH%"

REM --- auto-detect COM port if not specified ---
if "%ESP_PORT%"=="" (
    set "PORT_COUNT=0"
    set "ESP_PORT="
    for /f "tokens=3" %%p in ('reg query HKLM\HARDWARE\DEVICEMAP\SERIALCOMM 2^>nul ^| findstr /i COM') do (
        set /a PORT_COUNT+=1
        set "ESP_PORT=%%p"
        echo [INFO] Found serial port: %%p
    )
    if !PORT_COUNT! equ 0 (
        echo.
        echo [ERROR] No COM port found on this PC.
        echo.
        echo   Compile OK, but flash needs a serial port. Please check:
        echo   1. ESP32 board plugged in with a DATA USB cable ^(not charge-only^)
        echo   2. Device Manager -^> Ports ^(COM and LPT^) shows a COM number
        echo   3. Install USB driver if needed: CH340, CP210x, or USB JTAG
        echo   4. Close other apps using the port ^(Arduino IDE, serial monitor^)
        echo.
        echo   Then run again, or specify port manually:
        echo     build_flash.bat COM5
        echo.
        pause
        exit /b 1
    )
    if !PORT_COUNT! gtr 1 (
        echo.
        echo [WARN] Multiple COM ports found, using last: !ESP_PORT!
        echo        To pick another: build_flash.bat COMx
        echo.
    )
)

echo.
echo ========================================
echo   XiaoguAI build and flash
echo   IDF_PATH : %IDF_PATH%
echo   PROJECT  : %PROJECT_DIR%
echo   PORT     : %ESP_PORT%
echo ========================================
echo.

if not exist "%IDF_PATH%\export.bat" (
    echo [ERROR] export.bat not found: %IDF_PATH%
    pause
    exit /b 1
)
if not exist "%IDF_PYTHON%\python.exe" (
    echo [ERROR] ESP-IDF python not found: %IDF_PYTHON%\python.exe
    pause
    exit /b 1
)

echo [0/3] Activate ESP-IDF...
call "%IDF_PATH%\export.bat"
if errorlevel 1 (
    echo [ERROR] export.bat failed
    pause
    exit /b 1
)

cd /d "%PROJECT_DIR%"

echo.
echo [1/3] Building...
idf.py build
if errorlevel 1 (
    echo [ERROR] build failed
    pause
    exit /b 1
)

echo.
echo [2/3] Build OK: build\xiaoguiai.bin

echo.
echo [3/3] Flash to %ESP_PORT% ...
if /i "%SKIP_MONITOR%"=="no" (
    idf.py -p %ESP_PORT% flash
) else (
    idf.py -p %ESP_PORT% flash monitor
)
if errorlevel 1 (
    echo.
    echo [ERROR] flash failed on %ESP_PORT%
    echo   - Unplug and replug USB, check Device Manager for COM number
    echo   - Try: build_flash.bat COMx   ^(replace x with your port^)
    echo   - Hold BOOT button while connecting if port keeps disappearing
    pause
    exit /b 1
)

endlocal
