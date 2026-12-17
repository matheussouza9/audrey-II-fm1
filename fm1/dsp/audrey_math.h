/* Audrey II for M-VAVE FM-1: libm-free math.
 * SPDX-License-Identifier: MIT
 *
 * The FM1 SDK's libc has no libm (no sinf/powf/expf...). These replacements
 * are used at control rate only (coefficients, mappings), so they favour
 * accuracy (~1e-6 relative) over speed. Hot-path helpers are the small
 * rational/polynomial functions at the bottom.
 */
#ifndef AUDREY_MATH_H
#define AUDREY_MATH_H

#include "audrey_config.h"

#define AUDREY_PI      3.14159265358979323846f
#define AUDREY_TWOPI   6.28318530717958647692f
#define AUDREY_HALFPI  1.57079632679489661923f
#define AUDREY_LN2     0.69314718055994530942f
#define AUDREY_LOG2_10 3.32192809488736234787f

typedef union { float f; uint32_t u; int32_t i; } audrey_fbits;

AUDREY_INLINE float audrey_clampf(float x, float lo, float hi)
{
    return x < lo ? lo : (x > hi ? hi : x);
}
AUDREY_INLINE float audrey_maxf(float a, float b) { return a > b ? a : b; }
AUDREY_INLINE float audrey_minf(float a, float b) { return a < b ? a : b; }
AUDREY_INLINE float audrey_absf(float x) { return x < 0.0f ? -x : x; }

/* 2^x for x in roughly [-126, 127]. */
static inline float audrey_exp2f(float x)
{
    if (x < -126.0f) return 0.0f;
    if (x > 127.0f) x = 127.0f;
    int32_t i = (int32_t)x;
    if ((float)i > x) --i; /* floor */
    float f = x - (float)i; /* [0, 1) */
    /* Taylor of 2^f = e^(f ln2) to degree 8: relative error < 1e-7. */
    float t = f * AUDREY_LN2;
    float p = 1.0f + t * (1.0f + t * (0.5f + t * (1.0f / 6.0f + t * (1.0f / 24.0f +
              t * (1.0f / 120.0f + t * (1.0f / 720.0f + t * (1.0f / 5040.0f + t * (1.0f / 40320.0f))))))));
    audrey_fbits b;
    b.u = (uint32_t)(i + 127) << 23;
    return p * b.f;
}

/* log2(x) for x > 0. */
static inline float audrey_log2f(float x)
{
    if (x <= 0.0f) return -127.0f;
    audrey_fbits b;
    b.f = x;
    int32_t e = (int32_t)((b.u >> 23) & 0xff) - 127;
    b.u = (b.u & 0x007fffffu) | 0x3f800000u; /* mantissa in [1, 2) */
    float m = b.f;
    if (m > 1.41421356f) { m *= 0.5f; ++e; } /* m in [0.707, 1.414) */
    /* log(m) = 2 atanh(s), s = (m-1)/(m+1), |s| < 0.172 */
    float s = (m - 1.0f) / (m + 1.0f);
    float s2 = s * s;
    float ln = 2.0f * s * (1.0f + s2 * (1.0f / 3.0f + s2 * (1.0f / 5.0f + s2 * (1.0f / 7.0f + s2 * (1.0f / 9.0f)))));
    return (float)e + ln * (1.0f / AUDREY_LN2);
}

static inline float audrey_expf(float x) { return audrey_exp2f(x * (1.0f / AUDREY_LN2)); }
static inline float audrey_powf(float base, float x) { return audrey_exp2f(x * audrey_log2f(base)); }
static inline float audrey_pow10f(float x) { return audrey_exp2f(x * AUDREY_LOG2_10); }
static inline float audrey_log10f(float x) { return audrey_log2f(x) * (1.0f / AUDREY_LOG2_10); }

/* e^x - 1 with good accuracy near zero. */
static inline float audrey_expm1f(float x)
{
    if (audrey_absf(x) < 0.25f)
        return x * (1.0f + x * (0.5f + x * (1.0f / 6.0f + x * (1.0f / 24.0f + x * (1.0f / 120.0f +
               x * (1.0f / 720.0f + x * (1.0f / 5040.0f)))))));
    return audrey_expf(x) - 1.0f;
}

/* Sine and cosine on [-pi/4, pi/4]: Taylor to degree 11/10, error < 1e-9. */
AUDREY_INLINE float audrey_sin_kernel(float x)
{
    float x2 = x * x;
    return x * (1.0f - x2 * (1.0f / 6.0f - x2 * (1.0f / 120.0f - x2 * (1.0f / 5040.0f -
           x2 * (1.0f / 362880.0f - x2 * (1.0f / 39916800.0f))))));
}
AUDREY_INLINE float audrey_cos_kernel(float x)
{
    float x2 = x * x;
    return 1.0f - x2 * (0.5f - x2 * (1.0f / 24.0f - x2 * (1.0f / 720.0f -
           x2 * (1.0f / 40320.0f - x2 * (1.0f / 3628800.0f)))));
}

static inline void audrey_sincosf(float x, float *s, float *c)
{
    /* Reduce to quadrant q and remainder r in [-pi/4, pi/4]. */
    float qf = x * (2.0f / AUDREY_PI);
    int32_t q = (int32_t)(qf + (qf >= 0.0f ? 0.5f : -0.5f));
    /* Two-part pi/2 for a little extra precision in the reduction. */
    float r = (x - (float)q * 1.5703125f) - (float)q * 4.83826794897e-4f;
    float sr = audrey_sin_kernel(r), cr = audrey_cos_kernel(r);
    switch (q & 3) {
    case 0: *s = sr;  *c = cr;  break;
    case 1: *s = cr;  *c = -sr; break;
    case 2: *s = -sr; *c = -cr; break;
    default: *s = -cr; *c = sr; break;
    }
}
static inline float audrey_cosf(float x) { float s, c; audrey_sincosf(x, &s, &c); return c; }
static inline float audrey_sinf(float x) { float s, c; audrey_sincosf(x, &s, &c); return s; }
static inline float audrey_tanf(float x) { float s, c; audrey_sincosf(x, &s, &c); return s / c; }

static inline float audrey_sqrtf(float x)
{
    if (x <= 0.0f) return 0.0f;
    audrey_fbits b;
    b.f = x;
    b.u = (b.u >> 1) + 0x1fbd1df5u; /* initial guess */
    float y = b.f;
    y = 0.5f * (y + x / y);
    y = 0.5f * (y + x / y);
    y = 0.5f * (y + x / y);
    return y;
}

/* ---- Musical / level helpers (match infrasonic DSPUtils + daisysp) ---- */

static inline float audrey_mtof(float m) { return audrey_exp2f((m - 69.0f) * (1.0f / 12.0f)) * 440.0f; }
static inline float audrey_dbfs2lin(float db) { return audrey_pow10f(db * 0.05f); }

/* One-pole smoothing coefficient for time constant `time_s`. */
static inline float audrey_onepole_coef(float time_s, float rate)
{
    if (time_s <= 0.0f || rate <= 0.0f) return 1.0f;
    return audrey_minf(1.0f / (time_s * rate), 1.0f);
}
static inline float audrey_onepole_coef_t60(float time_s, float rate)
{
    return audrey_onepole_coef(time_s * 0.1447597f, rate);
}

/* Exponential "tension" curve over [0, 1]. */
static inline float audrey_ftension(float in, float factor)
{
    if (factor == 0.0f) return in;
    return audrey_expm1f(in * factor) / audrey_expm1f(factor);
}

/* ---- Audio-rate helpers ---- */

/* daisysp::SoftLimit / SoftClip (from pichenettes/stmlib) */
AUDREY_INLINE float audrey_softlimit(float x)
{
    return x * (27.0f + x * x) / (27.0f + 9.0f * x * x);
}
AUDREY_INLINE float audrey_softclip(float x)
{
    if (x < -3.0f) return -1.0f;
    if (x > 3.0f) return 1.0f;
    return audrey_softlimit(x);
}

AUDREY_INLINE void audrey_onepole(float *out, float in, float coef)
{
    *out += coef * (in - *out);
}

#endif
