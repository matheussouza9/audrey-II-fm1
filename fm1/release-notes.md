Audrey II, the feedback drone synth, as firmware for the **M-VAVE FM-1**, built on M-VAVE's FM1 Open V14.

> **Untested on hardware.** This firmware has never run on a real FM-1. The sound engine and panel code are
> tested on a computer against the original Daisy engine, but nobody has flashed it yet. **Back up your projects,
> samples and DX7 voices in the FM1 Workbench first.** You can return to stock firmware through the Workbench page.
> If you try it, please open an issue with what happens.

## Install

The online FM1 Workbench can't load a firmware file, so Audrey comes with its own loader page.

1. Back up your projects, samples and DX7 voices in the [online FM1 Workbench](https://open.m-vave.com/fm1-workbench).
2. Download `Audrey-II-FM1-Loader-<version>.html` below and open it in Chrome or Edge. Connect the FM-1 over USB.
3. Click Connect FM-1, tick the backup box and click Feed me. If the page reports other firmware, tick Force flash
   and connect again. Keep the device powered while it writes.
4. To go back: the same page restores original V15; the online Workbench installs FM1 Open.

## Playing it

Audrey powers up silent: turn **MAIN** (feedback) up to wake it. K1–K4 control the four knobs at the bottom of
the screen, on three pages (FX or E1 to switch):

| | K1 | K2 | K3 | K4 |
|---|---|---|---|---|
| STRING | FEEDBACK | FREQUENCY | BODY | VOL |
| TONE | HIGHPASS | LOWPASS | DRY-WET | DECAY |
| DELAY | MIX | REPEATS | TIME | !! (half-time echo) |

The keys set the pitch, and OCT−/OCT+ shift them. The echo goes up to 850 ms (the Daisy version has 5 s): that's
what fits in the FM-1's RAM next to FM1 Open. See the [README](https://github.com/matheussouza9/audrey-II-fm1#controls)
for everything else.

## Files

- `Audrey-II-FM1-Loader-<version>.html`: the loader page with Audrey built in. Flash from this.
- `Audrey-II-FM1-<version>.fwsc`: the bare firmware image (the Workbench can't load it).
- `firmware-report.json`: FM1 Open's build report (RAM and flash use).
- `SHA256SUMS.txt`: checksums.
- License files: the firmware includes FM1 Open (GPL-3.0 with the FM1 SDK linking exception) and M-VAVE's binary
  SDK under its own terms, plus Audrey II's MIT code. Their license files are attached.

## How it was built

Built by GitHub Actions from the tagged commit with JieLi's PI32v2 toolchain 2.5.3 (clang 4.0.1), from JieLi's
public download. JieLi's current download has rebuilt copies of five toolchain programs (`clang.exe`,
`pi32v2-ld.exe`, `LLVMgold.dll`, `llvm-ar.exe`, `llvm-objcopy.exe`) whose checksums differ from the ones FM1 Open
pins, so the build accepts those five. Every other toolchain file, and all of FM1 Open's SDK, memory and link
checks, passed as normal.
