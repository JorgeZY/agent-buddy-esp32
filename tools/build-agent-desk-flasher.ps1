# Build the standalone and portable Windows x64 flashers without device firmware.
param(
    [ValidatePattern('^[a-zA-Z0-9][a-zA-Z0-9_-]{0,63}$')]
    [string]$OutputSubfolder = ('flasher-' + (Get-Date -Format yyyyMMdd-HHmmss))
)
$ErrorActionPreference = 'Stop'
if ($env:OS -ne 'Windows_NT') { throw 'Build on Windows x64.' }
$project = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$toolsRoot = Join-Path $project '.tools'
$build = Join-Path $toolsRoot 'flasher-packaging'
$dest = Join-Path $project "output/$OutputSubfolder"
$venv = Join-Path $build 'venv'
$python = Join-Path $venv 'Scripts/python.exe'
$work = Join-Path $build ([guid]::NewGuid().ToString('N'))
if (Test-Path -LiteralPath $dest) { throw "Use a new output directory: $dest" }
$env:UV_CACHE_DIR = Join-Path $toolsRoot 'uv-cache'
$env:UV_PYTHON_INSTALL_DIR = Join-Path $toolsRoot 'python'
$env:PYTHONUTF8 = '1'
$env:PYTHONIOENCODING = 'utf-8'
$env:PYINSTALLER_CONFIG_DIR = Join-Path $build 'pyi-cache'
Push-Location -LiteralPath $project
try {
    if (!(Test-Path -LiteralPath $python)) {
        uv venv --managed-python --python 3.12.14 $venv
        if ($LASTEXITCODE) { throw 'Python 3.12.14 environment not available.' }
    }
    $arch = & $python -c 'import sys,sysconfig; print(sys.version.split()[0], sysconfig.get_platform())'
    if ($arch -ne '3.12.14 win-amd64') { throw 'Expected CPython 3.12.14, Windows x64.' }
    uv pip install --python $python -r flasher/requirements-build.txt
    if ($LASTEXITCODE) { throw 'Cannot install the pinned flasher dependencies.' }
    & $python -m flasher.main --self-test
    if ($LASTEXITCODE) { throw 'Source self-test failed.' }
    & $python -m unittest discover -s flasher/tests
    if ($LASTEXITCODE) { throw 'Offline tests failed.' }
    & $python -m PyInstaller --workpath $work --distpath $dest flasher/AgentDeskFlasher.spec
    if ($LASTEXITCODE) { throw 'PyInstaller failed.' }
    $images = Get-ChildItem -LiteralPath (Join-Path $dest 'portable') -Recurse -File -Filter '*.bin'
    if ($images) { throw 'Unexpected BIN files in the portable flasher.' }
    foreach ($file in @('portable/AgentDeskFlasher.exe', 'AgentDeskFlasher.exe')) {
        $app = Join-Path $dest $file
        $test = Start-Process -FilePath $app -ArgumentList '--self-test' -WindowStyle Hidden -Wait -PassThru
        if ($test.ExitCode) { throw "Offline test failed: $app ($($test.ExitCode))" }
        Write-Output "Self-test passed: $app"
    }
} finally {
    Pop-Location
}
