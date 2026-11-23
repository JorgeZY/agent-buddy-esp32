# Dot-source this file to use the project-local Windows development tools.
$agentProjectRoot = Split-Path -Parent $PSScriptRoot
$agentToolsRoot = Join-Path $agentProjectRoot '.tools'
$agentCompilerRoot = Join-Path $agentToolsRoot 'llvm-mingw-20261104-ucrt-x86_64'
$agentSdlRoot = Join-Path $agentToolsRoot 'SDL2-2.32.10/x86_64-w64-mingw32'
$agentPythonScripts = Join-Path $agentProjectRoot 'bridge/.venv/Scripts'

if (-not (Test-Path -LiteralPath (Join-Path $agentCompilerRoot 'bin/clang.exe')) -or
    -not (Test-Path -LiteralPath (Join-Path $agentPythonScripts 'cmake.exe')) -or
    -not (Test-Path -LiteralPath (Join-Path $agentSdlRoot 'bin/SDL2.dll'))) {
    throw 'Development tools are missing. Run: powershell -ExecutionPolicy Bypass -File tools/setup-dev.ps1'
}

$env:Path = "$agentPythonScripts;$(Join-Path $agentCompilerRoot 'bin');$(Join-Path $agentSdlRoot 'bin');$env:Path"
$env:CC = Join-Path $agentCompilerRoot 'bin/x86_64-w64-mingw32-clang.exe'
$env:CXX = Join-Path $agentCompilerRoot 'bin/x86_64-w64-mingw32-clang++.exe'
$env:CMAKE_GENERATOR = 'Ninja'
$env:SDL2_DIR = Join-Path $agentSdlRoot 'lib/cmake/SDL2'
$env:UV_CACHE_DIR = Join-Path $agentToolsRoot 'uv-cache'
$env:UV_PYTHON_INSTALL_DIR = Join-Path $agentToolsRoot 'python'
$env:PYTHONUTF8 = '1'
$env:PYTHONIOENCODING = 'utf-8'
