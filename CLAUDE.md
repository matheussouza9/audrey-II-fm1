# Audrey II for the M-VAVE FM-1: notes for future sessions

## RAM / heap is the boot-critical budget (found 2026-12-17)

FM1 Open's link check only requires 49,152 bytes of heap, but the vendor radio
calibration and settings code needs about 96 KB at run time. Below that the
firmware asks for a chip reset (the `PR_PWR` register, not the watchdog) every
~271 ms and never reaches `fm1_audio_start`: no audio, display never turns on.

v0.1.0 shipped with an 850 ms echo (55 KB of heap) and boot-looped in fm1-emu.

Bisect, fm1-emu on the UC25HQ80 flash chip, 800 ms run, echo cap vs heap:

| Echo | Heap | Result |
|---|---|---|
| 200 ms | 112 KB | boots like stock |
| 350 ms | 98.6 KB | boots |
| 400 ms | 94.2 KB | resets forever |
| 450 ms | 89.8 KB | resets forever |
| 500 ms | 85.4 KB | resets forever (every 124 ms) |
| 650 ms | 72.1 KB | no reset, no audio |
| 850 ms | 55 KB | resets forever |

The table is from before the `fm_factory.c` trim, which gave back 16.3 KB:
450 ms then leaves 106 KB and boots, so the pass point follows the heap, not
the echo length.

The pass point is a cliff, not a slope. The default is 450 ms (~106 KB, since `fm1/app/fm_factory.c` stopped expanding the 16 KB FM bank into RAM; run 50144379064 passed both chips) and
`fm1/build.ps1` refuses to produce a build with less than 100 KB of heap. Each
extra 100 ms of echo costs 8.8 KB. Stock FM1 Open V14 has ~246 KB of heap.

Ruled out: the settings-storage (VM) size (padding the image to stock's size
changed nothing), the LCD wait, the watchdog, the init order.

## Testing a build

fm1-chiptest lives in the repo as a submodule (`tools/fm1-chiptest`, run
`git submodule update --init tools/fm1-chiptest`); run it as
`./tools/fm1-chiptest/fm1-chiptest FILE.fwsc`. It downloads the emulator to
`~/.cache/fm1-chiptest/` the first time. Keep scratch output in the ignored
folders (`work/`, `tmp/`, `scratch/`, `shots/`, `downloads/`).

- Always test on **both** flash chips (Puya P25Q80 `85 60 14` and UC25HQ80
  `B3 60 14`). Locally run `fm1-chiptest` with no `--chips`. CI passes `--chips`
  per matrix leg, but the matrix is generated from the tool's own chip list, so
  no chip can be skipped.
- A healthy boot looks like stock FM1 Open V14: one chip reset at ~283 ms, then
  audio halves > 0 and `display_on=true`. A reset every ~271 ms is the heap bug.
- Useful emulator switches: `FM1_RESET_TRACE=1` (who asked for each reset),
  `FM1_FLASH_TRACE=1`, `--break-pc ADDR` with `FM1_BREAK_PCS`, `--watch ADDR`,
  `--steps N` (prints the last PCs). Map addresses come from the CI `link-maps`
  artifact.
- The CI input `echo_ms` builds a different echo cap without a commit. (A
  stock FM1 Open V14 "control" job existed to compare emulator runs; it was
  removed on 2026-12-17, see git history before 2b71959 to bring it back.)
- Never flash the only FM-1 until the emulator boot test passes on both chips.
  Recovery routes are in the README.

## CI (`.github/workflows/build.yml`, display name "CI")

Jobs: `build` (Windows, firmware + loader page + link maps) -> `chips` (lists the
chips from fm1-chiptest itself) -> `test` (Linux matrix, one parallel job per
flash chip, emulator pinned by SHA-256) -> `release` and `pages` (tags only;
they need every `test` leg to pass). The JieLi toolchain setup is the
composite action `.github/actions/jieli-toolchain`; it caches the unpacked
toolchain (key `jieli-toolchain-v1-<hash of lib/fm1_open/sdk/manifest.json>`;
bump `v1` to force a re-download). Run it with
`gh workflow run build.yml --ref main -f echo_ms=250`.

## Look at the screen

When designing or changing the UI (`fm1/app/screen.c`, `audrey_render.c`), render
the panel in the emulator and look at it. The chiptest `LCD=N` figure is only a
count of screen updates (it must be above zero), not a check of how it looks.

```fish
mkdir -p work; ~/.cache/fm1-chiptest/bin/fm1-emu-0.5.1-linux-x86_64/fm1-live --fwsc FILE.fwsc --flash-chip uc25hq80 --shot 1500; magick work/panel.ppm panel.png
```

`--shot MS` writes `work/panel.ppm` (add `--lcd-only` for the 240x240 screen alone);
`FM1_BENCH_KEYS='T:PLAY,T:e0:+3'` scripts button and encoder input at given times.
Run it in a scratch directory and open the PNG.

## The loader page cannot tell which flash chip is fitted

FM1 Open's update protocol (`sdk/WebUpdate.js`) only returns an identity string
(`FM-1_015`, `FM-1_8xxxxxx`, `ota-...`); there is no flash-chip ID query, so the
page cannot block "an unsupported chip". Adafruit's flasher asks the user instead
("Newer flash chip" switch). The user decided on 2026-12-17 not to add a chip
check or picker to the loader page. The vendor OTA loader's support for the
UC25HQ80 is unverified; chiptest only covers the running firmware.

## Workflow

- The user's login shell is fish: write loops as `for ...; ...; end`.
- Pushes use the `matheussouza9` gh token over HTTPS (the SSH remote belongs to
  another account): `git -c credential.helper= -c "http.extraheader=Authorization: Basic $(printf 'x-access-token:%s' "$(gh auth token)" | base64 -w0)" push https://github.com/matheussouza9/audrey-II-fm1.git <ref>`
- Commit as Matheus Souza `6036320+matheussouza9@users.noreply.github.com`
  (no global git identity is configured).
- Releases: delete the GitHub release and remote tag, re-create the annotated
  tag, push (CI builds the release and the GitHub Pages loader page).
  The release notes are the annotated tag's message (`git tag -a vX.Y.Z` with a
  body); CI refuses a lightweight or empty tag and appends `fm1/release-notes.md`
  (install, files) under it.
