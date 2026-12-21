/* Audrey II for M-VAVE FM-1: feedback synth engine (C port).
 * SPDX-License-Identifier: MIT
 *
 * Ported from Source/FeedbackSynthEngine.cpp, Source/KarplusString.cpp,
 * Source/EchoDelay.h, Source/BiquadFilters.cpp and DaisySP (MIT,
 * Copyright (c) 2020 Electrosmith, Corp.). ReverbSc is DaisySP's port of the
 * Csound reverbsc opcode by Sean Costello.
 */
#include "audrey_engine.h"
#include "audrey_math.h"

/* ------------------------------------------------------------------ */
/* Delay lines                                                         */
/* ------------------------------------------------------------------ */

/* Same indexing as daisysp::DelayLine: the write pointer moves backwards and
 * Read(d) returns the sample written d writes ago (d = 1 is the newest). */
static void fdelay_init(audrey_fdelay *d, float *line, uint32_t size)
{
    d->line = line;
    d->size = size;
    d->write = 0;
    for (uint32_t i = 0; i < size; ++i) line[i] = 0.0f;
}

AUDREY_INLINE void fdelay_write(audrey_fdelay *d, float x)
{
    d->line[d->write] = x;
    d->write = d->write ? d->write - 1u : d->size - 1u;
}

/* 4-point Hermite read; delay must be in [4, size - 4]. */
AUDREY_INLINE float fdelay_read_hermite(const audrey_fdelay *d, float delay)
{
    uint32_t di = (uint32_t)delay;
    float f = delay - (float)di;
    uint32_t n = d->size;
    uint32_t t = d->write + di; /* <= 2n - 5 */
    uint32_t im1 = t - 1u, i0 = t, i1 = t + 1u, i2 = t + 2u;
    if (im1 >= n) im1 -= n;
    if (i0 >= n) i0 -= n;
    if (i1 >= n) i1 -= n;
    if (i2 >= n) i2 -= n;
    const float xm1 = d->line[im1], x0 = d->line[i0], x1 = d->line[i1], x2 = d->line[i2];
    const float c = (x1 - xm1) * 0.5f;
    const float v = x0 - x1;
    const float w = c + v;
    const float a = w + v + (x2 - x0) * 0.5f;
    const float b_neg = w + a;
    return (((a * f) - b_neg) * f + c) * f + x0;
}

AUDREY_INLINE int16_t to_q15(float x, float scale)
{
    float v = x * scale;
    if (v >= 32767.0f) return 32767;
    if (v <= -32768.0f) return -32768;
    return (int16_t)(int32_t)(v + (v >= 0.0f ? 0.5f : -0.5f));
}

/* Packed 24-bit float: top 24 bits of an IEEE single, rounded to nearest. */
AUDREY_INLINE void f24_store(uint8_t *p, float x)
{
    audrey_fbits b;
    b.f = x;
    const uint32_t u = (b.u + 0x80u) >> 8;
    p[0] = (uint8_t)u;
    p[1] = (uint8_t)(u >> 8);
    p[2] = (uint8_t)(u >> 16);
}

AUDREY_INLINE float f24_load(const uint8_t *p)
{
    audrey_fbits b;
    b.u = ((uint32_t)p[0] << 8) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 24);
    return b.f;
}

static void body_init(audrey_body_delay *d)
{
    for (uint32_t i = 0; i < AUDREY_BODY_LEN; ++i) f24_store(d->line + 3 * i, 0.0f);
    d->write = 0;
}

AUDREY_INLINE void body_write(audrey_body_delay *d, float x)
{
    f24_store(d->line + 3 * d->write, x);
    d->write = d->write ? d->write - 1u : AUDREY_BODY_LEN - 1u;
}

/* Linear read like daisysp::DelayLine::Read(float); delay in [0, LEN - 2]. */
AUDREY_INLINE float body_read(const audrey_body_delay *d, float delay)
{
    uint32_t di = (uint32_t)delay;
    float frac = delay - (float)di;
    uint32_t i0 = d->write + di;
    if (i0 >= AUDREY_BODY_LEN) i0 -= AUDREY_BODY_LEN;
    uint32_t i1 = i0 + 1u;
    if (i1 >= AUDREY_BODY_LEN) i1 -= AUDREY_BODY_LEN;
    float a = f24_load(d->line + 3 * i0), b = f24_load(d->line + 3 * i1);
    return a + (b - a) * frac;
}

/* ------------------------------------------------------------------ */
/* Biquad (Source/BiquadFilters.cpp, transposed direct form II)        */
/* ------------------------------------------------------------------ */

enum { BQ_LOWPASS, BQ_HIGHPASS, BQ_BANDPASS };

static AUDREY_AUDIO_CODE void biquad_set(audrey_biquad *f, int type, float sample_rate, float cutoff, float q)
{
    cutoff = audrey_clampf(cutoff, 1.0f, sample_rate * 0.499f);
    q = audrey_maxf(q, 0.1f);
    const float K = audrey_tanf(AUDREY_PI * cutoff / sample_rate);
    const float Ksq = K * K;
    const float norm = 1.0f / (1.0f + K / q + Ksq);
    switch (type) {
    case BQ_HIGHPASS:
        f->b0 = norm;
        f->b1 = -2.0f * norm;
        f->b2 = norm;
        break;
    case BQ_BANDPASS:
        f->b0 = (K / q) * norm;
        f->b1 = 0.0f;
        f->b2 = -f->b0;
        break;
    default:
        f->b0 = Ksq * norm;
        f->b1 = 2.0f * f->b0;
        f->b2 = f->b0;
        break;
    }
    f->a1 = 2.0f * (Ksq - 1.0f) * norm;
    f->a2 = (1.0f - K / q + Ksq) * norm;
}

static void biquad_reset(audrey_biquad *f)
{
    f->s1[0] = f->s1[1] = f->s2[0] = f->s2[1] = 0.0f;
}

AUDREY_INLINE float biquad_process(audrey_biquad *f, float in, int ch)
{
    float y = f->b0 * in + f->s1[ch];
    f->s1[ch] = f->s2[ch] + in * f->b1 - f->a1 * y;
    f->s2[ch] = f->b2 * in - f->a2 * y;
    return y;
}

/* ------------------------------------------------------------------ */
/* Karplus-Strong string (Source/KarplusString.cpp)                    */
/* ------------------------------------------------------------------ */

static void ks_init(audrey_ks *s, float sample_rate)
{
    fdelay_init(&s->dl, s->line, AUDREY_KS_LEN);
    /* daisysp::Tone at 8 kHz */
    float b = 2.0f - audrey_cosf(AUDREY_TWOPI * 8000.0f / sample_rate);
    s->tone_c2 = b - audrey_sqrtf(b * b - 1.0f);
    s->tone_c1 = 1.0f - s->tone_c2;
    s->tone_prev = 0.0f;
    s->dc_in = s->dc_out = 0.0f;
    s->delay = sample_rate / 440.0f;
}

static AUDREY_AUDIO_CODE void ks_set_freq(audrey_ks *s, float freq, float sample_rate)
{
    float f = audrey_clampf(freq / sample_rate, 0.0f, 0.25f);
    float delay = f > 0.0f ? 1.0f / f : (float)AUDREY_KS_LEN;
    s->delay = audrey_clampf(delay, 4.0f, (float)AUDREY_KS_LEN - 4.0f);
}

/* The Daisy version also has a sub-11.7 Hz upsampler; Audrey's lowest pitch
 * (20.6 Hz) never reaches it, so the string output is just `s`. */
AUDREY_INLINE float ks_process(audrey_ks *s, float in)
{
    float x = fdelay_read_hermite(&s->dl, s->delay) + in;
    x = audrey_clampf(x, -20.0f, 20.0f);
    /* daisysp::DcBlock, gain 0.99 */
    float dc = x - s->dc_in + 0.99f * s->dc_out;
    s->dc_in = x;
    s->dc_out = dc;
    x = dc * 0.8f;
    /* damping tone filter */
    x = s->tone_c1 * x + s->tone_c2 * s->tone_prev;
    s->tone_prev = x;
    fdelay_write(&s->dl, x);
    return x;
}

/* ------------------------------------------------------------------ */
/* ReverbSc (DaisySP Effects/reverbsc.cpp), int16 delay storage        */
/* ------------------------------------------------------------------ */

#define REVSC_DEFAULT_SRATE 48000.0f
#define DELAYPOS_SHIFT 28
#define DELAYPOS_SCALE 0x10000000
#define DELAYPOS_MASK 0x0FFFFFFF

static const float reverb_params[8][4] AUDREY_AUDIO_DATA = {
    {(2473.0f / REVSC_DEFAULT_SRATE), 0.0010f, 3.100f, 1966.0f},
    {(2767.0f / REVSC_DEFAULT_SRATE), 0.0011f, 3.500f, 29491.0f},
    {(3217.0f / REVSC_DEFAULT_SRATE), 0.0017f, 1.110f, 22937.0f},
    {(3557.0f / REVSC_DEFAULT_SRATE), 0.0006f, 3.973f, 9830.0f},
    {(3907.0f / REVSC_DEFAULT_SRATE), 0.0010f, 2.341f, 20643.0f},
    {(4127.0f / REVSC_DEFAULT_SRATE), 0.0011f, 1.897f, 22937.0f},
    {(2143.0f / REVSC_DEFAULT_SRATE), 0.0017f, 0.891f, 29491.0f},
    {(1933.0f / REVSC_DEFAULT_SRATE), 0.0006f, 3.221f, 14417.0f}};

static const float kReverbOutputGain = 0.35f;
static const float kReverbJpScale = 0.25f;
/* Reverb storage: packed 24-bit floats (the top 24 bits of an IEEE float,
 * rounded: 8-bit exponent, 15-bit mantissa). Host tests showed Audrey's
 * feedback loop needs >= 14 mantissa bits in the reverb and the full float
 * exponent range (with decay at max the lines reach ~260), so neither int16
 * nor any 16-bit float format reproduces the Daisy sound. */
#ifdef AUDREY_REVERB_FLOAT
#define RV_STORE(p, x) (*(p) = (x))
#define RV_LOAD(p) (*(p))
#define RV_AT(buf, i) (&(buf)[i])
#else
#define RV_STORE(p, x) f24_store((p), (x))
#define RV_LOAD(p) f24_load(p)
#define RV_AT(buf, i) ((buf) + 3 * (i))
#endif

static int32_t reverb_line_max_samples(float sr, int n)
{
    float max_del = reverb_params[n][0] + reverb_params[n][1] * 1.125f;
    return (int32_t)(max_del * sr + 16.5f);
}

static AUDREY_AUDIO_CODE void reverb_next_lineseg(audrey_reverb *r, audrey_reverb_line *lp, int n)
{
    if (lp->seed_val < 0) lp->seed_val += 0x10000;
    lp->seed_val = (lp->seed_val * 15625 + 1) & 0xFFFF;
    if (lp->seed_val >= 0x8000) lp->seed_val -= 0x10000;

    lp->rand_line_cnt = (int32_t)((r->sample_rate / reverb_params[n][2]) + 0.5f);
    float prv_del = (float)lp->write_pos;
    prv_del -= ((float)lp->read_pos + ((float)lp->read_pos_frac / (float)DELAYPOS_SCALE));
    while (prv_del < 0.0f) prv_del += (float)lp->buffer_size;
    prv_del = prv_del / r->sample_rate;
    float nxt_del = (float)lp->seed_val * reverb_params[n][1] / 32768.0f;
    nxt_del = reverb_params[n][0] + nxt_del;
    float phs_inc = (prv_del - nxt_del) / (float)lp->rand_line_cnt;
    phs_inc = phs_inc * r->sample_rate + 1.0f;
    lp->read_pos_frac_inc = (int32_t)(phs_inc * (float)DELAYPOS_SCALE + 0.5f);
}

static void reverb_init(audrey_reverb *r, float sr)
{
    r->sample_rate = sr;
    r->feedback = 0.97f;
    r->lpfreq = 10000.0f;
    r->damp_fact = 1.0f;
    r->prv_lpfreq = 0.0f;
    int32_t offset = 0;
    for (int n = 0; n < 8; ++n) {
        audrey_reverb_line *lp = &r->lines[n];
        int32_t size = reverb_line_max_samples(sr, n);
        if (offset + size > AUDREY_REVERB_LEN) size = AUDREY_REVERB_LEN - offset; /* never at 44.1k */
        lp->buf = RV_AT(r->aux, offset);
        lp->buffer_size = size;
        offset += size;
        lp->write_pos = 0;
        lp->seed_val = (int32_t)(reverb_params[n][3] + 0.5f);
        float read_pos = (float)lp->seed_val * reverb_params[n][1] / 32768.0f;
        read_pos = reverb_params[n][0] + read_pos;
        read_pos = (float)lp->buffer_size - (read_pos * sr);
        lp->read_pos = (int32_t)read_pos;
        read_pos = (read_pos - (float)lp->read_pos) * (float)DELAYPOS_SCALE;
        lp->read_pos_frac = (int32_t)(read_pos + 0.5f);
        reverb_next_lineseg(r, lp, n);
        lp->filter_state = 0.0f;
        for (int32_t i = 0; i < lp->buffer_size; ++i) RV_STORE(RV_AT(lp->buf, i), 0.0f);
    }
}

/* Control rate: recompute the damping coefficient when the cutoff changes. */
static void reverb_set_lpfreq(audrey_reverb *r, float hz)
{
    r->lpfreq = hz;
    if (r->lpfreq != r->prv_lpfreq) {
        r->prv_lpfreq = r->lpfreq;
        float d = 2.0f - audrey_cosf(r->prv_lpfreq * AUDREY_TWOPI / r->sample_rate);
        r->damp_fact = d - audrey_sqrtf(d * d - 1.0f);
    }
}

AUDREY_INLINE void reverb_process(audrey_reverb *r, float in1, float in2, float *out1, float *out2)
{
    float a_in_l = 0.0f, a_out_l = 0.0f, a_out_r = 0.0f;
    const float damp = r->damp_fact, fb = r->feedback;
    for (int n = 0; n < 8; ++n) a_in_l += r->lines[n].filter_state;
    a_in_l *= kReverbJpScale;
    const float a_in_r = a_in_l + in2;
    a_in_l = a_in_l + in1;

    for (int n = 0; n < 8; ++n) {
        audrey_reverb_line *lp = &r->lines[n];
        const int32_t size = lp->buffer_size;
        RV_STORE(RV_AT(lp->buf, lp->write_pos), (n & 1 ? a_in_r : a_in_l) - lp->filter_state);
        if (++lp->write_pos >= size) lp->write_pos -= size;

        if (lp->read_pos_frac >= DELAYPOS_SCALE) {
            lp->read_pos += (lp->read_pos_frac >> DELAYPOS_SHIFT);
            lp->read_pos_frac &= DELAYPOS_MASK;
        }
        if (lp->read_pos >= size) lp->read_pos -= size;
        int32_t rp = lp->read_pos;
        const float frac = (float)lp->read_pos_frac * (1.0f / (float)DELAYPOS_SCALE);

#ifdef AUDREY_RV_LINEAR2TAP
        /* Prototype variant: 2-tap linear comb read instead of the 4-tap
         * cubic one DaisySP uses. Cheaper per sample (~14% faster whole-render
         * on host). Measured 2026-12-21 (fm1/host, render_wav_rvlin):
         * 6/7 presets statistically equal to the Daisy reference, but hot_body
         * darkens consistently (centroid -54%, all 19 windows negative,
         * compare.py FAIL). Audible => NOT adopted; default stays cubic. */
        float v0i, v1;
        if (rp < size - 1) {
            v0i = RV_LOAD(RV_AT(lp->buf, rp));
            v1 = RV_LOAD(RV_AT(lp->buf, rp + 1));
        } else {
            v0i = RV_LOAD(RV_AT(lp->buf, rp));
            int32_t rp1 = rp + 1;
            if (rp1 >= size) rp1 -= size;
            v1 = RV_LOAD(RV_AT(lp->buf, rp1));
        }
        float v0 = v0i + (v1 - v0i) * frac;
#else
        float a2 = (frac * frac - 1.0f) * (1.0f / 6.0f);
        float a1 = (frac + 1.0f) * 0.5f;
        float am1 = a1 - 1.0f;
        float a0 = 3.0f * a2;
        a1 -= a0;
        am1 -= a2;
        a0 -= frac;

        float vm1, v0i, v1, v2;
        if (rp > 0 && rp < size - 2) {
            vm1 = RV_LOAD(RV_AT(lp->buf, rp - 1));
            v0i = RV_LOAD(RV_AT(lp->buf, rp));
            v1 = RV_LOAD(RV_AT(lp->buf, rp + 1));
            v2 = RV_LOAD(RV_AT(lp->buf, rp + 2));
        } else {
            if (--rp < 0) rp += size;
            vm1 = RV_LOAD(RV_AT(lp->buf, rp));
            if (++rp >= size) rp -= size;
            v0i = RV_LOAD(RV_AT(lp->buf, rp));
            if (++rp >= size) rp -= size;
            v1 = RV_LOAD(RV_AT(lp->buf, rp));
            if (++rp >= size) rp -= size;
            v2 = RV_LOAD(RV_AT(lp->buf, rp));
        }
        const float fv0 = (float)v0i;
        float v0 = ((am1 * (float)vm1 + a0 * fv0 + a1 * (float)v1 + a2 * (float)v2) * frac + fv0);
#endif

        lp->read_pos_frac += lp->read_pos_frac_inc;

        v0 *= fb;
        v0 = (lp->filter_state - v0) * damp + v0;
        lp->filter_state = v0;
        if (n & 1) a_out_r += v0;
        else a_out_l += v0;

        if (--(lp->rand_line_cnt) <= 0) reverb_next_lineseg(r, lp, n);
    }
    *out1 = a_out_l * kReverbOutputGain;
    *out2 = a_out_r * kReverbOutputGain;
}

/* ------------------------------------------------------------------ */
/* Tape echo (Source/EchoDelay.h), half rate, int16 storage            */
/* ------------------------------------------------------------------ */

static const float kEchoInvScale = 1.0f / AUDREY_ECHO_SCALE;

static void echo_init(audrey_echo *d)
{
    for (uint32_t i = 0; i < AUDREY_ECHO_LEN; ++i) d->line[i] = 0;
    d->write = 0;
    biquad_set(&d->bpf, BQ_BANDPASS, (float)AUDREY_ECHO_SR, 800.0f, 1.0f);
    biquad_reset(&d->bpf);
    d->time_coef = audrey_onepole_coef(0.5f, (float)AUDREY_ECHO_SR); /* SetLagTime(0.5) */
    d->time_cur = d->time_target = AUDREY_ECHO_MAX_S;                /* SetDelayTime(max, true) */
    d->feedback = 0.5f;
    d->in_prev = d->y0 = d->y1 = 0.0f;
    d->phase = 0;
}

/* One half-rate step of EchoDelay::Process. */
AUDREY_INLINE float echo_step(audrey_echo *d, float in)
{
    audrey_onepole(&d->time_cur, d->time_target, d->time_coef);
    float delay = audrey_clampf(d->time_cur * (float)AUDREY_ECHO_SR, 1.0f, (float)AUDREY_ECHO_LEN - 2.0f);
    uint32_t di = (uint32_t)delay;
    float frac = delay - (float)di;
    uint32_t i0 = d->write + di;
    if (i0 >= AUDREY_ECHO_LEN) i0 -= AUDREY_ECHO_LEN;
    uint32_t i1 = i0 + 1u;
    if (i1 >= AUDREY_ECHO_LEN) i1 -= AUDREY_ECHO_LEN;
    float a = (float)d->line[i0], b = (float)d->line[i1];
    float out = (a + (b - a) * frac) * kEchoInvScale;
    out = biquad_process(&d->bpf, out, 0);
    out = audrey_softclip(out);
    d->line[d->write] = to_q15(out * d->feedback + in, AUDREY_ECHO_SCALE);
    d->write = d->write ? d->write - 1u : AUDREY_ECHO_LEN - 1u;
    return out;
}

/* Full-rate wrapper: average pairs down, interpolate the result back up. */
AUDREY_INLINE float echo_process(audrey_echo *d, float in)
{
    if (!d->phase) {
        d->phase = 1;
        d->in_prev = in;
        return d->y1;
    }
    d->phase = 0;
    d->y0 = d->y1;
    d->y1 = echo_step(d, 0.5f * (d->in_prev + in));
    return 0.5f * (d->y0 + d->y1);
}

/* ------------------------------------------------------------------ */
/* Engine                                                              */
/* ------------------------------------------------------------------ */

void audrey_engine_init(audrey_engine *e, float sample_rate)
{
    e->sample_rate = sample_rate;
    e->fb_gain = 0.0f;
    e->echo_send = 0.0f;
    e->verb_mix = 0.0f;
    e->output_level = 0.5f;
    e->fb_delay_coef = audrey_onepole_coef(0.2f, sample_rate);
    e->fb_delay_samp = 1000.0f;
    e->fb_delay_target = 64.0f;

    /* daisysp::WhiteNoise at -90 dBFS */
    e->noise_seed = 1u;
    e->noise_amp = audrey_dbfs2lin(-90.0f);

    for (int i = 0; i < 2; ++i) {
        ks_init(&e->strings[i], sample_rate);
        ks_set_freq(&e->strings[i], audrey_mtof(40.0f), sample_rate);
        body_init(&e->body[i]);
        echo_init(&e->echo[i]);
    }

    /* daisysp::Overdrive::SetDrive(0.4) */
    {
        const float drive = 2.0f * 0.4f;
        const float drive_2 = drive * drive;
        const float pre_a = drive * 0.5f;
        const float pre_b = drive_2 * drive_2 * drive * 24.0f;
        e->od_pre = pre_a + (pre_b - pre_a) * drive_2;
        const float squashed = drive * (2.0f - drive);
        e->od_post = 1.0f / audrey_softclip(0.33f + squashed * (e->od_pre - 0.33f));
    }

    reverb_init(&e->verb, sample_rate);
    e->verb.feedback = 0.85f;
    reverb_set_lpfreq(&e->verb, 12000.0f);

    e->lpf_q = e->hpf_q = 0.9f;
    biquad_set(&e->lpf, BQ_LOWPASS, sample_rate, 18000.0f, e->lpf_q);
    biquad_reset(&e->lpf);
    biquad_set(&e->hpf, BQ_HIGHPASS, sample_rate, 60.0f, e->hpf_q);
    biquad_reset(&e->hpf);
}

AUDREY_AUDIO_CODE void audrey_engine_set_string_pitch(audrey_engine *e, float note)
{
    const float freq = audrey_mtof(note);
    ks_set_freq(&e->strings[0], freq, e->sample_rate);
    ks_set_freq(&e->strings[1], freq, e->sample_rate);
}

AUDREY_AUDIO_CODE void audrey_engine_set_feedback_gain(audrey_engine *e, float gain_dbfs)
{
    e->fb_gain = audrey_dbfs2lin(gain_dbfs);
}

AUDREY_AUDIO_CODE void audrey_engine_set_feedback_delay(audrey_engine *e, float delay_s)
{
    e->fb_delay_target = audrey_clampf(delay_s * e->sample_rate, 1.0f, (float)AUDREY_BODY_LEN - 2.0f);
}

AUDREY_AUDIO_CODE void audrey_engine_set_lpf_cutoff(audrey_engine *e, float hz)
{
    biquad_set(&e->lpf, BQ_LOWPASS, e->sample_rate, hz, e->lpf_q);
}

AUDREY_AUDIO_CODE void audrey_engine_set_hpf_cutoff(audrey_engine *e, float hz)
{
    biquad_set(&e->hpf, BQ_HIGHPASS, e->sample_rate, hz, e->hpf_q);
}

AUDREY_AUDIO_CODE void audrey_engine_set_echo_time(audrey_engine *e, float seconds)
{
    e->echo[0].time_target = e->echo[1].time_target = seconds;
}

AUDREY_AUDIO_CODE void audrey_engine_set_echo_feedback(audrey_engine *e, float fb)
{
    e->echo[0].feedback = e->echo[1].feedback = fb;
}

AUDREY_AUDIO_CODE void audrey_engine_set_echo_send(audrey_engine *e, float send) { e->echo_send = send; }

AUDREY_AUDIO_CODE void audrey_engine_set_reverb_mix(audrey_engine *e, float mix)
{
    e->verb_mix = audrey_clampf(mix, 0.0f, 1.0f);
}

AUDREY_AUDIO_CODE void audrey_engine_set_reverb_feedback(audrey_engine *e, float fb) { e->verb.feedback = fb; }

AUDREY_AUDIO_CODE void audrey_engine_set_output_level(audrey_engine *e, float level) { e->output_level = level; }

static uint32_t prof_reverb, prof_echo;

/* Elapsed ticks between two reads of the audio timer (wraps at the period). */
static AUDREY_AUDIO_CODE uint32_t prof_span(uint32_t start, uint32_t end)
{
    return end >= start ? end - start : end + AUDREY_TICKS_PERIOD() + 1u - start;
}

AUDREY_AUDIO_CODE void audrey_engine_prof_take(uint32_t *reverb_ticks, uint32_t *echo_ticks)
{
    *reverb_ticks = prof_reverb;
    *echo_ticks = prof_echo;
    prof_reverb = prof_echo = 0;
}

AUDREY_AUDIO_CODE void audrey_engine_process(audrey_engine *e, const float *in, float *out_l, float *out_r,
                                             unsigned frames)
{
    /* The reverb and echo run inside the per-sample loop, so their times can
     * only be bracketed per sample; splitting the loop into passes would move
     * the body delay's writes relative to its reads and change the sound (the
     * read pointer must advance with every sample). The cheapest sample-exact
     * attribution is three timer reads per sample: before the reverb, after
     * it, and after the echo. The old code read four (prof_since re-read the
     * clock), leaving the mix/body-write gap unattributed; it is now folded
     * into the echo span. */
    for (unsigned i = 0; i < frames; ++i) {
        audrey_onepole(&e->fb_delay_samp, e->fb_delay_target, e->fb_delay_coef);

        /* daisysp::WhiteNoise: int32 LCG, wraps by design */
        e->noise_seed *= 16807u;
        const float noise = (float)(int32_t)e->noise_seed * 4.6566129e-010f * e->noise_amp;
        const float x = noise + (in ? in[i] : 0.0f);

        float in_l = body_read(&e->body[0], e->fb_delay_samp) + x;
        float in_r = body_read(&e->body[1], audrey_maxf(1.0f, e->fb_delay_samp - 4.0f)) + x;

        float l = ks_process(&e->strings[0], in_l);
        float r = ks_process(&e->strings[1], in_r);

        l = audrey_softclip(e->od_pre * l) * e->od_post;
        r = audrey_softclip(e->od_pre * r) * e->od_post;

        l = biquad_process(&e->lpf, l, 0);
        r = biquad_process(&e->lpf, r, 1);
        l = biquad_process(&e->hpf, l, 0);
        r = biquad_process(&e->hpf, r, 1);

        float vl, vr;
        const uint32_t t_rv = AUDREY_TICKS();
        reverb_process(&e->verb, l, r, &vl, &vr);
        const uint32_t t_ec = AUDREY_TICKS();
        prof_reverb += prof_span(t_rv, t_ec);
        l -= (l - vl) * e->verb_mix;
        r -= (r - vr) * e->verb_mix;

        body_write(&e->body[0], l * e->fb_gain);
        body_write(&e->body[1], r * e->fb_gain);

        const float el = echo_process(&e->echo[0], l * e->echo_send);
        const float er = echo_process(&e->echo[1], r * e->echo_send);

        out_l[i] = 0.5f * (l + el) * e->output_level;
        out_r[i] = 0.5f * (r + er) * e->output_level;

        prof_echo += prof_span(t_ec, AUDREY_TICKS());
    }
}
