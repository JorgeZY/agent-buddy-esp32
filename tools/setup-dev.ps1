# Install portable build tools and bridge dependencies inside this project.
# Requires uv (https://docs.astral.sh/uv/); does not run buddy setup.
$ErrorActionPreference = 'Stop'
$agentProjectRoot = Split-Path -Parent $PSScriptRoot
$agentToolsRoot = Join-Path $agentProjectRoot '.tools'
$agentDownloads = Join-Path $agentToolsRoot 'downloads'
New-Item -ItemType Directory -Path $agentDownloads -Force | Out-Null

function Install-AgentArchive {
    param([string]$Url, [string]$Sha256, [string]$Marker)
    if (Test-Path -LiteralPath (Join-Path $agentToolsRoot $Marker)) { return }
    $archivePath = Join-Path $agentDownloads ([IO.Path]::GetFileName($Url))
    if (-not (Test-Path -LiteralPath $archivePath)) {
        Write-Host "Downloading $([IO.Path]::GetFileName($Url))"
        & curl.exe --fail --location --silent --show-error --retry 3 --connect-timeout 30 --output "$archivePath.partial" $Url
        if ($LASTEXITCODE -ne 0) { throw "Download failed: $Url" }
        Move-Item -LiteralPath "$archivePath.partial" -Destination $archivePath
    }
    if ((Get-FileHash -LiteralPath $archivePath -Algorithm SHA256).Hash.ToLowerInvariant() -ne $Sha256) {
        throw "SHA256 mismatch: $archivePath"
    }
    Write-Host "Extracting $([IO.Path]::GetFileName($Url))"
    & tar.exe -xf $archivePath -C $agentToolsRoot
    if ($LASTEXITCODE -ne 0) { throw "Extraction failed: $archivePath" }
    if (-not (Test-Path -LiteralPath (Join-Path $agentToolsRoot $Marker))) {
        throw "Archive did not contain the expected tool: $Marker"
    }
}

Install-AgentArchive `
    -Url 'https://github.com/mstorsjo/llvm-mingw/releases/download/20261104/llvm-mingw-20261104-ucrt-x86_64.zip' `
    -Sha256 '552191b5754c49a5a20723276a6fc56541ea1922c4c50b7b669022333fc1b40f' `
    -Marker 'llvm-mingw-20261104-ucrt-x86_64/bin/clang.exe'
Install-AgentArchive `
    -Url 'https://github.com/libsdl-org/SDL/releases/download/release-2.32.10/SDL2-devel-2.32.10-mingw.zip' `
    -Sha256 'f15cff5fca62ec9381a016ef1d42a95c638cd72d2f226ba5781c76fe43dbd1ac' `
    -Marker 'SDL2-2.32.10/x86_64-w64-mingw32/bin/SDL2.dll'

$agentUvCommand = Get-Command uv -ErrorAction SilentlyContinue
$agentUv = if ($agentUvCommand) { $agentUvCommand.Source } else { Join-Path $env:USERPROFILE '.local/bin/uv.exe' }
if (-not (Test-Path -LiteralPath $agentUv)) { throw 'Install uv from https://docs.astral.sh/uv/ and run this script again.' }
$env:UV_CACHE_DIR = Join-Path $agentToolsRoot 'uv-cache'
$env:UV_PYTHON_INSTALL_DIR = Join-Path $agentToolsRoot 'python'
$agentVenv = Join-Path $agentProjectRoot 'bridge/.venv'
$agentPython = Join-Path $agentVenv 'Scripts/python.exe'
if (-not (Test-Path -LiteralPath $agentPython)) {
    & $agentUv venv --python 3.12 $agentVenv
    if ($LASTEXITCODE -ne 0) { throw 'Could not create the Python 3.12 environment.' }
}
& $agentUv pip install --python $agentPython -r (Join-Path $agentProjectRoot 'bridge/requirements.txt') 'cmake==3.31.10' 'ninja==1.13.0'
if ($LASTEXITCODE -ne 0) { throw 'Could not install Python dependencies and build tools.' }

. (Join-Path $PSScriptRoot 'dev-env.ps1')
& $agentPython --version
& cmake --version
& ninja --version
& $env:CC --version
& (Join-Path $PSScriptRoot 'build-agent-desk-hook.ps1') -Compiler $env:CC
Write-Host 'Environment ready. Run: .\simulator\scripts\run.ps1'
