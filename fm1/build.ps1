# SPDX-License-Identifier: MIT
# Builds Audrey II firmware for the M-VAVE FM-1 on top of FM1 Open (lib/fm1_open).
#
#   powershell -ExecutionPolicy Bypass -File fm1\build.ps1 [-Toolchain C:\JL\pi32] [-EchoMs 1000] [-SourceUrl https://...]
#
# Steps: copy lib/fm1_open to fm1/build/fm1_src, overlay fm1/app and fm1/dsp
# onto its app/ folder, patch app/board/audio.c so the audio interrupt renders
# Audrey instead of the stock instrument, then run FM1 Open's own
# sdk/Build.ps1 -FirmwareOnly (which verifies the SDK, toolchain, SRAM
# placement and heap). Output: fm1/build/Audrey-II-FM1.fwsc
#
# The online FM1 Workbench cannot load a .fwsc file: it only flashes the firmware
# built into the page. With -SourceUrl (or FM1_SOURCE_URL) the script also builds a
# standalone loader page with Audrey embedded: fm1/build/Audrey-II-FM1-Loader.html.
# That page is the one to flash from. The source URL is shown on the page (GPL).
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
    [string[]]$AcceptToolchainFiles = @(),
    # HTTPS URL of the matching source archive. When set, also builds the standalone
    # loader page that has this firmware built in (shown on the page: the firmware is GPL).
    [string]$SourceUrl = $env:FM1_SOURCE_URL,
    # Release version shown on the loader page next to the build hash (for example v1.1.0).
    # Defaults to `git describe`, else "dev".
    [string]$Version = ''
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

# The release label: the tag in CI, else git describe. Shown on the Audrey screen
# and on the loader page.
if (!$Version) {
    $Version = (& git -C $repo describe --tags --always 2>$null)
    if ($LASTEXITCODE -ne 0 -or !$Version) { $Version = 'dev' }
}

# 2. Overlay: Audrey UI (replaces app/screen.c), render glue and the DSP.
$app = Join-Path $src 'app'
Copy-Item -Path (Join-Path $here 'app/*') -Destination $app -Force
Copy-Item -Path (Join-Path $here 'dsp/*.c') -Destination $app -Force
Copy-Item -Path (Join-Path $here 'dsp/*.h') -Destination $app -Force

$config = Join-Path $app 'audrey_config.h'
$label = ([regex]::Replace($Version, '[^A-Za-z0-9.\-]', ''))
if ($label.Length -gt 12) { $label = $label.Substring(0, 12) }
if (!$label) { $label = 'dev' }
$text = [IO.File]::ReadAllText($config)
$patched = [regex]::Replace($text, '(?m)^#define AUDREY_VERSION\s+".*"\s*$', "#define AUDREY_VERSION        `"$label`"")
if ($patched -eq $text -and $label -ne 'dev') { throw 'AUDREY_VERSION line not found in audrey_config.h.' }
[IO.File]::WriteAllText($config, $patched)
Write-Host "Version label on screen: $label"

if ($EchoMs -gt 0) {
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
    # The SDK link check only asks for 49,152 bytes, but the vendor radio and
    # settings code needs more at run time: the emulator boots with 98.6 KB and
    # resets in a loop with 94.2 KB. Keep a margin above that cliff.
    $safeHeap = 100000
    Write-Host ("RAM0 heap left: {0} bytes ({1} above the SDK minimum, {2} above the {3} safety floor)." -f $heap, $spare, ($heap - $safeHeap), $safeHeap)
    if ($heap -lt $safeHeap) {
        throw ("Only {0} bytes of heap are left; the firmware needs at least {1} to boot. Lower -EchoMs." -f $heap, $safeHeap)
    }
}
Write-Host "Firmware: $out"

# 7. Standalone loader page: Audrey's firmware and FM1 Open's own flashing script
#    (sdk/WebUpdate.js) inside fm1/web/Loader.html.in. The online FM1 Workbench
#    cannot load a .fwsc, and FM1 Open's own -Package page also carries the whole
#    synth simulator, which does not build with Audrey's UI.
if ($SourceUrl) {
    $sourceUri = $null
    if (![Uri]::TryCreate($SourceUrl, [UriKind]::Absolute, [ref]$sourceUri) -or $sourceUri.Scheme -cne 'https' -or
        $sourceUri.UserInfo -or $SourceUrl -match '[\r\n]') {
        throw '-SourceUrl must be an HTTPS URL without credentials.'
    }
    function Hash([string]$file) { (Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash.ToLowerInvariant() }
    $identity = Get-Content -LiteralPath (Join-Path $src 'build/dx7/build-identity.json') -Raw | ConvertFrom-Json
    $versionH = [IO.File]::ReadAllText((Join-Path $src 'app/version.h'))
    $release = [regex]::Match($versionH, '(?m)^#define FM1_RELEASE_VERSION "(V\d+)"').Groups[1].Value
    $product = [regex]::Match($versionH, '(?m)^#define FM1_UPDATE_PRODUCT "(FM-1_8\d{6})"').Groups[1].Value
    if (!$release -or !$product -or $identity.release_version -cne $release) { throw 'Cannot read the firmware version from app/version.h.' }

    # Original V15 recovery image, pinned by FM1 Open.
    $stockFile = Join-Path $src 'sdk/firmware/FM-1_015.fwsc'
    $stockHash = 'db1642b2b6fa5c2cccb11ffd13878068bb28601678d3644049f99dc40e7edb8a'
    if (!(Test-Path -LiteralPath $stockFile) -or (Hash $stockFile) -cne $stockHash) { throw 'The original V15 recovery firmware is missing or invalid.' }
    $stockBytes = [IO.File]::ReadAllBytes($stockFile)
    $stock = [ordered]@{schema=1;kind='stock';product='FM-1_015';profile='M-VAVE Original V15';family=7;release_version='V15';
        build_id=$stockHash;sha256=$stockHash;bytes=$stockBytes.Length;
        loader_sha256='ef1f2db89b011fa53e71df363f0122de0ea896618c53fb53e8da676322004541';data=[Convert]::ToBase64String($stockBytes)}
    $fwBytes = [IO.File]::ReadAllBytes($built)
    $package = [ordered]@{schema=1; product=$product; profile='dx7'; family=7; release_version=$release;
        build_id=$identity.build_id; sha256=(Hash $built); bytes=$fwBytes.Length;
        loader_sha256=(Hash (Join-Path $src 'sdk/tools/pack/ota.bin')); hardware_validated=$false;
        data=[Convert]::ToBase64String($fwBytes); stock=$stock} | ConvertTo-Json -Depth 4 -Compress

    # The source archive has no submodules, so name the exact FM1 Open commit the firmware was built from.
    $fm1Commit = (& git -C $upstream rev-parse HEAD 2>$null)
    if ($LASTEXITCODE -ne 0 -or $fm1Commit -notmatch '^[0-9a-f]{40}$') { throw 'Cannot read the lib/fm1_open commit for the source notice.' }
    $notices = @("Audrey II for FM-1: MIT (Audrey II code) plus FM1 Open, GPLv3 with the FM1 SDK linking exception; no warranty. SDK and firmware resources have separate redistribution terms in THIRD_PARTY.md. Source: $SourceUrl",
        "Corresponding source also includes FM1 Open (not in that archive), exact version used: https://github.com/m-vave/fm1_open/tree/$fm1Commit",
        'Audrey II code is ported from DaisySP (MIT, Copyright (c) 2020 Electrosmith, Corp.); its license follows below.',
        'FM-1 V15 recovery firmware: https://www.m-vave.com/download (PC Firmware / FM-1 V15). Distributed by M-VAVE under Apache-2.0. Retain applicable licenses and notices; components with separate licenses retain their terms. See THIRD_PARTY.md.')
    foreach ($item in @(@('FM1 Open LICENSE.md', (Join-Path $upstream 'LICENSE.md')), @('FM1 Open THIRD_PARTY.md', (Join-Path $upstream 'THIRD_PARTY.md')),
                        @('Audrey II LICENSE', (Join-Path $repo 'LICENSE')), @('DaisySP LICENSE', (Join-Path $repo 'fm1/licenses/DaisySP-LICENSE.txt')))) {
        $notices += "`n===== $($item[0]) =====`n" + [IO.File]::ReadAllText($item[1])
    }

    $buildInfo = [ordered]@{version = $Version} | ConvertTo-Json -Compress

    $utf8 = New-Object Text.UTF8Encoding $false
    $page = [IO.File]::ReadAllText((Join-Path $here 'web/Loader.html.in'))
    $parts = [ordered]@{
        '/*FM1_SOURCE_URL*/' = [Net.WebUtility]::HtmlEncode($SourceUrl)
        '/*FM1_NOTICES*/'    = [Net.WebUtility]::HtmlEncode(($notices -join "`n"))
        '/*FM1_PAYLOAD*/'    = 'const FM1_PACKAGE = ' + $package + ";`nconst FM1_BUILD = " + $buildInfo + ';'
        '/*FM1_I18N*/'       = [IO.File]::ReadAllText((Join-Path $upstream 'sdk/I18n.js'))
        '/*FM1_SCRIPT*/'     = [IO.File]::ReadAllText((Join-Path $upstream 'sdk/WebUpdate.js'))
    }
    foreach ($key in $parts.Keys) {
        if (([regex]::Matches($page, [regex]::Escape($key))).Count -ne 1) { throw "web/Loader.html.in: expected one $key." }
        $page = $page.Replace($key, $parts[$key])
    }
    if ($page -match '/\*FM1_[A-Z_]+\*/') { throw 'Unexpanded placeholder in the loader page.' }
    $pageOut = Join-Path $work 'Audrey-II-FM1-Loader.html'
    [IO.File]::WriteAllText($pageOut, $page, $utf8)
    Write-Host "Loader page with Audrey built in: $pageOut"
    Write-Host 'Open that page in Chrome or Edge, connect the FM-1 over USB and flash from it. Back up first.'
} else {
    Write-Host 'No -SourceUrl: built the .fwsc only. The online FM1 Workbench cannot load it; pass -SourceUrl to build the loader page.'
}
