// Module-level comparison of the C port against the original classes on
// identical, deterministic input. Prints max/RMS error relative to signal RMS.
#include <cmath>
#include <cstdio>
#include <vector>
#include <daisysp.h>
#include "KarplusString.h"
#include "BiquadFilters.h"
#include "EchoDelay.h"
extern "C" {
void port_ks_init(float sr, float freq); float port_ks(float x);
void port_verb_init(float sr, float fb); void port_verb(float a, float b, float *l, float *r);
void port_echo_init(float t, float fb); float port_echo(float x);
void port_bq_init(int type, float sr, float hz, float q); float port_bq(float x);
}
static const float SR = 44100.f;
static const int N = 44100 * 4;
struct Err { double se = 0, ss = 0, mx = 0; void add(double a, double b) { double d = a - b; se += d*d; ss += b*b; mx = std::fmax(mx, std::fabs(d)); }
  void print(const char *n) { double rms = std::sqrt(ss / N); std::printf("%-22s ref rms %9.3g  err rms %9.3g (%6.1f dB rel)  max %9.3g\n", n, rms, std::sqrt(se/N), 10*std::log10(se/(ss+1e-30)), mx); } };
static float input(int i) { // decaying noise bursts + sine: exercises transients and steady state
  static uint32_t s = 12345; s = s * 1664525u + 1013904223u;
  float n = ((int32_t)s) * 4.6566129e-10f;
  float env = std::exp(-(float)(i % 22050) / 2000.f);
  return 0.5f * n * env + 0.2f * std::sin(2 * 3.14159265f * 220.f * i / SR);
}
int main() {
  { infrasonic::KarplusString ks; ks.Init(SR); ks.SetBrightness(0.98f); ks.SetDamping(0.4f); ks.SetFreq(daisysp::mtof(40));
    port_ks_init(SR, daisysp::mtof(40)); Err e; for (int i = 0; i < N; i++) { float x = input(i); e.add(port_ks(x), ks.Process(x)); } e.print("KarplusString"); }
  { infrasonic::LPF12 f; f.Init(SR); f.SetQ(0.9f); f.SetCutoff(1234.f); port_bq_init(0, SR, 1234.f, 0.9f);
    Err e; for (int i = 0; i < N; i++) { float x = input(i); e.add(port_bq(x), f.Process(x)); } e.print("LPF12 1234Hz"); }
  { infrasonic::HPF12 f; f.Init(SR); f.SetQ(0.9f); f.SetCutoff(250.f); port_bq_init(1, SR, 250.f, 0.9f);
    Err e; for (int i = 0; i < N; i++) { float x = input(i); e.add(port_bq(x), f.Process(x)); } e.print("HPF12 250Hz"); }
  for (float fb : {0.85f, 1.0f}) {
    static daisysp::ReverbSc v; v.Init(SR); v.SetFeedback(fb); v.SetLpFreq(12000.f); port_verb_init(SR, fb);
    Err el, er; for (int i = 0; i < N; i++) { float x = input(i), y = input(i + 7); float a, b, c, d; v.Process(x, y, &a, &b); port_verb(x, y, &c, &d); el.add(c, a); er.add(d, b); }
    char name[64]; std::snprintf(name, sizeof name, "ReverbSc fb %.2f L", fb); el.print(name);
    std::snprintf(name, sizeof name, "ReverbSc fb %.2f R", fb); er.print(name); }
  { static infrasonic::EchoDelay<48000 * 5> d; d.Init(SR); d.SetLagTime(0.5f); d.SetDelayTime(0.3f, true); d.SetFeedback(0.9f);
    port_echo_init(0.3f, 0.9f); Err e; for (int i = 0; i < N; i++) { float x = input(i); e.add(port_echo(x), d.Process(x)); } e.print("EchoDelay 0.3s fb .9"); }
  return 0;
}
