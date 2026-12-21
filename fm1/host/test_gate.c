/* Host test for the silence gate in fm1/dsp/audrey_synth.c.
 * Usage: test_gate  (exit code 0 = pass).
 *
 * The control task is modelled as a series of audrey_synth_set()/set_half_time
 * calls; between them no control writes happen (idle knobs), which is exactly
 * when the gate is allowed to close. */
#include <math.h>
#include <stdio.h>
#include "audrey_synth.h"

/* The device audio ISR calls audrey_synth_render once per 128-frame block;
 * the gate counts blocks, so the test must use the same call shape. */
static float lbuf[AUDREY_BLOCK_FRAMES], rbuf[AUDREY_BLOCK_FRAMES];

/* Render one audio block; return its peak abs output. */
static float render_block(void)
{
    audrey_synth_render(lbuf, rbuf, AUDREY_BLOCK_FRAMES);
    float peak = 0.0f;
    for (unsigned i = 0; i < AUDREY_BLOCK_FRAMES; ++i) {
        const float a = fabsf(lbuf[i]), b = fabsf(rbuf[i]);
        if (a > peak) peak = a;
        if (b > peak) peak = b;
    }
    return peak;
}

static int all_zero(void)
{
    for (unsigned i = 0; i < AUDREY_BLOCK_FRAMES; ++i)
        if (lbuf[i] != 0.0f || rbuf[i] != 0.0f) return 0;
    return 1;
}

/* Wait until the gate closes; returns the block index or -1. prev_peak receives
 * the previous block's peak so the caller can check for a click at closing. */
static int wait_closed(float *prev_peak, unsigned max_blocks)
{
    float last = 0.0f;
    for (unsigned b = 0; b < max_blocks; ++b) {
        const float p = render_block();
        if (all_zero()) {
            if (prev_peak) *prev_peak = last;
            return (int)b;
        }
        last = p;
    }
    return -1;
}

int main(void)
{
    int fail = 0;
    const unsigned hold = AUDREY_GATE_HOLD_BLOCKS;
    const unsigned eight_s = 8u * AUDREY_SR / AUDREY_BLOCK_FRAMES;

    /* 1. Loud, then feedback to its floor: the gate must close, but only
     *    after the tails decayed below the threshold for the hold window,
     *    and the block before closing must already be below the threshold
     *    (no click). */
    audrey_synth_init();
    /* The feedback synth builds up from the -90 dBFS noise floor over a
     * few body-delay round trips, so give it a second at max feedback. */
    audrey_synth_set(AUDREY_FEEDBACK_GAIN, 1.0f);
    float warm = 0.0f;
    for (unsigned i = 0; i < AUDREY_SR / AUDREY_BLOCK_FRAMES; ++i) {
        const float p = render_block();
        if (p > warm) warm = p;
    }
    if (warm < 1e-3f) { printf("FAIL: no sound after feedback up (peak %g)\n", (double)warm); fail = 1; }

    audrey_synth_set(AUDREY_FEEDBACK_GAIN, 0.0f);
    float pre_close = 0.0f;
    int closed_at = wait_closed(&pre_close, eight_s);
    if (closed_at < 0) {
        printf("FAIL: gate never closed after silence\n");
        fail = 1;
    } else {
        if ((unsigned)closed_at < hold) { printf("FAIL: closed after %d blocks, hold is %u\n", closed_at, hold); fail = 1; }
        if (pre_close >= AUDREY_GATE_THRESHOLD) { printf("FAIL: clicked at closing (peak %g)\n", (double)pre_close); fail = 1; }
        for (int i = 0; i < 300; ++i)
            if (!all_zero()) { printf("FAIL: gate reopened on its own\n"); fail = 1; break; }
    }

    /* 2. A parameter write wakes the engine on the next block. */
    audrey_synth_set(AUDREY_FEEDBACK_GAIN, 0.8f);
    if (render_block() == 0.0f) { printf("FAIL: no wake on parameter write\n"); fail = 1; }

    /* 3. While loud, the gate stays open. */
    for (int i = 0; i < 100; ++i)
        if (render_block() == 0.0f) { printf("FAIL: closed while loud\n"); fail = 1; break; }

    /* 4. A half-time toggle wakes the engine even without a parameter write;
     *    the frozen residual is tiny but non-zero, then it sleeps again. */
    audrey_synth_set(AUDREY_FEEDBACK_GAIN, 0.0f);
    if (wait_closed(NULL, eight_s) < 0) {
        printf("FAIL: gate did not close before half-time test\n");
        fail = 1;
    } else {
        audrey_synth_set_half_time(1);
        if (render_block() == 0.0f) { printf("FAIL: no wake on half-time\n"); fail = 1; }
        for (unsigned b = 0; b < hold + 400u; ++b) render_block();
        if (!all_zero()) { printf("FAIL: gate did not re-close after silent wake\n"); fail = 1; }
    }

    if (!fail) printf("test_gate: PASS\n");
    return fail;
}