/* SPDX-License-Identifier: GPL-3.0-only WITH GPL-3.0-linking-exception
 * Audrey II for M-VAVE FM-1: replaces the stock instrument in the audio ISR.
 * fm1/build.ps1 patches app/board/audio.c to call these. */
#ifndef AUDREY_RENDER_H
#define AUDREY_RENDER_H
#include "fm1.h"

/* Control context, before fm1_audio_start() enables the I2S interrupt. */
void audrey_render_init(void);

/* Audio ISR: same contract as fm1_engine_render() (fm1_engine_control.h):
 * fill FM1_BLOCK_FRAMES interleaved stereo signed-Q23 frames. */
FM1_AUDIO_CODE int audrey_render(int32_t *output, unsigned frames);

#endif
