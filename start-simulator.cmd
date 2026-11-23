@echo off
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0simulator\scripts\run.ps1" %*
if errorlevel 1 pause
