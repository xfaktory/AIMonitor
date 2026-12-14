@echo off
setlocal
cd /d "%~dp0"
set "MONITOR=%~dp0..\clineMonitor"

if not exist "%MONITOR%\main.py" (
    echo Cline Monitor not found: "%MONITOR%"
    exit /b 1
)
if not exist ".venv\Scripts\python.exe" (
    echo Create venv first:
    echo   py -m venv .venv
    echo   .venv\Scripts\pip install -r host\requirements.txt
    exit /b 1
)

echo Starting Cline Session Monitor in tray...
start "ClineSessionMonitor" "%MONITOR%\.venv\Scripts\pythonw.exe" "%MONITOR%\main.py" --tray
timeout /t 2 /nobreak >nul

echo Starting USB-CDC bridge (Ctrl+C to stop bridge)...
".venv\Scripts\python.exe" "host\cline_serial_bridge.py" --port auto %*
endlocal
