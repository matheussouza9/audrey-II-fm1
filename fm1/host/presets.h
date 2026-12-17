/* Test presets shared by render_wav.c (C port) and reference/ref_render.cpp
 * (original Daisy engine). Values are normalized knob positions, in the
 * parameter order of enum audrey_param. A preset is a set of start values
 * plus linear ramps. */
#ifndef AUDREY_HOST_PRESETS_H
#define AUDREY_HOST_PRESETS_H

#define P_FREQ 0
#define P_GAIN 1
#define P_BODY 2
#define P_LPF 3
#define P_HPF 4
#define P_RMIX 5
#define P_RDECAY 6
#define P_ESEND 7
#define P_ETIME 8
#define P_EFB 9
#define P_OUT 10
#define P_COUNT 11

typedef struct { float t0, t1; int param; float v0, v1; } preset_ramp;
typedef struct {
    const char *name;
    float seconds;
    float start[P_COUNT];
    int half_time;
    preset_ramp ramps[4];
    int nramps;
} preset;

/*                       freq   gain   body   lpf    hpf    rmix   rdec   esend  etime  efb    out */
static const preset presets[] = {
    /* Feedback at minimum: Audrey must stay silent, as on Daisy. */
    {"silent", 8.0f, {0.43f, 0.0f, 0.3f, 0.8f, 0.25f, 0.3f, 0.6f, 0.4f, 0.5f, 0.3f, 0.7f}, 0, {{0, 0, 0, 0, 0}}, 0},
    {"swell", 20.0f, {0.43f, 0.0f, 0.3f, 0.8f, 0.25f, 0.3f, 0.6f, 0.0f, 0.5f, 0.3f, 0.7f}, 0,
     {{0.0f, 6.0f, P_GAIN, 0.0f, 0.85f}}, 1},
    {"hot_body", 20.0f, {0.3f, 1.0f, 0.55f, 0.6f, 0.3f, 0.2f, 0.5f, 0.0f, 0.5f, 0.0f, 0.7f}, 0, {{0, 0, 0, 0, 0}}, 0},
    {"echo_runaway", 20.0f, {0.5f, 0.8f, 0.2f, 0.85f, 0.2f, 0.3f, 0.6f, 0.8f, 0.6f, 0.9f, 0.7f}, 0, {{0, 0, 0, 0, 0}}, 0},
    {"lpf_sweep", 20.0f, {0.43f, 0.85f, 0.3f, 1.0f, 0.2f, 0.2f, 0.6f, 0.0f, 0.5f, 0.0f, 0.7f}, 0,
     {{2.0f, 10.0f, P_LPF, 1.0f, 0.2f}, {10.0f, 18.0f, P_LPF, 0.2f, 1.0f}}, 2},
    {"pitch_sweep", 20.0f, {0.0f, 0.85f, 0.25f, 0.8f, 0.25f, 0.2f, 0.5f, 0.3f, 0.4f, 0.4f, 0.7f}, 0,
     {{2.0f, 18.0f, P_FREQ, 0.0f, 1.0f}}, 1},
    {"cathedral", 20.0f, {0.35f, 0.9f, 0.4f, 0.7f, 0.3f, 1.0f, 1.0f, 0.4f, 0.7f, 0.6f, 0.7f}, 1, {{0, 0, 0, 0, 0}}, 0},
};
#define PRESET_COUNT ((int)(sizeof presets / sizeof presets[0]))

static inline float preset_value(const preset *p, int param, float t)
{
    float v = p->start[param];
    for (int i = 0; i < p->nramps; ++i) {
        const preset_ramp *r = &p->ramps[i];
        if (r->param != param || t < r->t0) continue;
        if (t >= r->t1) v = r->v1;
        else v = r->v0 + (r->v1 - r->v0) * (t - r->t0) / (r->t1 - r->t0);
    }
    return v;
}

#endif
