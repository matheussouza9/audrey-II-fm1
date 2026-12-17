<!-- The notes at the top of each release come from the annotated tag message; CI puts this file under them.
     <version> is replaced with the tag name. -->
> **Untested on hardware.** This firmware has never run on a real FM-1. The sound engine and panel code are
> tested on a computer against the original Daisy engine, but nobody has flashed it yet. **Back up your projects,
> samples and DX7 voices in the FM1 Workbench first.** You can return to stock firmware through the Workbench page.
> If you try it, please open an issue with what happens.

## Install

See [Flashing in the README](https://github.com/matheussouza9/audrey-II-fm1#flashing).

## Files

- `Audrey-II-FM1-Loader-<version>.html`: the loader page with Audrey built in. Flash from this.
- `Audrey-II-FM1-<version>.fwsc`: the bare firmware image (the Workbench can't load it).
- `firmware-report.json`: FM1 Open's build report (RAM and flash use).
- `SHA256SUMS.txt`: checksums.
- License files: the firmware includes FM1 Open (GPL-3.0 with the FM1 SDK linking exception) and M-VAVE's binary
  SDK under its own terms, plus Audrey II's MIT code. Their license files are attached, plus DaisySP's MIT license
  (`DAISYSP-LICENSE.txt`) and the exact FM1 Open source link (`FM1-OPEN-SOURCE.txt`).
