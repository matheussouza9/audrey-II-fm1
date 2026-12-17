/* Audrey II for M-VAVE FM-1: feedback synth engine (C port).
 * SPDX-License-Identifier: MIT
 *
 * Port of Source/FeedbackSynthEngine.{h,cpp} and the DaisySP pieces it uses
 * (KarplusString, Overdrive, Tone, DcBlock, WhiteNoise, ReverbSc, DelayLine)
 * plus Source/BiquadFilters and Source/EchoDelay. Signal flow is unchanged:
 *
 *   noise + body fb -> KS string -> overdrive -> LPF -> HPF -> reverb mix
 *        -> (body delay, fb gain) ... -> echo send/return -> output level
 *
 * Differences from the Daisy build, all forced by the FM-1's RAM:
 *   - 44.1 kHz instead of 48 kHz (sample counts are derived from AUDREY_SR)
 *   - echo is capped at AUDREY_ECHO_MAX_S, runs at half rate, int16 storage
 *   - reverb and body delay lines use packed 24-bit float storage
 */
#ifndef AUDREY_ENGINE_H
#define AUDREY_ENGINE_H

#include "audrey_config.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    float *line;
    uint32_t size;
    uint32_t write;
} audrey_fdelay;

typedef struct {
    float line[AUDREY_KS_LEN];
    audrey_fdelay dl;
    float delay;          /* period in samples */
    float tone_c1, tone_c2, tone_prev;
    float dc_in, dc_out;
} audrey_ks;

typedef struct {
    float b0, b1, b2, a1, a2;
    float s1[2], s2[2];
} audrey_biquad;

/* Reverb storage: packed 24-bit floats (3 bytes/sample) on the device,
 * full floats with AUDREY_REVERB_FLOAT (host experiments). */
#ifdef AUDREY_REVERB_FLOAT
typedef float audrey_rv_sample;
#define AUDREY_RV_BYTES_PER_SAMPLE 1
#else
typedef uint8_t audrey_rv_sample;
#define AUDREY_RV_BYTES_PER_SAMPLE 3
#endif

typedef struct {
    audrey_rv_sample *buf;
    int32_t buffer_size, write_pos, read_pos, read_pos_frac, read_pos_frac_inc;
    int32_t seed_val, rand_line_cnt;
    float filter_state;
} audrey_reverb_line;

typedef struct {
    audrey_rv_sample aux[AUDREY_REVERB_LEN * AUDREY_RV_BYTES_PER_SAMPLE];
    audrey_reverb_line lines[8];
    float sample_rate, feedback, lpfreq, prv_lpfreq, damp_fact;
} audrey_reverb;

typedef struct {
    int16_t line[AUDREY_ECHO_LEN];
    uint32_t write;
    float time_cur, time_target, time_coef;
    float feedback;
    audrey_biquad bpf;
    /* Half-rate decimation/interpolation state */
    float in_prev, y0, y1;
    uint32_t phase;
} audrey_echo;

/* Body delay: packed 24-bit floats, same format as the reverb. */
typedef struct {
    uint8_t line[AUDREY_BODY_LEN * 3];
    uint32_t write;
} audrey_body_delay;

typedef struct {
    audrey_body_delay body[2];
    audrey_ks strings[2];
    audrey_biquad lpf, hpf;
    audrey_reverb verb;
    audrey_echo echo[2];

    float sample_rate;
    float fb_gain, echo_send, verb_mix, output_level;
    float fb_delay_coef, fb_delay_samp, fb_delay_target;
    float od_pre, od_post;
    float lpf_q, hpf_q;
    uint32_t noise_seed;
    float noise_amp;
} audrey_engine;

void audrey_engine_init(audrey_engine *e, float sample_rate);

/* Load profiler: timer ticks spent in the reverb and the echo since the last
 * call (audio context). */
void audrey_engine_prof_take(uint32_t *reverb_ticks, uint32_t *echo_ticks);

/* Control-rate setters: same units as the Daisy Engine. */
void audrey_engine_set_string_pitch(audrey_engine *e, float note);
void audrey_engine_set_feedback_gain(audrey_engine *e, float gain_dbfs);
void audrey_engine_set_feedback_delay(audrey_engine *e, float delay_s);
void audrey_engine_set_lpf_cutoff(audrey_engine *e, float hz);
void audrey_engine_set_hpf_cutoff(audrey_engine *e, float hz);
void audrey_engine_set_echo_time(audrey_engine *e, float seconds);
void audrey_engine_set_echo_feedback(audrey_engine *e, float fb);
void audrey_engine_set_echo_send(audrey_engine *e, float send);
void audrey_engine_set_reverb_mix(audrey_engine *e, float mix);
void audrey_engine_set_reverb_feedback(audrey_engine *e, float fb);
void audrey_engine_set_output_level(audrey_engine *e, float level);

/* Render `frames` samples (audio context). `in` may be NULL (FM-1 has no input). */
void audrey_engine_process(audrey_engine *e, const float *in, float *out_l, float *out_r, unsigned frames);

#ifdef __cplusplus
}
#endif

#endif
