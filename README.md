# Audrey II for the M-VAVE FM-1

Audrey II is a droning horroscape generator built on simple physical-modelling principles. This fork runs it on
the **M-VAVE FM-1** pocket synth, on top of [FM1 Open](https://github.com/m-vave/fm1_open), the open firmware
M-VAVE published in October 2026.

FM1 Open keeps handling USB, MIDI, Bluetooth, the LCD and the Workbench updater. Audrey takes over the audio
interrupt, the panel and the screen. The original Audrey II, for the Daisy Seed and Synthux Simple, is
[Synthux-Academy/Audrey-II](https://github.com/Synthux-Academy/Audrey-II).

> **Status: untested on hardware.** The sound engine has been checked on a computer against the original Daisy
> engine, and the panel code against a simulated FM-1 (see [Testing](#testing)). The firmware itself has not been
> built with the JieLi toolchain or run on a real FM-1 yet. **Back up your FM-1 in the Workbench before flashing.**

<img src="doc/img/fm1/ui-string.png" width="240" alt="STRING page">

_The vortex beckons you. With trembling fingers, you ever so gently turn the mysterious knob within.
Gently, at first, the engine stirs and the arcane beast within awakens. Your pulse quickens.
It wants more. As you turn the knob further, a chilling draft fills the room. The tone swells.
You attempt to appease it with the other controls, but its cries merely evolve into something new,
equally terrifying and beautiful. A tear rolls down your cheek. The prophecy is fulfilled._

## Contents

- [How it sounds](#how-it-sounds)
- [Controls](#controls)
- [Flashing](#flashing)
- [Building the firmware](#building-the-firmware)
- [Testing](#testing)
- [How the port works](#how-the-port-works)
- [Hardware checklist](#hardware-checklist)
- [Repository layout](#repository-layout)
- [Credits and license](#credits-and-license)

## How it sounds

At the core of Audrey II is a [Karplus-Strong](https://en.wikipedia.org/wiki/Karplus%E2%80%93Strong_string_synthesis)
string, one of the simplest string-waveguide physical models.

The string's output goes through a soft-clipping distortion, then gentle lowpass and highpass filters, then a
reverb, and finally a longer delay line (the "body"). The body feeds back into the string.

Instead of the usual noise burst used to pluck a Karplus-Strong string, Audrey feeds it a constant stream of
inaudible white noise. So the instrument is silent until you raise the outer **feedback gain**. Then the loop
wakes up and a sound starts to build:

- the string length (**pitch**) sets the rough fundamental;
- everything else in the loop decides which overtones resonate and how the drone evolves.

The loop's output then goes through a tape-style echo whose feedback is meant to run away into endless,
saturating, warping repeats. A limiter sits at the very end.

## Controls

Audrey powers up silent. Turn **MAIN** (feedback gain) up to wake it.

The screen looks like the Audrey II panel: white knobs, gold rings and the panel's own labels. Along the bottom it
always shows four knobs, one above each of the FM-1's **K1–K4**, in the same left-to-right order. They work in
three pages that follow the signal flow. **FX** steps to the next page, and **E1** steps either way.

| | K1 | K2 | K3 | K4 |
|---|---|---|---|---|
| **STRING** | FEEDBACK | FREQUENCY | BODY | VOL |
| **TONE** | HIGHPASS | LOWPASS | DRY-WET (reverb) | DECAY (reverb) |
| **DELAY** | MIX (echo send) | REPEATS (echo feedback) | TIME | **!!** half-time switch |

**MAIN** is feedback gain on every page, so the "big knob" is always under your hand. On the STRING page K1 is
feedback too.

<img src="doc/img/fm1/ui-string.png" width="240" alt="STRING page"> <img src="doc/img/fm1/ui-tone.png" width="240" alt="TONE page"> <img src="doc/img/fm1/ui-delay.png" width="240" alt="DELAY page">

The top half shows the last knob you touched, large, with its full name, exact value and which knob and page it
lives on. Around it, the feedback vortex lights up ring by ring as feedback rises.

| Button / control | Action |
|---|---|
| **FX** | Next page (LED on = TONE or DELAY page) |
| **E1** | Previous / next page |
| **PLAY** | Toggle **!!**, the half-time echo (LED on = halved). K4 on the DELAY page does the same |
| **OCT− / OCT+** | Keyboard octave, −3 to 0. The default is −2, so the keys span F1 to G3 |
| Note keys | Set the string pitch chromatically. It glides, like turning FREQUENCY |
| **GLO** (hold) | Fine adjustment while turning a knob |
| **HOME** (hold) + turn | Reset that parameter to its power-up value (for **!!**: off) |
| MASTER pot | FM-1 master volume |

The footer shows the keyboard octave, **!! HALF** while the echo is halved, and the **peak audio CPU** (as a % of
one 128-sample block). **AUDIO OVERLOAD** appears if the audio interrupt ever misses its deadline.

K1–K4 are `encoders[2..5]`, MAIN is `encoders[6]` and E1 is `encoders[0]`, which is how FM1 Open's own screens
use them. Their physical positions haven't been checked on hardware yet. If a knob turns out to sit somewhere
unexpected, change `ENC_E1`, `ENC_K1` or `ENC_MAIN` in [`fm1/app/screen.c`](fm1/app/screen.c). The page contents
are the `pages` table in the same file.

There is no MIDI control of Audrey's parameters. Audio goes out through the FM-1's normal output path, including USB audio.

## Flashing

**Open the loader page: https://matheussouza9.github.io/audrey-II-fm1/** (the latest tagged release).

The online FM1 Workbench can only flash the firmware built into its own page: it has no option to load a `.fwsc`
file. So Audrey ships with its own loader page, `Audrey-II-FM1-Loader-<version>.html`. It uses FM1 Open's flashing
code with Audrey's firmware (and the original V15, for going back) inside the file. There is nothing to choose:
the page flashes exactly the build it came with.

1. Download `Audrey-II-FM1-Loader-<version>.html` from the [latest release](https://github.com/matheussouza9/audrey-II-fm1/releases),
   or build it yourself (below). Save it and open it in Chrome or Edge.
2. Connect the FM-1 over USB.
3. **Back up** your projects, samples and DX7 voices in the [online FM1 Workbench](https://open.m-vave.com/fm1-workbench)
   first. The loader page doesn't have backup tools.
4. Click **Connect FM-1**, tick the backup box and click **Feed me**. If the page says the FM-1 runs other firmware
   (for example original V15), tick *Force flash*, connect again and read the warning. Keep the device powered while
   it writes.
5. To go back, pick *Original V15* on the same page. FM1 Open itself comes from the online Workbench.

The release also has `Audrey-II-FM1-<version>.fwsc`, the bare firmware image, for reference. The Workbench can't load it.

## Building the firmware

### Requirements

- **Windows x64** with PowerShell. FM1 Open's build only runs on Windows.
- **JieLi PI32v2 toolchain 2.5.3** (clang 4.0.1 r3), with `bin\clang.exe` in its folder, normally installed at
  `C:\JL\pi32`. Download it from
  [JieLi's toolchain page](https://doc.zh-jieli.com/Tools/zh-cn/dev_tools/dev_env/jl_toolchain.html).
- Git, to fetch the FM1 Open submodule.

Every push of a `v*` tag builds the firmware on GitHub Actions ([`build.yml`](.github/workflows/build.yml)), tests it
in the emulator on both FM-1 flash chips, and only then publishes it as a pre-release. You can also run that workflow by hand from the Actions tab. To build on your own
Windows machine:

### Build

```powershell
git clone https://github.com/matheussouza9/audrey-II-fm1.git
cd audrey-II-fm1
git submodule update --init lib/fm1_open
$env:FM1_PI32_TOOLCHAIN = 'C:\JL\pi32'
powershell -ExecutionPolicy Bypass -File fm1\build.ps1 -SourceUrl https://github.com/matheussouza9/audrey-II-fm1/archive/refs/heads/main.zip
```

The outputs are `fm1\build\Audrey-II-FM1-Loader.html` (flash from this, as described above) and
`fm1\build\Audrey-II-FM1.fwsc` (the bare firmware). `-SourceUrl` is the HTTPS link to the matching source; the
loader page shows it, because the firmware is GPL. Without it only the `.fwsc` is built.

You can pass the toolchain path with `-Toolchain C:\JL\pi32` instead of setting `FM1_PI32_TOOLCHAIN`.

### What `build.ps1` does

1. Copies `lib/fm1_open` to `fm1/build/fm1_src`. The submodule itself is never modified.
2. Copies [`fm1/app`](fm1/app) and [`fm1/dsp`](fm1/dsp) into that copy's `app/` folder. Audrey's `screen.c`
   replaces the stock UI.
3. Makes three edits to `app/board/audio.c` so the audio interrupt calls `audrey_render()` instead of the stock
   instrument. The build stops if any edit doesn't match exactly once, for example after an FM1 Open update.
4. Runs FM1 Open's own `sdk/Build.ps1 -FirmwareOnly`. That script checks the SDK and toolchain, checks that the
   audio code sits in fast RAM, and requires enough RAM left for the heap.
5. Copies the result to `fm1/build/Audrey-II-FM1.fwsc` and prints how much RAM is left.
6. With `-SourceUrl`, fills [`fm1/web/Loader.html.in`](fm1/web/Loader.html.in) with the firmware, the original V15
   image, FM1 Open's `sdk/WebUpdate.js` flashing script and the license notices. The result is a single
   `Audrey-II-FM1-Loader.html`. It has no synth simulator, unlike FM1 Open's own Workbench page.

### How the release is built

Releases are built by GitHub Actions from the tagged commit with JieLi's PI32v2 toolchain 2.5.3 (clang 4.0.1), from
JieLi's public download. JieLi's current download has rebuilt copies of five toolchain programs (`clang.exe`,
`pi32v2-ld.exe`, `LLVMgold.dll`, `llvm-ar.exe`, `llvm-objcopy.exe`) whose checksums differ from the ones FM1 Open
pins, so the build accepts those five. Every other toolchain file, and all of FM1 Open's SDK, memory and link
checks, passed as normal.

### Echo length vs RAM

The echo is capped at **450 ms**. The FM-1 has limited RAM that it shares with FM1 Open, and a longer echo
leaves the firmware too little to start. The build stops with a message if there isn't enough left. To try another
length:

```powershell
powershell -ExecutionPolicy Bypass -File fm1\build.ps1 -EchoMs 300
```

Each extra 100 ms of echo costs 8.8 KB of RAM. If the build stops with *"Only … bytes of heap are left"*, lower
`-EchoMs`.

## Testing

The sound engine and the panel code can be tested on Linux or macOS, with no FM-1 and no JieLi toolchain. You need
gcc/g++, make and Python 3.

```sh
git submodule update --init lib/DaisySP lib/fm1_open
make -C fm1/host test
make -C fm1/host sanitize
```

| Test | What it checks |
|---|---|
| `test_math` | The FM-1 SDK has no `sinf`/`powf`, so the port has its own math. Checked against the C library, within 1e-6. |
| `test_modules` | Each ported module against the original Daisy C++ class, on the same input. The string and filters match to float rounding and the reverb to about −100 dB. The echo differs on purpose, because it runs at half rate. |
| `render_wav` + `ref_render` + `compare.py` | Seven presets rendered through the port and through the **original Daisy engine** (`Source/` + DaisySP). Audrey is chaotic, so the two renders drift apart sample by sample and are compared statistically: loudness within 1 dB, brightness (spectral centroid) within 10%, and silence at zero feedback. The WAVs are kept in `fm1/host/build/wav` for listening. |
| `ui_sim` | Drives `fm1/app/screen.c` through a simulated FM-1 (encoders, keys, buttons), checks the engine receives the right values, and saves screenshots of the LCD. |
| `sanitize` | Runs the port under AddressSanitizer and UndefinedBehaviorSanitizer. |

### Testing on the FM-1's two flash chips

FM-1 units come with one of two flash memory chips: the original Puya P25Q80, and the UC25HQ80 that units sold
since autumn 2026 carry. Some firmware only works with one of them. Every release is run in an FM-1 emulator, once
per chip, as two parallel jobs on GitHub Actions: it must start, play and keep what you save after a restart. The
release is only published if both pass. To run the same check yourself, with the `tools/fm1-chiptest` submodule:

```sh
git submodule update --init tools/fm1-chiptest
./tools/fm1-chiptest/fm1-chiptest --firmware Audrey-II-FM1-v0.1.0.fwsc
```

## How the port works

FM1 Open's audio interrupt (`app/board/audio.c`) is open source. Every 128 samples it asks the closed M-VAVE
instrument for a block of audio. The build changes that one call so Audrey renders instead. Everything else in
FM1 Open (USB, MIDI, the master volume, the LCD driver, the Workbench updater) stays as it is.

The FM-1 forces some changes compared with the original Daisy hardware:

| | Daisy Seed (original) | FM-1 (this fork) |
|---|---|---|
| CPU / RAM | STM32H750, 64 MB SDRAM | JieLi AC791N, ~511 KB RAM shared with FM1 Open |
| Language | C++ with libDaisy/DaisySP | C (FM1 Open's build only compiles C), no math library |
| Sample rate | 48 kHz | 44.1 kHz (fixed by the FM-1) |
| Echo | 5 s, float, full rate | **450 ms** by default, 16-bit, half rate (22.05 kHz), stereo |
| Reverb and body delay | float | 24-bit float (packed) |
| Audio input | optional stereo mod | none (the FM-1 has no analogue input) |
| Controls | 11 pots and a toggle | K1–K4 on three pages, MAIN for feedback, keys, buttons, master pot |

The signal flow, parameter ranges and curves are the same as the original.

The storage formats come from measurements, not guesswork:

- Storing the reverb in plain 16-bit adds a noise floor around −75 dB. That's louder than the −90 dB noise that
  excites the string, and it audibly changed how the drone builds up.
- The feedback loop needs at least 14 bits of precision and float's full range, because at maximum decay the
  reverb's delay lines reach values around 260. A 24-bit float (the top three bytes of a normal float) covers both.
- The echo has the most memory and the least need for precision, so it's 16-bit at half the sample rate. The tape
  character hides the lower bandwidth.

## Hardware checklist

Nobody has run this on a real FM-1 yet. To do:

- [ ] The firmware links (the RAM fits) and flashes through the Workbench.
- [ ] Silent at boot. The feedback swell behaves like the Daisy unit.
- [ ] Every encoder, page and key works, and K1–K4 on the screen line up with the physical knobs.
- [ ] The footer CPU stays under ~60%, and no **AUDIO OVERLOAD** appears with heavy settings.
- [ ] USB audio carries the output. The MASTER pot works.
- [ ] Incoming MIDI and Workbench project operations don't hang the panel. The stock instrument is never rendered,
      and FM1 Open's `fm1_engine_pause()` looks like a plain counter, but it's closed code.
- [ ] Going back to stock firmware through the Workbench works.

Please open an issue with what you find.

## Repository layout

```
fm1/
  dsp/        the sound engine in portable C: string, filters, reverb, echo, limiter, parameters, math
  app/        FM-1 glue: audio render hook and the panel/screen UI (replaces FM1 Open's screen.c)
  host/       Linux/macOS tests: math, per-module and whole-engine comparison, UI simulation
  build.ps1   Windows firmware build
lib/
  fm1_open/   M-VAVE FM1 Open V14 (submodule)
  DaisySP/    used only by the host tests, to render the original engine (submodule)
Source/       the original Daisy C++ engine, kept as the reference the port is tested against
doc/img/fm1/  screenshots
```

The Daisy build files (`Source/`, `FeedbackSynth_main.cpp`, `Makefile`, `lib/libDaisy`) are unchanged from
upstream. This fork doesn't maintain them. They're kept so the host tests can compare against the original
engine. For the Daisy instrument, see the [upstream repository](https://github.com/Synthux-Academy/Audrey-II).

## Credits and license

- [Nick Donaldson](https://github.com/ndonald2): Audrey II concept and original firmware
- [Roey Tsemah](https://github.com/roeytsemah): visual and hardware design
- Sean Costello: the Csound `reverbsc` opcode, by way of DaisySP (Electrosmith)
- [M-VAVE](https://github.com/m-vave/fm1_open): FM1 Open

See [CREDITS.md](CREDITS.md).

The sound engine in `fm1/dsp`, and the rest of Audrey II, are under the MIT License (see [`LICENSE`](LICENSE)).
Parts of it are ported from DaisySP (MIT).

The files in `fm1/app` link against FM1 Open and reuse its font, so they're under GPL-3.0 with the FM1 SDK linking
exception. The FM-1 firmware also includes M-VAVE's closed engine library, which has its own SDK terms. So
any firmware binary you share is distributed under FM1 Open's terms. Ship `lib/fm1_open/LICENSE.md` and
`lib/fm1_open/THIRD_PARTY.md` with it.
