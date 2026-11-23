@echo off
setlocal
set "DESK_ROOT=%~dp0"
"%DESK_ROOT%bridge\.venv\Scripts\python.exe" "%DESK_ROOT%bridge\desk_bridge.py" --codex-auto --simulator "%DESK_ROOT%simulator\build\agent-buddy-sim.exe" %*
if errorlevel 1 pause
