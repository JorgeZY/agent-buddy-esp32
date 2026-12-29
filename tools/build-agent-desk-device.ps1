param(
    [string]$ArduinoCli,
    [switch]$UseProjectToolchain,
    [ValidateRange(1, 64)][int]$Jobs = 8
)

$ErrorActionPreference = 'Stop'
$project = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$arduino = Join-Path $project '.tools/arduino'
if (!$ArduinoCli) {
    $ArduinoCli = Join-Path $arduino 'bin/arduino-cli.exe'
    $UseProjectToolchain = $true
}
if ($UseProjectToolchain) {
    $env:ARDUINO_DIRECTORIES_DATA = Join-Path $arduino 'data'
    $env:ARDUINO_DIRECTORIES_DOWNLOADS = Join-Path $arduino 'staging'
    $env:ARDUINO_DIRECTORIES_USER = Join-Path $arduino 'user'
}

$deps = Join-Path $project 'simulator/build/_deps'
$mask = Join-Path $project 'simulator/build/lv_draw_sw_mask.c'
if (!(Test-Path (Join-Path $deps 'lvgl-src/src/lvgl.h')) -or
    !(Test-Path -LiteralPath $mask) -or
    !(Test-Path (Join-Path $deps 'cjson-src/cJSON.h'))) {
    throw 'Rebuild the simulator to prepare the pinned LVGL mask adapters and cJSON sources.'
}

$staging = Join-Path $arduino 'desk-source'
$sketch = Join-Path $staging 'agent_desk_device'
$source = Join-Path $sketch 'src'
$libraries = Join-Path $staging 'libraries'
$lvgl = Join-Path $libraries 'lvgl'
$build = Join-Path $arduino 'desk-build'
$binaries = Join-Path $arduino 'desk-binaries'
New-Item -ItemType Directory -Path $source, $lvgl, $binaries -Force | Out-Null
Copy-Item -LiteralPath (Join-Path $project 'agent_desk_device/agent_desk_device.ino') -Destination $sketch -Force
Copy-Item -LiteralPath (Join-Path $project 'agent_desk_device/panel_color.h') -Destination $sketch -Force
foreach ($file in @('ld2450.c', 'ld2450.h', 'desk_speaker.cpp', 'desk_speaker.h')) {
    Copy-Item -LiteralPath (Join-Path $project "agent_desk_device/$file") -Destination $source -Force
}
Copy-Item -LiteralPath (Join-Path $project 'agent_desk_device/lv_conf.h') -Destination $libraries -Force
Copy-Item -LiteralPath (Join-Path $project 'simulator/lv_conf.h') -Destination (Join-Path $libraries 'agent_lv_conf_common.h') -Force
foreach ($file in @('agent_model.c', 'agent_model.h', 'agent_ui.c', 'agent_ui.h', 'desk_views.c', 'desk_views.h', 'desk_draft.c', 'desk_draft.h', 'desk_review.c', 'desk_review.h', 'agent_theme.c', 'agent_theme.h', 'agent_filter_labels.h',
                    'demo_source.c', 'demo_source.h', 'live_source.c', 'live_source.h', 'desk_sound.c', 'desk_sound.h', 'pixel_animation.c',
                    'pixel_animation.h', 'pixel_robot.h', 'utf8.c', 'utf8.h', 'agent_radar.h')) {
    Copy-Item -LiteralPath (Join-Path $project "simulator/src/$file") -Destination $source -Force
}
foreach ($file in @('agent_font_12.c', 'agent_font_16.c', 'agent_font_24.c', 'agent_session_cjk_16.c', 'agent_pixel.c')) {
    Copy-Item -LiteralPath (Join-Path $project "simulator/fonts/$file") -Destination $source -Force
}
foreach ($file in @('cJSON.c', 'cJSON.h')) {
    Copy-Item -LiteralPath (Join-Path $deps "cjson-src/$file") -Destination $source -Force
}
foreach ($file in @('src', 'lvgl.h', 'lv_version.h', 'library.properties')) {
    Copy-Item -LiteralPath (Join-Path $deps "lvgl-src/$file") -Destination $lvgl -Recurse -Force
}
Copy-Item -LiteralPath $mask -Destination (Join-Path $lvgl 'src/draw/sw/lv_draw_sw_mask.c') -Force

$board = (Get-Content (Join-Path $project 'firmware/manifest.json') -Raw | ConvertFrom-Json).fqbn
# Keep __FILE__ diagnostics in the distributed image relative to the checkout.
$pathMap = '"-ffile-prefix-map=' + $project.Replace('\', '/') + '=."'
if ($PSVersionTable.PSVersion -lt [version]'7.3' -or $PSNativeCommandArgumentPassing -eq 'Legacy') {
    $pathMap = $pathMap.Replace('"', '\"')
}
$properties = @('--build-property', "compiler.c.extra_flags=-DCJSON_NESTING_LIMIT=16 -DLV_LVGL_H_INCLUDE_SIMPLE $pathMap",
                '--build-property', "compiler.cpp.extra_flags=-DLV_LVGL_H_INCLUDE_SIMPLE $pathMap")
$compiler = Join-Path $arduino 'selected/esp-x32'
$sdk = Join-Path $arduino 'selected/esp32s3-libs'
if ($UseProjectToolchain -and (Test-Path (Join-Path $compiler '.archive-verified')) -and
    (Test-Path (Join-Path $sdk '.archive-verified'))) {
    $esptool = Join-Path $project 'bridge/.venv/Scripts'
    $properties += @('--build-property', "runtime.tools.esp-x32.path=$compiler",
                     '--build-property', "runtime.tools.esp32s3-libs.path=$sdk",
                     '--build-property', "runtime.tools.esptool_py.path=$esptool")
}

& $ArduinoCli compile --fqbn $board --jobs $Jobs --library $lvgl --build-path $build --output-dir $binaries @properties $sketch
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
Write-Output $binaries
