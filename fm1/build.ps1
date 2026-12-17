# SPDX-License-Identifier: MIT
# Builds Audrey II firmware for the M-VAVE FM-1 on top of FM1 Open (lib/fm1_open).
#
#   powershell -ExecutionPolicy Bypass -File fm1\build.ps1 [-Toolchain C:\JL\pi32] [-EchoMs 1000]
#
# Steps: copy lib/fm1_open to fm1/build/fm1_src, overlay fm1/app and fm1/dsp
# onto its app/ folder, patch app/board/audio.c so the audio interrupt renders
# Audrey instead of the stock instrument, then run FM1 Open's own
# sdk/Build.ps1 -FirmwareOnly (which verifies the SDK, toolchain, SRAM
# placement and heap). Output: fm1/build/Audrey-II-FM1.fwsc
#
# Requires Windows x64 and JieLi toolchain 2.5.3 (see lib/fm1_open/README.md).
[CmdletBinding()]
param(
    [string]$Toolchain = $env:FM1_PI32_TOOLCHAIN,
    # Echo time cap in ms. Leave at 0 for the default in fm1/dsp/audrey_config.h.
    [int]$EchoMs = 0,
    # Toolchain files (as listed in sdk/manifest.json, e.g. bin/clang.exe) to accept
    # even though their checksums differ from the ones FM1 Open pins. JieLi's current
    # 2.5.3 download ships rebuilt executables; every other file is still checked.
    [string[]]$AcceptToolchainFiles = @()
)
$ErrorActionPreference = 'Stop'

$here = $PSScriptRoot
$repo = [IO.Path]::GetFullPath((Join-Path $here '..'))
$upstream = Join-Path $repo 'lib/fm1_open'
$work = Join-Path $here 'build'
$src = Join-Path $work 'fm1_src'

if (!(Test-Path -LiteralPath (Join-Path $upstream 'sdk/Build.ps1'))) {
    throw 'lib/fm1_open is missing. Run: git submodule update --init lib/fm1_open'
}
if (!$Toolchain) {
    throw 'Set FM1_PI32_TOOLCHAIN (or pass -Toolchain) to the JieLi pi32 folder, normally C:\JL\pi32.'
}

# 1. Fresh copy of FM1 Open (without git metadata or old builds).
if (Test-Path -LiteralPath $src) { Remove-Item -LiteralPath $src -Recurse -Force }
New-Item -ItemType Directory -Force -Path $src | Out-Null
Get-ChildItem -LiteralPath $upstream -Force | Where-Object { $_.Name -notin @('.git', 'build') } |
    ForEach-Object { Copy-Item -LiteralPath $_.FullName -Destination $src -Recurse -Force }

# 2. Overlay: Audrey UI (replaces app/screen.c), render glue and the DSP.
$app = Join-Path $src 'app'
Copy-Item -Path (Join-Path $here 'app/*') -Destination $app -Force
Copy-Item -Path (Join-Path $here 'dsp/*.c') -Destination $app -Force
Copy-Item -Path (Join-Path $here 'dsp/*.h') -Destination $app -Force

if ($EchoMs -gt 0) {
    $config = Join-Path $app 'audrey_config.h'
    $text = [IO.File]::ReadAllText($config)
    $text = [regex]::Replace($text, '(?m)^#define AUDREY_ECHO_MAX_MS\s+\d+\s*$', "#define AUDREY_ECHO_MAX_MS    $EchoMs")
    # The SDK link check (>= 48 KB heap left) replaces the estimate.
    $text = [regex]::Replace($text, '(?m)^#define AUDREY_RAM_BUDGET\s+.*$', '#define AUDREY_RAM_BUDGET     (512u * 1024u)')
    [IO.File]::WriteAllText($config, $text)
    Write-Host "Echo cap: $EchoMs ms"
}

# 3. Patch the audio interrupt. Each anchor must match exactly once, so an
#    FM1 Open update that moves them stops the build instead of mis-patching.
$audio = Join-Path $app 'board/audio.c'
$code = [IO.File]::ReadAllText($audio)
function Patch([string]$text, [string]$find, [string]$replace) {
    $count = ([regex]::Matches($text, [regex]::Escape($find))).Count
    if ($count -ne 1) { throw "app/board/audio.c: expected one '$find', found $count. FM1 Open changed; update fm1/build.ps1." }
    return $text.Replace($find, $replace)
}
$code = Patch $code '#include "audio_output.h"' ("#include `"audio_output.h`"`n#include `"audrey_render.h`"")
$code = Patch $code 'fm1_engine_render(rendered, FM1_BLOCK_FRAMES)' 'audrey_render(rendered, FM1_BLOCK_FRAMES)'
$code = Patch $code '    if (initialized) return 0;' ("    if (initialized) return 0;`n    audrey_render_init();")
[IO.File]::WriteAllText($audio, $code)

# 4. Optionally accept named toolchain files that differ from FM1 Open's pins,
#    by writing their actual checksums into the copied manifest only.
if ($AcceptToolchainFiles.Count) {
    $manifestPath = Join-Path $src 'sdk/manifest.json'
    $manifestText = [IO.File]::ReadAllText($manifestPath)
    $pins = (ConvertFrom-Json $manifestText).external_toolchain.files
    foreach ($name in $AcceptToolchainFiles) {
        $pin = $pins.PSObject.Properties[$name]
        if (!$pin) { throw "-AcceptToolchainFiles: $name is not a toolchain file in sdk/manifest.json." }
        $file = Join-Path $Toolchain $name
        if (!(Test-Path -LiteralPath $file)) { throw "-AcceptToolchainFiles: $file is missing." }
        $actual = (Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash.ToLower()
        if ($actual -ne $pin.Value) {
            Write-Warning "Accepting $name with sha256 $actual (FM1 Open pins $($pin.Value))."
            $manifestText = $manifestText.Replace($pin.Value, $actual)
        }
    }
    [IO.File]::WriteAllText($manifestPath, $manifestText)
}

# 5. FM1 Open's build: SDK/toolchain verification, compile, link, SRAM checks.
& powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $src 'sdk/Build.ps1') -FirmwareOnly -Toolchain $Toolchain
if ($LASTEXITCODE -ne 0) { throw "FM1 Open build failed ($LASTEXITCODE)." }

# 6. Collect the firmware and report RAM headroom.
$built = Join-Path $src 'build/dx7/generated/FM1_OFFICIAL_OPEN.fwsc'
if (!(Test-Path -LiteralPath $built)) { throw "Build finished but $built is missing." }
$out = Join-Path $work 'Audrey-II-FM1.fwsc'
Copy-Item -LiteralPath $built -Destination $out -Force

$report = Join-Path $src 'build/dx7/firmware-report.json'
if (Test-Path -LiteralPath $report) {
    $info = Get-Content -LiteralPath $report -Raw | ConvertFrom-Json
    $heap = [long]$info.runtime_heap_bytes
    $spare = $heap - [long]$info.minimum_runtime_heap_bytes
    # Stereo int16 echo at 22.05 kHz: 88.2 bytes per millisecond.
    $extraMs = [math]::Floor($spare / 88.2)
    Write-Host ("RAM0 heap left: {0} bytes ({1} above the SDK minimum)." -f $heap, $spare)
    Write-Host ("The echo cap could grow by about {0} ms: fm1\build.ps1 -EchoMs <current + {0}>" -f $extraMs)
}
Write-Host "Firmware: $out"
Write-Host 'Flash it with the FM1 Workbench (https://open.m-vave.com/fm1-workbench). Back up first.'
