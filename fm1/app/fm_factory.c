/* Audrey II for M-VAVE FM-1: replaces FM1 Open's app/fm_factory.c.
 * SPDX-License-Identifier: GPL-3.0-only WITH GPL-3.0-linking-exception
 *
 * The stock file expands the whole 128-voice factory DX7 bank into a 16,384
 * byte RAM table at startup. Audrey II never plays an FM voice (audrey_render
 * replaces the engine's render), so that table is 16 KB of RAM0 that only
 * takes heap away from the vendor radio code (see CLAUDE.md, "RAM / heap").
 *
 * This version expands only program 0 into 128 bytes and returns it for every
 * program number. The functions keep their signatures because fm_library.c,
 * transfer.c and the SDK engine still call them; only the FM bank dump over
 * SysEx now returns 128 copies of one voice.
 */
#include "fm_patch.h"
#include "fm_factory.inc"

static uint8_t factory_raw[128];
static unsigned factory_ready;
static FM1_DSP_CODE void factory_init(void)
{
    if (factory_ready) return;
    uint8_t *out = factory_raw, *const end = factory_raw + sizeof factory_raw;
    for (unsigned at = 0; at < sizeof factory_packed && out < end;) {
        unsigned token = factory_packed[at++];
        if (token < 128) *out++ = (uint8_t)token;
        else {
            unsigned low = factory_packed[at++], distance = low & 127U;
            if (low & 128U) distance |= (unsigned)factory_packed[at++] << 7;
            for (unsigned n = token - 128 + 3; n && out < end; --n) { *out = out[-(int)distance]; ++out; }
        }
    }
    factory_ready = 1;
}
FM1_DSP_CODE const uint8_t *groove_fm_factory_raw(unsigned program)
{
    (void)program;
    factory_init();
    return factory_raw;
}
FM1_DSP_CODE void groove_fm_factory(uint8_t p[156], unsigned program)
{
    groove_fm_unpack(p, groove_fm_factory_raw(program));
}
