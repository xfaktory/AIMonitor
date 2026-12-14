@echo off
setlocal
cd /d "%~dp0"
set "MONITOR=%~dp0..\clineMonitor"

if not exist "%MONITOR%\main.py" (
    echo Cline Monitor not found: "%MONITOR%"
    exit /b 1
)

echo Starting Cline Session Monitor in tray (Wi-Fi mode, USB bridge NOT started)...
start "ClineSessionMonitor" "%MONITOR%\.venv\Scripts\pythonw.exe" "%MONITOR%\main.py" --tray
echo.
echo Configure ESP32 over USB in the monitor window: button "WiFi ESP".
echo The dialog auto-detects the board, scans Wi-Fi and sends the server address.
echo After the ESP is connected to Wi-Fi, the USB bridge is no longer needed.
echo.
pause
endlocal
