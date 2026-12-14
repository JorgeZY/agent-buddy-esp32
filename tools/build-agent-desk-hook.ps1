# Build the Claude client with the project's LLVM-MinGW toolchain.
param([string]$OutputDirectory, [string]$Compiler)
$ErrorActionPreference = 'Stop'
if ($env:OS -ne 'Windows_NT') { throw 'Build AgentDeskHook.exe on Windows x64.' }
$root = Split-Path -Parent $PSScriptRoot
if (!$Compiler) {
    $Compiler = Join-Path $root '.tools/llvm-mingw-20261104-ucrt-x86_64/bin/x86_64-w64-mingw32-clang.exe'
    if (!(Test-Path -LiteralPath $Compiler)) {
        throw 'Run tools/setup-dev.ps1 first or supply -Compiler with the path to LLVM-MinGW clang.'
    }
}
if (!$OutputDirectory) { $OutputDirectory = Join-Path $root 'bridge/bin' }
if (!(Test-Path -LiteralPath $OutputDirectory)) {
    New-Item -ItemType Directory -Path $OutputDirectory | Out-Null
}
$OutputDirectory = (Resolve-Path -LiteralPath $OutputDirectory).Path
$source = Join-Path $root 'bridge/desk_hook_win.c'
$output = Join-Path $OutputDirectory 'AgentDeskHook.exe'
$staged = Join-Path $OutputDirectory ("AgentDeskHook-" + [Guid]::NewGuid().ToString('N') + '.exe')
& $Compiler -std=c11 -Oz -Wall -Wextra -Werror -ffunction-sections -fdata-sections `
    '-Wl,--gc-sections,--no-insert-timestamp' -s $source -lbcrypt -o $staged
if ($LASTEXITCODE -ne 0) { throw 'Could not build AgentDeskHook.exe.' }
& $staged
if ($LASTEXITCODE -ne 0) { throw 'AgentDeskHook.exe did not start.' }
if (Test-Path -LiteralPath $output) {
    [IO.File]::Replace($staged, $output, [System.Management.Automation.Language.NullString]::Value)
} else {
    [IO.File]::Move($staged, $output)
}
Write-Output $output
