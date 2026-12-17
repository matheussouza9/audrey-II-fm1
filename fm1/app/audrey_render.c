/* SPDX-License-Identifier: GPL-3.0-only WITH GPL-3.0-linking-exception
 * Audrey II for M-VAVE FM-1: block render glue between the FM-1 audio ISR
 * and the portable engine in audrey_synth.c. */
#include "audrey_render.h"
#include "audrey_synth.h"

_Static_assert(FM1_SAMPLE_RATE == AUDREY_SR, "FM-1 sample rate changed");
_Static_assert(FM1_BLOCK_FRAMES == AUDREY_BLOCK_FRAMES, "FM-1 block size changed");
_Static_assert(FM1_BLOCK_FRAMES % AUDREY_SUBBLOCK == 0, "sub-block must divide the block");

static float render_l[FM1_BLOCK_FRAMES], render_r[FM1_BLOCK_FRAMES];
static volatile uint32_t render_ready;

void audrey_render_init(void)
{
    if (render_ready) return;
    audrey_synth_init();
    render_ready = 1;
}

static inline __attribute__((always_inline)) int32_t to_q23(float x)
{
    if (x >= 1.0f) return 8388607;
    if (x <= -1.0f) return -8388608;
    return (int32_t)(x * 8388607.0f);
}

FM1_AUDIO_CODE int audrey_render(int32_t *output, unsigned frames)
{
    if (!output || frames != FM1_BLOCK_FRAMES) return -1;
    if (!render_ready) {
        for (unsigned i = 0; i < FM1_BLOCK_WORDS; ++i) output[i] = 0;
        return 0;
    }
    audrey_synth_render(render_l, render_r, FM1_BLOCK_FRAMES);
    for (unsigned i = 0; i < FM1_BLOCK_FRAMES; ++i) {
        output[2 * i] = to_q23(render_l[i]);
        output[2 * i + 1] = to_q23(render_r[i]);
    }
    return 0;
}
