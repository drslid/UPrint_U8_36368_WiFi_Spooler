@echo off
setlocal
cd /d "%~dp0"
where py.exe >nul 2>nul
if errorlevel 1 (
    python tools\serve_installer.py --port 0
) else (
    py -3 tools\serve_installer.py --port 0
)
if errorlevel 1 pause
