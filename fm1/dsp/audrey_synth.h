/* Audrey II for M-VAVE FM-1: engine + parameter registry + output limiter.
 * SPDX-License-Identifier: MIT
 *
 * Port of Source/FeedbackSynthControls.cpp (ranges/curves), ParameterRegistry
 * and SmoothedValue, plus the daisysp::Limiter stage from FeedbackSynth_main.
 *
 * Threading: the control task only writes normalized knob values with
 * audrey_synth_set(); the audio context picks them up once per sub-block.
 * Each value is a naturally aligned 32-bit store, so no lock is needed.
 */
#ifndef AUDREY_SYNTH_H
#define AUDREY_SYNTH_H

#include "audrey_config.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Same parameter set and order as FeedbackSynth::Controls::Parameter. */
enum audrey_param {
    AUDREY_FREQUENCY = 0,
    AUDREY_FEEDBACK_GAIN,
    AUDREY_FEEDBACK_BODY,
    AUDREY_FEEDBACK_LPF,
    AUDREY_FEEDBACK_HPF,
    AUDREY_REVERB_MIX,
    AUDREY_REVERB_DECAY,
    AUDREY_ECHO_SEND,
    AUDREY_ECHO_TIME,
    AUDREY_ECHO_FEEDBACK,
    AUDREY_OUTPUT_VOLUME,
    AUDREY_PARAM_COUNT
};

/* Default normalized positions at power-up (silent until gain is raised). */
extern const float audrey_default_norm[AUDREY_PARAM_COUNT];

/* Call once before audio starts. */
void audrey_synth_init(void);

/* Control task: set a knob position in [0, 1] (raw, as a pot would read). */
void audrey_synth_set(unsigned param, float norm);
float audrey_synth_get(unsigned param);
/* Control task: the Daisy "delay" toggle (halves echo time instantly). */
void audrey_synth_set_half_time(int on);
int audrey_synth_half_time(void);
/* Control task: force the silence gate open (done by every real change above). */
void audrey_synth_wake(void);
/* Audio context / tests: nonzero while the gate has the engine asleep. */
int audrey_synth_gate_closed(void);

/* Value in engine units for display (Hz, dB, s, ...). */
float audrey_synth_display_value(unsigned param);

/* Audio context: render `frames` (multiple of AUDREY_SUBBLOCK) to float L/R. */
void audrey_synth_render(float *out_l, float *out_r, unsigned frames);

/* Audio load since the last audrey_synth_load_read(), in timer ticks per block.
 * `avg_*` are means over all blocks in the window. `pk_*` is the slowest block
 * of the window (`pk_total`) with its own split, so a spike can be blamed on
 * parameter updates, the engine or the limiter. */
struct audrey_load {
    uint32_t blocks;
    uint32_t avg_total, avg_params, avg_engine, avg_limit;
    uint32_t avg_reverb, avg_echo; /* parts of avg_engine (includes the timer reads themselves) */
    uint32_t pk_total, pk_params, pk_engine, pk_limit;
    uint32_t handler_calls; /* parameter handlers run in the window (filter/echo/... recomputes) */
};

/* Control task: copy the window and start a new one. */
void audrey_synth_load_read(struct audrey_load *out);

#ifdef __cplusplus
}
#endif

#endif
