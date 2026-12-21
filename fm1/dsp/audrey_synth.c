/* Audrey II for M-VAVE FM-1: engine + parameter registry + output limiter.
 * SPDX-License-Identifier: MIT
 */
#include "audrey_synth.h"
#include "audrey_engine.h"
#include "audrey_math.h"

enum { MAP_LINEAR, MAP_EXP, MAP_LOG };

typedef void (*audrey_handler)(audrey_engine *, float);

typedef struct {
    float initial, min, max, smooth_time;
    uint8_t mapping;
    audrey_handler handler;
} param_spec;

typedef struct {
    float coef, target, value, applied, last_norm, log_ratio;
    uint8_t initialized;
} param_state;

/* Ranges, smoothing and curves copied from FeedbackSynthControls::registerParams.
 * Only the echo time maximum differs (5 s on Daisy). */
static const param_spec specs[AUDREY_PARAM_COUNT] = {
    [AUDREY_FREQUENCY]      = {40.0f, 16.0f, 72.0f, 0.2f, MAP_LINEAR, audrey_engine_set_string_pitch},
    [AUDREY_FEEDBACK_GAIN]  = {-60.0f, -60.0f, 12.0f, 0.05f, MAP_LINEAR, audrey_engine_set_feedback_gain},
    [AUDREY_FEEDBACK_BODY]  = {0.001f, 0.001f, AUDREY_BODY_MAX_S, 1.0f, MAP_EXP, audrey_engine_set_feedback_delay},
    [AUDREY_FEEDBACK_LPF]   = {18000.0f, 100.0f, 18000.0f, 0.05f, MAP_LOG, audrey_engine_set_lpf_cutoff},
    [AUDREY_FEEDBACK_HPF]   = {250.0f, 10.0f, 4000.0f, 0.05f, MAP_LOG, audrey_engine_set_hpf_cutoff},
    [AUDREY_REVERB_MIX]     = {0.0f, 0.0f, 1.0f, 0.05f, MAP_LINEAR, audrey_engine_set_reverb_mix},
    [AUDREY_REVERB_DECAY]   = {0.2f, 0.2f, 1.0f, 0.05f, MAP_LINEAR, audrey_engine_set_reverb_feedback},
    [AUDREY_ECHO_SEND]      = {0.0f, 0.0f, 1.0f, 0.05f, MAP_EXP, audrey_engine_set_echo_send},
    [AUDREY_ECHO_TIME]      = {0.1f, 0.05f, AUDREY_ECHO_MAX_S, 0.1f, MAP_EXP, audrey_engine_set_echo_time},
    [AUDREY_ECHO_FEEDBACK]  = {0.0f, 0.0f, 1.5f, 0.05f, MAP_LINEAR, audrey_engine_set_echo_feedback},
    [AUDREY_OUTPUT_VOLUME]  = {0.5f, 0.0f, 1.0f, 0.05f, MAP_EXP, audrey_engine_set_output_level},
};

const float audrey_default_norm[AUDREY_PARAM_COUNT] = {
    [AUDREY_FREQUENCY]     = 0.4286f, /* MIDI 40 */
    [AUDREY_FEEDBACK_GAIN] = 0.0f,    /* -60 dB: silent until turned up */
    [AUDREY_FEEDBACK_BODY] = 0.3f,
    [AUDREY_FEEDBACK_LPF]  = 0.8f,
    [AUDREY_FEEDBACK_HPF]  = 0.25f,
    [AUDREY_REVERB_MIX]    = 0.3f,
    [AUDREY_REVERB_DECAY]  = 0.6f,
    [AUDREY_ECHO_SEND]     = 0.0f,
    [AUDREY_ECHO_TIME]     = 0.3536f, /* 0.1 s: 0.05 + n*n*(max - 0.05) at max 0.45 s; redo if AUDREY_ECHO_MAX_MS changes */
    [AUDREY_ECHO_FEEDBACK] = 0.3f,
    [AUDREY_OUTPUT_VOLUME] = 0.7f,
};

/* ---- Load profiler (audio writes, control reads and requests a reset) ---- */
static struct {
    volatile uint32_t blocks, sum_total, sum_params, sum_engine, sum_limit, sum_reverb, sum_echo;
    volatile uint32_t pk_total, pk_params, pk_engine, pk_limit, handler_calls;
} prof;
static volatile int prof_reset;

static AUDREY_AUDIO_CODE uint32_t ticks_since(uint32_t start)
{
    const uint32_t now = AUDREY_TICKS();
    return now >= start ? now - start : now + AUDREY_TICKS_PERIOD() + 1u - start;
}

static audrey_engine engine;
static param_state state[AUDREY_PARAM_COUNT];
static float limiter_peak[2];

/* Written by the control task, read by audio. */
static volatile float shared_norm[AUDREY_PARAM_COUNT];
static volatile int32_t shared_half_time;

/* ---- Silence gate ----
 * The control task bumps gate_writes on every parameter change or half-time
 * change; the audio context compares it with the count it last saw once per
 * block and opens the engine when it differs (a counter, so a write racing
 * the audio read is never lost). gate_seen/gate_quiet/gate_closed are
 * audio-context only: the energy tracker closes
 * the gate after the output has stayed below AUDREY_GATE_THRESHOLD for the
 * hold window, so tails decay fully before the engine sleeps. */
static volatile uint32_t gate_writes;
static uint32_t gate_seen;
static uint32_t gate_quiet;
static int gate_closed;

static AUDREY_AUDIO_CODE float map_value(const param_spec *s, const param_state *st, float in)
{
    in = audrey_clampf(in, 0.0f, 1.0f);
    switch (s->mapping) {
    case MAP_EXP:
        return audrey_clampf(s->min + in * in * (s->max - s->min), s->min, s->max);
    case MAP_LOG:
        return audrey_clampf(s->min * audrey_pow10f(in * st->log_ratio), s->min, s->max);
    default:
        return audrey_clampf(s->min + in * (s->max - s->min), s->min, s->max);
    }
}

/* The two special input mappings from Controls::Update. */
static AUDREY_AUDIO_CODE float effective_norm(unsigned p, float norm, int half_time)
{
    if (p == AUDREY_REVERB_DECAY) return audrey_ftension(norm, -3.0f);
    if (p == AUDREY_ECHO_TIME) return norm * (half_time ? 0.5f : 1.0f);
    return norm;
}

void audrey_synth_init(void)
{
    const float control_rate = (float)AUDREY_SR / (float)AUDREY_SUBBLOCK;
    audrey_engine_init(&engine, (float)AUDREY_SR);
    for (unsigned p = 0; p < AUDREY_PARAM_COUNT; ++p) {
        const param_spec *s = &specs[p];
        param_state *st = &state[p];
        st->coef = audrey_clampf(audrey_onepole_coef_t60(s->smooth_time, control_rate), 0.0f, 1.0f);
        st->log_ratio = s->mapping == MAP_LOG ? audrey_log10f(s->max / s->min) : 0.0f;
        st->target = st->value = s->initial;
        st->applied = s->initial - 1.0f; /* force the first apply */
        st->last_norm = -1.0f;
        st->initialized = 0;
        shared_norm[p] = audrey_default_norm[p];
    }
    shared_half_time = 0;
    gate_writes = 0;
    gate_seen = 0;
    gate_quiet = 0;
    gate_closed = 0;
    limiter_peak[0] = limiter_peak[1] = 0.5f;
}

void audrey_synth_wake(void) { gate_writes = gate_writes + 1u; }

int audrey_synth_gate_closed(void) { return gate_closed; }

void audrey_synth_set(unsigned param, float norm)
{
    if (param >= AUDREY_PARAM_COUNT) return;
    const float v = audrey_clampf(norm, 0.0f, 1.0f);
    if (shared_norm[param] != v) {
        shared_norm[param] = v;
        audrey_synth_wake();
    }
}

float audrey_synth_get(unsigned param)
{
    return param < AUDREY_PARAM_COUNT ? shared_norm[param] : 0.0f;
}

void audrey_synth_set_half_time(int on)
{
    const int v = on ? 1 : 0;
    if (shared_half_time != v) {
        shared_half_time = v;
        audrey_synth_wake();
    }
}
int audrey_synth_half_time(void) { return shared_half_time; }

float audrey_synth_display_value(unsigned param)
{
    if (param >= AUDREY_PARAM_COUNT) return 0.0f;
    return map_value(&specs[param], &state[param], effective_norm(param, shared_norm[param], shared_half_time));
}

static AUDREY_AUDIO_CODE uint32_t update_params(void)
{
    uint32_t calls = 0;
    const int half_time = shared_half_time;
    for (unsigned p = 0; p < AUDREY_PARAM_COUNT; ++p) {
        const param_spec *s = &specs[p];
        param_state *st = &state[p];
        float norm = shared_norm[p];
        if (p == AUDREY_ECHO_TIME && half_time) norm += 2.0f; /* distinct cache key */
        if (norm != st->last_norm) {
            st->last_norm = norm;
            st->target = map_value(s, st, effective_norm(p, shared_norm[p], half_time));
        }
        /* SmoothedValue::get(): snap on first use, then one-pole. */
        if (!st->initialized) {
            st->initialized = 1;
            st->value = st->target;
        } else {
            audrey_onepole(&st->value, st->target, st->coef);
        }
        if (st->value != st->applied) {
            st->applied = st->value;
            s->handler(&engine, st->value);
            ++calls;
        }
    }
    return calls;
}

/* daisysp::Limiter::ProcessBlock(buf, n, 0.7f) */
AUDREY_INLINE void limit_block(float *buf, unsigned n, float *peak_state)
{
    float peak_ = *peak_state;
    for (unsigned i = 0; i < n; ++i) {
        const float pre = buf[i] * 0.7f;
        const float peak = audrey_absf(pre);
        const float err = peak - peak_;
        peak_ += (err > 0.0f ? 0.05f : 0.00002f) * err;
        const float gain = peak_ <= 1.0f ? 1.0f : 1.0f / peak_;
        buf[i] = audrey_softlimit(pre * gain * 0.7f);
    }
    *peak_state = peak_;
}

AUDREY_AUDIO_CODE void audrey_synth_render(float *out_l, float *out_r, unsigned frames)
{
    if (prof_reset) {
        prof.blocks = prof.sum_total = prof.sum_params = prof.sum_engine = prof.sum_limit = prof.sum_reverb = prof.sum_echo = 0;
        prof.pk_total = prof.pk_params = prof.pk_engine = prof.pk_limit = prof.handler_calls = 0;
        prof_reset = 0;
    }
    /* Silence gate: any control write since the last block wakes the engine;
     * while closed the ISR emits zeros and the engine state stays frozen. */
    const uint32_t writes = gate_writes;
    if (writes != gate_seen) {
        gate_seen = writes;
        gate_closed = 0;
        gate_quiet = 0;
    }
    if (gate_closed) {
        for (unsigned i = 0; i < frames; ++i) {
            out_l[i] = 0.0f;
            out_r[i] = 0.0f;
        }
        return;
    }

    const uint32_t t0 = AUDREY_TICKS();
    uint32_t t_params = 0, t_engine = 0, calls = 0;
    for (unsigned off = 0; off + AUDREY_SUBBLOCK <= frames; off += AUDREY_SUBBLOCK) {
        uint32_t a = AUDREY_TICKS();
        calls += update_params();
        t_params += ticks_since(a);
        a = AUDREY_TICKS();
        audrey_engine_process(&engine, 0, out_l + off, out_r + off, AUDREY_SUBBLOCK);
        t_engine += ticks_since(a);
    }
    const uint32_t l0 = AUDREY_TICKS();
    limit_block(out_l, frames, &limiter_peak[0]);
    limit_block(out_r, frames, &limiter_peak[1]);

    /* Energy tracker: the gate closes only after the output has stayed below
     * the threshold for the whole hold window, so reverb and echo tails decay
     * fully before the engine sleeps. */
    float peak = 0.0f;
    for (unsigned i = 0; i < frames; ++i) {
        const float a = audrey_absf(out_l[i]);
        const float b = audrey_absf(out_r[i]);
        if (a > peak) peak = a;
        if (b > peak) peak = b;
    }
    if (peak < AUDREY_GATE_THRESHOLD) {
        if (++gate_quiet >= AUDREY_GATE_HOLD_BLOCKS) gate_closed = 1;
    } else {
        gate_quiet = 0;
    }

    const uint32_t t_limit = ticks_since(l0), total = ticks_since(t0);
    uint32_t t_rv, t_ec;
    audrey_engine_prof_take(&t_rv, &t_ec);
    prof.sum_reverb += t_rv;
    prof.sum_echo += t_ec;
    prof.blocks++;
    prof.sum_total += total;
    prof.sum_params += t_params;
    prof.sum_engine += t_engine;
    prof.sum_limit += t_limit;
    prof.handler_calls += calls;
    if (total > prof.pk_total) {
        prof.pk_total = total;
        prof.pk_params = t_params;
        prof.pk_engine = t_engine;
        prof.pk_limit = t_limit;
    }
}

void audrey_synth_load_read(struct audrey_load *out)
{
    const uint32_t n = prof.blocks ? prof.blocks : 1u;
    out->blocks = prof.blocks;
    out->avg_total = prof.sum_total / n;
    out->avg_params = prof.sum_params / n;
    out->avg_engine = prof.sum_engine / n;
    out->avg_limit = prof.sum_limit / n;
    out->avg_reverb = prof.sum_reverb / n;
    out->avg_echo = prof.sum_echo / n;
    out->pk_total = prof.pk_total;
    out->pk_params = prof.pk_params;
    out->pk_engine = prof.pk_engine;
    out->pk_limit = prof.pk_limit;
    out->handler_calls = prof.handler_calls;
    prof_reset = 1;
}
