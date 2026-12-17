/* Renders the test presets through the FM-1 C port.
 * Usage: render_wav <out_dir> [preset_name]
 * Writes <out_dir>/<preset>.port.wav (44.1 kHz) and prints per-preset stats. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "audrey_synth.h"
#include "presets.h"
#include "wav.h"

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : ".";
    const char *only = argc > 2 ? argv[2] : NULL;
    int status = 0;
    for (int pi = 0; pi < PRESET_COUNT; ++pi) {
        const preset *p = &presets[pi];
        if (only && strcmp(only, p->name)) continue;
        const uint32_t frames = (uint32_t)(p->seconds * AUDREY_SR) / AUDREY_SUBBLOCK * AUDREY_SUBBLOCK;
        float *lr = malloc(sizeof(float) * frames * 2u);
        if (!lr) return 2;

        audrey_synth_init();
        audrey_synth_set_half_time(p->half_time);
        float l[AUDREY_SUBBLOCK], r[AUDREY_SUBBLOCK];
        int bad = 0;
        for (uint32_t off = 0; off < frames; off += AUDREY_SUBBLOCK) {
            const float t = (float)off / (float)AUDREY_SR;
            for (int k = 0; k < P_COUNT; ++k) audrey_synth_set((unsigned)k, preset_value(p, k, t));
            audrey_synth_render(l, r, AUDREY_SUBBLOCK);
            for (int i = 0; i < AUDREY_SUBBLOCK; ++i) {
                if (!isfinite(l[i]) || !isfinite(r[i])) bad = 1;
                lr[2 * (off + (uint32_t)i)] = l[i];
                lr[2 * (off + (uint32_t)i) + 1] = r[i];
            }
        }
        char path[512];
        snprintf(path, sizeof path, "%s/%s.port.wav", dir, p->name);
        if (wav_write(path, lr, frames, AUDREY_SR)) { perror(path); status = 1; }
        if (bad) { printf("%s: NON-FINITE OUTPUT\n", p->name); status = 1; }
        free(lr);
    }
    return status;
}
