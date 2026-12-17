# Audrey II for the M-VAVE FM-1

A port of the Audrey II feedback drone engine to the M-VAVE FM-1 pocket synth. It runs on
[FM1 Open](https://github.com/m-vave/fm1_open), the open firmware M-VAVE published in October 2026.
FM1 Open keeps the SDK's USB, MIDI, Bluetooth, LCD and Workbench updater. Audrey takes over the audio
interrupt, the panel and the screen.

> **Status: untested on hardware.** The DSP is checked on a computer against the original Daisy engine, and so is the
> panel UI against a mock SDK (see [Testing](#testing)). The firmware build and the device behaviour are
> not verified yet. Back up your FM-1 in the Workbench before flashing.

## What's different from the Daisy build

The signal flow, parameter ranges and curves are the same as the Daisy build (see the main README). The FM-1
hardware forces a few changes:

| | Daisy Seed | FM-1 |
|---|---|---|
| CPU / RAM | STM32H750 + 64 MB SDRAM | JieLi AC791N, ~511 KB internal RAM shared with the SDK |
| Sample rate | 48 kHz | 44.1 kHz (fixed by the FM-1) |
| Echo max time | 5 s | **1 s** by default (`AUDREY_ECHO_MAX_MS`, see below) |
| Echo engine | float, full rate | 16-bit, half rate (22.05 kHz), stereo |
| Reverb, body delay | float | packed 24-bit float (15-bit mantissa) |
| Audio input | optional stereo mod | none (the FM-1 has no analogue input) |
| Controls | 11 pots + toggle | 7 encoders on two pages, keys, buttons, master pot |

Storage formats were chosen from host measurements, not guesses. Plain 16-bit storage in the reverb
adds a quantization floor at about -75 dB. That is louder than Audrey's -90 dBFS excitation noise, and it audibly
changed how the drone builds. The feedback loop needed at least 14 mantissa bits and the full float exponent
range: at maximum decay the reverb lines reach about 260.

## Controls

| Control | Page **LOOP** | Page **ECHO** |
|---|---|---|
| MAIN encoder | Feedback gain (the "big knob") | – |
| E1 | Pitch (string frequency) | – |
| E2 | Body (feedback delay) | – |
| K1 | Lowpass | Echo send |
| K2 | Highpass | Echo time |
| K3 | Reverb mix | Echo feedback |
| K4 | Reverb decay | Output level (into the limiter) |

| Button / control | Action |
|---|---|
| **FX** | Switch page (LED on = ECHO page) |
| **PLAY** | Half-time echo, like the Daisy delay switch (LED on = halved) |
| **OCT− / OCT+** | Keyboard octave, −3…0. The default is −2, so the keys span F1…G3 |
| **GLO** (hold) | Fine adjustment while turning |
| **HOME** (hold) + turn | Reset that parameter to its power-up value |
| Note keys | Set the string pitch chromatically (glides like the pitch knob) |
| MASTER pot | FM-1 master volume |

Audrey powers up silent. Turn MAIN (feedback gain) up to wake it.

The footer shows the echo mode, the keyboard octave and **peak audio CPU** (% of one 128-frame block).
**AUDIO OVERLOAD** appears if the audio interrupt misses a deadline.

Encoder names follow FM1 Open's numbering (`encoders[0..6]`). If a knob turns out to sit somewhere unexpected
on the panel, change the `encoder` column in the `page_loop` and `page_echo` tables in
[`app/screen.c`](app/screen.c).

## Building

The firmware build needs **Windows x64** and **JieLi toolchain 2.5.3**. This is FM1 Open's requirement; see
[`lib/fm1_open/README.md`](../lib/fm1_open/README.md) for the installer link.

```powershell
git submodule update --init lib/fm1_open
$env:FM1_PI32_TOOLCHAIN = 'C:\JL\pi32'
powershell -ExecutionPolicy Bypass -File fm1\build.ps1
```

`build.ps1` does the following:

1. Copies `lib/fm1_open` to `fm1/build/fm1_src`.
2. Overlays [`app/`](app) and [`dsp/`](dsp) onto its `app/` folder. Audrey's `screen.c` replaces the stock UI.
3. Patches `app/board/audio.c` (three anchored edits) so the audio interrupt calls `audrey_render()` instead of
   `fm1_engine_render()`.
4. Runs FM1 Open's `sdk/Build.ps1 -FirmwareOnly`. That script verifies the SDK and toolchain, checks that audio
   code sits in SRAM, and requires at least 48 KB of RAM left for the heap.

The result is `fm1/build/Audrey-II-FM1.fwsc`.

### Echo length vs RAM

The 1 s echo default comes from an estimate of the SDK's RAM use (≈223 KB for the SDK, ≈27 KB for the stock app files). The
real number is only known after linking, so `build.ps1` ends by printing the heap left over and how many
milliseconds the echo could grow:

```powershell
powershell -ExecutionPolicy Bypass -File fm1\build.ps1 -EchoMs 1400
```

Each 100 ms of stereo echo costs 8.8 KB. If the link fails with *"FM1 runtime heap is … bytes"*, lower `-EchoMs`.

## Flashing

1. Open the [FM1 Workbench](https://open.m-vave.com/fm1-workbench) in Chrome or Edge and connect the FM-1 over USB.
2. **Back up** your projects, samples and voices first.
3. Update with `Audrey-II-FM1.fwsc` and keep the device powered while it writes.
4. To go back, use the Workbench to install stock V15 or FM1 Open again.

## Testing

Everything below runs on Linux/macOS without the JieLi toolchain:

```sh
git submodule update --init lib/DaisySP lib/fm1_open
make -C fm1/host test
```

- `test_math`: the libm-free math (the SDK has no `sinf`/`powf`) against libm. All values are within 1e-6 relative.
- `test_modules`: each ported module against the original class on the same input. KS string and biquads
  match to float rounding, reverb to about -100 dB. The echo differs by design (half rate).
- `render_wav` + `ref_render` + `compare.py`: seven presets rendered through the port and through the **original
  Daisy C++ engine** (`Source/` + DaisySP), then compared on loudness and spectral centroid. Audrey is chaotic,
  so the renders diverge sample by sample but have to agree statistically: within 1 dB and 10%, and silent at zero feedback.
  The WAVs are kept in `fm1/host/build/wav` for listening.
- `ui_sim`: drives `app/screen.c` through a mock SDK (encoders, keys, buttons), checks the engine received the
  values, and writes LCD screenshots (`ui_*.ppm`).
- `make -C fm1/host sanitize`: the port under ASan/UBSan.

### Hardware checklist

These need a real FM-1:

- [ ] Firmware links (RAM fits) and flashes.
- [ ] Silent at boot; the feedback swell behaves like the Daisy unit.
- [ ] Every encoder, page and key works, and the knob positions match the on-screen labels.
- [ ] Footer CPU stays under ~60% and no **AUDIO OVERLOAD** appears with heavy settings.
- [ ] USB audio carries the output; the MASTER pot works.
- [ ] Incoming MIDI and Workbench project operations don't hang the panel. The stock instrument is never rendered,
      and FM1 Open's `fm1_engine_pause()` looks like a plain counter (38 bytes, no calls), but it's closed code.
- [ ] Going back to stock firmware through the Workbench works.

## Layout

```
fm1/
  dsp/     portable C engine (MIT): engine, parameters, limiter, libm-free math
  app/     FM-1 app overlay (GPL-3.0 + SDK linking exception): render glue, panel UI
  host/    host tests: math, module and engine comparison, UI simulation
  build.ps1
```

## Licensing

The DSP in `fm1/dsp` is MIT, like the rest of Audrey II. Parts of it are ported from DaisySP (MIT), and ReverbSc
comes from Sean Costello's Csound opcode by way of DaisySP. The files in `fm1/app` link against FM1 Open and reuse
its font, so they are GPL-3.0 with the FM1 SDK linking exception. The built firmware is therefore distributed
under FM1 Open's terms. Keep `lib/fm1_open/LICENSE.md` and `THIRD_PARTY.md` with any binary you share.
