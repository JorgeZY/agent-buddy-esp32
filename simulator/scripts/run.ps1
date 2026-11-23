$ErrorActionPreference = 'Stop'
$simulatorArgs = $args
$simulatorRoot = Split-Path -Parent $PSScriptRoot
$simulatorProjectRoot = Split-Path -Parent $simulatorRoot
$simulatorLocalTools = Join-Path $simulatorProjectRoot '.tools/llvm-mingw-20261104-ucrt-x86_64/bin/clang.exe'
if (Test-Path -LiteralPath $simulatorLocalTools) {
    . (Join-Path $simulatorProjectRoot 'tools/dev-env.ps1')
}
$simulatorBuild = if ($env:AGENT_SIM_BUILD_DIR) { $env:AGENT_SIM_BUILD_DIR } else { Join-Path $simulatorRoot 'build' }
$simulatorJobs = if ($env:AGENT_SIM_JOBS) { $env:AGENT_SIM_JOBS } else { '4' }
& cmake -S $simulatorRoot -B $simulatorBuild -DCMAKE_BUILD_TYPE=RelWithDebInfo
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& cmake --build $simulatorBuild --config RelWithDebInfo --parallel $simulatorJobs
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
$simulatorBinary = Join-Path $simulatorBuild 'RelWithDebInfo/agent-buddy-sim.exe'
if (-not (Test-Path $simulatorBinary)) { $simulatorBinary = Join-Path $simulatorBuild 'agent-buddy-sim.exe' }
& $simulatorBinary @simulatorArgs
exit $LASTEXITCODE
