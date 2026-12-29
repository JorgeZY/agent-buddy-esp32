@echo off
setlocal
set "DESK_BRIDGE=%~dp0"
where.exe /q claude
if errorlevel 1 (
    if not exist "%DESK_BRIDGE%..\.tools\claude-code\node_modules\.bin\claude.cmd" (
        echo Claude Code CLI was not found. See docs\claude-code-live.md. >&2
        exit /b 1
    )
    set "PATH=%DESK_BRIDGE%..\.tools\claude-code\node_modules\.bin;%PATH%"
)
rem Claude hooks now belong to the installed desk@agent-desk plugin.
call claude %*
