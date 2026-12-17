/* Minimal 16-bit stereo WAV writer for the host test renderers. */
#ifndef AUDREY_HOST_WAV_H
#define AUDREY_HOST_WAV_H

#include <stdint.h>
#include <stdio.h>

static inline void wav_u32(FILE *f, uint32_t v) { for (int i = 0; i < 4; ++i) fputc((int)((v >> (8 * i)) & 0xff), f); }
static inline void wav_u16(FILE *f, uint16_t v) { fputc(v & 0xff, f); fputc(v >> 8, f); }

/* Interleaved float stereo in [-1, 1]. Returns 0 on success. */
static inline int wav_write(const char *path, const float *lr, uint32_t frames, uint32_t rate)
{
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    uint32_t data = frames * 4u;
    fwrite("RIFF", 1, 4, f); wav_u32(f, 36u + data); fwrite("WAVEfmt ", 1, 8, f);
    wav_u32(f, 16); wav_u16(f, 1); wav_u16(f, 2); wav_u32(f, rate); wav_u32(f, rate * 4u);
    wav_u16(f, 4); wav_u16(f, 16); fwrite("data", 1, 4, f); wav_u32(f, data);
    for (uint32_t i = 0; i < frames * 2u; ++i) {
        float v = lr[i] * 32767.0f;
        v = v > 32767.0f ? 32767.0f : (v < -32768.0f ? -32768.0f : v);
        wav_u16(f, (uint16_t)(int16_t)v);
    }
    return fclose(f);
}

#endif
