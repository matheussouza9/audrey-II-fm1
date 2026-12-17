/* Exposes the port's internal (static) DSP modules to test_modules.cpp. */
#include "../dsp/audrey_engine.c"

static audrey_ks t_ks;
static audrey_reverb t_verb;
static audrey_echo t_echo;
static audrey_biquad t_bq;

void port_ks_init(float sr, float freq) { ks_init(&t_ks, sr); ks_set_freq(&t_ks, freq, sr); }
float port_ks(float x) { return ks_process(&t_ks, x); }
void port_verb_init(float sr, float fb) { reverb_init(&t_verb, sr); t_verb.feedback = fb; reverb_set_lpfreq(&t_verb, 12000.0f); }
void port_verb(float a, float b, float *l, float *r) { reverb_process(&t_verb, a, b, l, r); }
void port_echo_init(float t, float fb) { echo_init(&t_echo); t_echo.time_cur = t_echo.time_target = t; t_echo.feedback = fb; }
float port_echo(float x) { return echo_process(&t_echo, x); }
void port_bq_init(int type, float sr, float hz, float q) { biquad_set(&t_bq, type, sr, hz, q); biquad_reset(&t_bq); }
float port_bq(float x) { return biquad_process(&t_bq, x, 0); }
