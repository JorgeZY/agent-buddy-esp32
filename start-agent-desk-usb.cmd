@echo off
setlocal
set "DESK_ROOT=%~dp0"
"%DESK_ROOT%bridge\.venv\Scripts\python.exe" "%DESK_ROOT%bridge\desk_bridge.py" --serial-port COM3 --codex-auto %*
exit /b %errorlevel%
