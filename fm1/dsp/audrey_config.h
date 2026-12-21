/* Audrey II for M-VAVE FM-1: build configuration and memory budget.
 * SPDX-License-Identifier: MIT
 *
 * The FM-1 has no external RAM: every buffer below lives in the ~511 KB of
 * internal RAM0, shared with the FM1 Open SDK (≈147 KB) and the app layer.
 * Tune the caps here if the device link reports RAM overflow.
 */
#ifndef AUDREY_CONFIG_H
#define AUDREY_CONFIG_H

#include <stddef.h>
#include <stdint.h>

/* Fixed by the FM-1 audio hardware (fm1_block.h). */
#define AUDREY_SR             44100
#define AUDREY_BLOCK_FRAMES   128
/* Parameters are smoothed and applied once per sub-block. 16 frames gives a
 * 2756 Hz control rate, close enough to the Daisy build (12 kHz) that pitch
 * glides do not zipper. */
#define AUDREY_SUBBLOCK       16

/* Karplus-Strong line: the lowest string pitch is MIDI 16 (20.6 Hz), which
 * needs ~2141 samples at 44.1 kHz plus Hermite read margin. Float storage:
 * the instrument relies on -90 dBFS noise building up, which 16 bits can't hold. */
#define AUDREY_KS_LEN         2176

/* Body (outer feedback) delay: up to 0.1 s, packed 24-bit float storage
 * (15-bit mantissa keeps relative precision for the quiet build-up). */
#define AUDREY_BODY_MAX_S     0.1f
#define AUDREY_BODY_LEN       4416

/* Tape echo runs at half rate (22.05 kHz) with int16 storage. The 800 Hz
 * band-pass in its loop removes everything near the lowered Nyquist anyway.
 * Daisy allows 5 s; the FM-1 caps it at AUDREY_ECHO_MAX_MS. Each extra 100 ms
 * costs 8.8 KB of RAM0. The default is 450 ms because the vendor code needs
 * heap at run time, not only at link time: the vendor code needs about 96 KB,
 * although the SDK's link check only asks for 49,152 bytes. With app/fm_factory.c
 * trimmed to 128 bytes (16 KB freed), 450 ms leaves about 106 KB and boots on
 * both flash chips; before that change 450 ms left 89.8 KB and reset forever. fm1/build.ps1 prints the heap after every link and refuses to
 * produce a build below 100 KB.
 * Override with -DAUDREY_ECHO_MAX_MS=... (also raise AUDREY_RAM_BUDGET). */
/* Release label shown beside the title. fm1/build.ps1 replaces this line with
 * the tag (or dev-<sha>); keep it to 12 characters or fewer, A-Z a-z 0-9 . - */
#define AUDREY_VERSION        "dev"

#ifndef AUDREY_ECHO_MAX_MS
#define AUDREY_ECHO_MAX_MS    450
#endif
#define AUDREY_ECHO_MAX_S     ((float)AUDREY_ECHO_MAX_MS / 1000.0f)
#define AUDREY_ECHO_SR        (AUDREY_SR / 2)
#define AUDREY_ECHO_LEN       (AUDREY_ECHO_MAX_MS * AUDREY_ECHO_SR / 1000 + 4)
/* int16 scale for echo storage: full scale = ±4.0 */
#define AUDREY_ECHO_SCALE     8192.0f

/* ReverbSc: eight lines totalling ~22.7k samples at 44.1 kHz, stored as
 * packed 24-bit floats (3 bytes each, see audrey_engine.c). */
#define AUDREY_REVERB_LEN     22800

/* Silence gate: when the output peak stays below AUDREY_GATE_THRESHOLD (about
 * -80 dBFS at the output) for AUDREY_GATE_HOLD_MS, the engine sleeps and the
 * audio ISR emits zeros; any parameter write or half-time toggle wakes it on
 * the next block. The hold window is the tail-decay countdown: reverb and
 * echo tails must stay below the threshold that long before sleeping, so a
 * long tail is never cut. */
#ifndef AUDREY_GATE_THRESHOLD
#define AUDREY_GATE_THRESHOLD 1.0e-4f
#endif
#ifndef AUDREY_GATE_HOLD_MS
#define AUDREY_GATE_HOLD_MS   500
#endif
#define AUDREY_GATE_HOLD_BLOCKS ((unsigned)(AUDREY_GATE_HOLD_MS * AUDREY_SR / (1000u * AUDREY_BLOCK_FRAMES)))

#define AUDREY_BUFFER_BYTES \
    (2 * AUDREY_KS_LEN * sizeof(float) + 2 * AUDREY_BODY_LEN * 3 + \
     2 * AUDREY_ECHO_LEN * sizeof(int16_t) + AUDREY_REVERB_LEN * 3)

/* RAM0 is 511 KB. Estimated from the SDK archive and linker script: the SDK
 * takes ~223 KB, the stock app files ~27 KB, the Audrey UI and audio DMA
 * ~15 KB, and the SDK build refuses to link with < 48 KB left for its heap.
 * That leaves ~200 KB for these buffers. */
#ifndef AUDREY_RAM_BUDGET
#define AUDREY_RAM_BUDGET     (200u * 1024u)
#endif
#ifdef __cplusplus
static_assert(AUDREY_BUFFER_BYTES <= AUDREY_RAM_BUDGET, "Audrey buffers exceed FM-1 RAM budget");
#else
_Static_assert(AUDREY_BUFFER_BYTES <= AUDREY_RAM_BUDGET, "Audrey buffers exceed FM-1 RAM budget");
#endif

/* Code/data placement. On the device, audio-path code must live in RAM
 * (.volatile_ram_code) so it keeps running while Flash is being programmed. */
#if defined(FM1_HOST_TEST) || !defined(__GCC_PI32V2__)
#define AUDREY_AUDIO_CODE
#define AUDREY_AUDIO_DATA
#else
#define AUDREY_AUDIO_CODE __attribute__((section(".volatile_ram_code")))
#define AUDREY_AUDIO_DATA __attribute__((section(".volatile_ram.fm1"), aligned(4)))
#endif

/* Load profiler clock: the FM-1 audio timer (same register FM1 Open's audio ISR
 * uses for peak_ticks). It counts up and wraps at its period register. Host
 * builds have no timer, so the profiler reads zeros. */
#if defined(FM1_HOST_TEST) || !defined(__GCC_PI32V2__)
#define AUDREY_TICKS()        0u
#define AUDREY_TICKS_PERIOD() 0u
#else
#define AUDREY_TICKS()        (*(volatile uint32_t *)0x1eef0f0U)
#define AUDREY_TICKS_PERIOD() (*(volatile uint32_t *)0x1eef0f4U)
#endif

#define AUDREY_INLINE static inline __attribute__((always_inline))

#endif
