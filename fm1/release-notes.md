## Release notes

**v0.1.1 fixes the boot loop in v0.1.0.** v0.1.0 had an 850 ms echo that left too little RAM for FM1 Open's
radio code, so the FM-1 reset over and over and never reached audio.

- The echo is capped at 450 ms (it was 850 ms). The default echo time is 0.1 s.
- The unused 16 KB FM voice table is no longer kept in RAM, which leaves about 106 KB of heap.
- The build and the release now stop if less than 100 KB of heap is left.
- Boots, plays and keeps saved settings in the FM-1 emulator on both flash chips (Puya P25Q80 and UC25HQ80).

> **Untested on hardware.** This firmware has never run on a real FM-1. The sound engine and panel code are
> tested on a computer against the original Daisy engine, but nobody has flashed it yet. **Back up your projects,
> samples and DX7 voices in the FM1 Workbench first.** You can return to stock firmware through the Workbench page.
> If you try it, please open an issue with what happens.

## Install

See [Flashing in the README](https://github.com/matheussouza9/audrey-II-fm1#flashing). Download
`Audrey-II-FM1-Loader-<version>.html` below and open it in Chrome or Edge.

## Files

- `Audrey-II-FM1-Loader-<version>.html`: the loader page with Audrey built in. Flash from this.
- `Audrey-II-FM1-<version>.fwsc`: the bare firmware image (the Workbench can't load it).
- `firmware-report.json`: FM1 Open's build report (RAM and flash use).
- `SHA256SUMS.txt`: checksums.
- License files: the firmware includes FM1 Open (GPL-3.0 with the FM1 SDK linking exception) and M-VAVE's binary
  SDK under its own terms, plus Audrey II's MIT code. Their license files are attached.
