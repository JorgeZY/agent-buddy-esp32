# Build the portable Windows x64 bridge and its ZIP without modifying bridge/.venv.
param(
    # A side-by-side test build keeps the installed bridge at its existing path.
    [ValidatePattern('^[A-Za-z0-9][A-Za-z0-9_-]{0,63}$')]
    [string]$OutputSubfolder
)

$ErrorActionPreference = 'Stop'
if ($env:OS -ne 'Windows_NT') { throw 'Build this package on Windows x64.' }

$projectRoot = (Resolve-Path -LiteralPath (Split-Path -Parent $PSScriptRoot)).Path
$toolsRoot = Join-Path $projectRoot '.tools'
$buildRoot = Join-Path $toolsRoot 'agent-desk-bridge-packaging'
$outputRoot = Join-Path $projectRoot 'output'
$bundleName = 'agent-desk-bridge'
$zipName = 'agent-desk-bridge-windows-x64.zip'

$folders = @($toolsRoot, $buildRoot, $outputRoot)
if ($OutputSubfolder) {
    $outputRoot = Join-Path $outputRoot $OutputSubfolder
    $folders += $outputRoot
}
foreach ($folder in $folders) {
    if (!(Test-Path -LiteralPath $folder)) { New-Item -ItemType Directory -Path $folder | Out-Null }
    $item = Get-Item -LiteralPath $folder -Force
    if (!$item.PSIsContainer -or ($item.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        throw "Expected a real build directory: $folder"
    }
}

$uvCommand = Get-Command uv -CommandType Application -ErrorAction SilentlyContinue
$uv = if ($uvCommand) { $uvCommand.Source } else { Join-Path $env:USERPROFILE '.local/bin/uv.exe' }
if (!(Test-Path -LiteralPath $uv)) { throw 'Install uv from https://docs.astral.sh/uv/ to build the package.' }

$venv = Join-Path $buildRoot 'venv'
$python = Join-Path $venv 'Scripts/python.exe'
$uvCache = Join-Path $toolsRoot 'uv-cache'
if (!(Test-Path -LiteralPath $python)) {
    $previousPythonInstallDir = $env:UV_PYTHON_INSTALL_DIR
    try {
        $env:UV_PYTHON_INSTALL_DIR = Join-Path $toolsRoot 'python'
        & $uv --cache-dir $uvCache venv --managed-python --python 3.12.14 $venv
        if ($LASTEXITCODE -ne 0) { throw 'Could not prepare Python 3.12.14.' }
    } finally {
        $env:UV_PYTHON_INSTALL_DIR = $previousPythonInstallDir
    }
}

$platform = & $python -c 'import sys, sysconfig; print(sys.version.split()[0], sysconfig.get_platform())'
if ($LASTEXITCODE -ne 0 -or $platform -ne '3.12.14 win-amd64') {
    throw 'The packaging environment must use CPython 3.12.14 for Windows x64.'
}

$requirements = @(
    'altgraph==0.17.5', 'packaging==26.4', 'pefile==2024.8.26',
    'pyinstaller==6.22.3', 'pyinstaller-hooks-contrib==2026.10', 'pyserial==3.5',
    'pywin32-ctypes==0.2.3', 'setuptools==84.2.1'
)
& $uv --cache-dir $uvCache pip install --only-binary :all: --python $python @requirements
if ($LASTEXITCODE -ne 0) { throw 'Could not install the frozen bridge build dependencies.' }

$stage = Join-Path $buildRoot ([Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $stage | Out-Null
$entry = Join-Path $projectRoot 'bridge/desk_app.py'
& $python -m PyInstaller --onedir --console --name AgentDeskBridge `
    --exclude-module serial.tools.list_ports_osx --exclude-module serial.tools.list_ports_linux `
    --specpath $stage --workpath (Join-Path $stage 'work') --distpath $stage $entry
if ($LASTEXITCODE -ne 0) { throw 'PyInstaller failed to build AgentDeskBridge.exe.' }

$builtBundle = Join-Path $stage 'AgentDeskBridge'
& (Join-Path $PSScriptRoot 'build-agent-desk-hook.ps1') -OutputDirectory $builtBundle
$exe = Join-Path $builtBundle 'AgentDeskBridge.exe'
& $exe --help | Out-Null
if ($LASTEXITCODE -ne 0) { throw 'The frozen executable did not start.' }

$bundleLicenses = Join-Path $builtBundle 'licenses'
New-Item -ItemType Directory -Path $bundleLicenses | Out-Null
$pythonBase = & $python -c 'import sys; print(sys.base_prefix)'
if ($LASTEXITCODE -ne 0) { throw 'Could not locate the bundled Python license.' }
Copy-Item -LiteralPath (Join-Path $pythonBase 'LICENSE.txt') -Destination (Join-Path $bundleLicenses 'python.txt')
foreach ($license in @('pyserial.txt', 'openssl.txt', 'python-native.txt')) {
    Copy-Item -LiteralPath (Join-Path $projectRoot "bridge/licenses/$license") -Destination $bundleLicenses
}
Copy-Item -LiteralPath (Join-Path $projectRoot 'LICENSE') -Destination $builtBundle
Copy-Item -LiteralPath (Join-Path $projectRoot 'bridge/agent-desk-context.cjs') -Destination $builtBundle

$docsUrl = 'https://github.com/JorgeZY/agent-buddy-esp32/blob/main'
$readme = Get-Content -LiteralPath (Join-Path $projectRoot 'docs/bridge-windows.md') -Raw -Encoding UTF8
$readme = $readme.Replace('(../simulator/README.md)', "($docsUrl/simulator/README.md)")
$readme = $readme.Replace('(claude-code-live.md', "($docsUrl/docs/claude-code-live.md")
$readme = $readme -replace '\[([^\]]+)\]\(\.\./tools/build-agent-desk-bridge\.ps1\)', '$1'
$readme | Set-Content -LiteralPath (Join-Path $builtBundle 'README.md') -Encoding UTF8
Copy-Item -LiteralPath (Join-Path $projectRoot 'docs/team-hub.md') -Destination $builtBundle
Copy-Item -LiteralPath (Join-Path $projectRoot 'docs/images/team-hub.png') -Destination $builtBundle
Copy-Item -LiteralPath (Join-Path $projectRoot 'docs/images/team-hub-review.png') -Destination $builtBundle
$personalGuide = Join-Path $builtBundle 'team-hub.md'
$guideText = Get-Content -LiteralPath $personalGuide -Raw -Encoding UTF8
$guideText.Replace('images/team-hub.png', 'team-hub.png').Replace('images/team-hub-review.png', 'team-hub-review.png') | Set-Content -LiteralPath $personalGuide -Encoding UTF8

$stagedBundle = Join-Path $stage $bundleName
Move-Item -LiteralPath $builtBundle -Destination $stagedBundle
$stagedZip = Join-Path $stage $zipName
Compress-Archive -LiteralPath $stagedBundle -DestinationPath $stagedZip -CompressionLevel Optimal

$publishedBundle = Join-Path $outputRoot $bundleName
$publishedZip = Join-Path $outputRoot $zipName
$previousBundle = Join-Path $stage 'previous'
$publishLock = [IO.File]::Open((Join-Path $buildRoot 'publish.lock'), 'OpenOrCreate', 'ReadWrite', 'None')
try {
    $existingZip = $null
    if (Test-Path -LiteralPath $publishedZip) {
        $existingZip = Get-Item -LiteralPath $publishedZip -Force
        if ($existingZip.PSIsContainer -or ($existingZip.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
            throw "Cannot replace $publishedZip"
        }
    }
    if (Test-Path -LiteralPath $publishedBundle) {
        $existingBundle = Get-Item -LiteralPath $publishedBundle -Force
        if ($existingBundle.FullName -ne $publishedBundle -or !$existingBundle.PSIsContainer -or
                ($existingBundle.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
            throw "Cannot replace $publishedBundle"
        }
        Move-Item -LiteralPath $publishedBundle -Destination $previousBundle
    }

    $bundleMoved = $false
    try {
        Move-Item -LiteralPath $stagedBundle -Destination $publishedBundle
        $bundleMoved = $true
        if ($existingZip) {
            [IO.File]::Replace($stagedZip, $publishedZip, (Join-Path $stage "previous-$zipName"))
        } else {
            [IO.File]::Move($stagedZip, $publishedZip)
        }
    } catch {
        if ($bundleMoved) { Move-Item -LiteralPath $publishedBundle -Destination $stagedBundle }
        if (Test-Path -LiteralPath $previousBundle) {
            Move-Item -LiteralPath $previousBundle -Destination $publishedBundle
        }
        throw
    }
} finally {
    $publishLock.Dispose()
}

Write-Output $publishedZip
