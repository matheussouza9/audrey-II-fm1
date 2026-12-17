/* Checks audrey_math.h against libm over the ranges the engine uses. */
#include <math.h>
#include <stdio.h>
#include "audrey_math.h"

static int failures;

static void check(const char *name, double got, double want, double rel_tol, double abs_tol)
{
    double err = fabs(got - want);
    if (err > abs_tol && err > rel_tol * fabs(want)) {
        printf("FAIL %-8s got %.9g want %.9g\n", name, got, want);
        ++failures;
    }
}

int main(void)
{
    double worst_rel[6] = {0};
    for (int i = 0; i <= 20000; ++i) {
        float t = (float)i / 20000.0f;

        float x = -40.0f + 80.0f * t; /* exp2 */
        check("exp2", audrey_exp2f(x), exp2(x), 1e-6, 0);
        float m = 16.0f + 56.0f * t; /* mtof over the Frequency range */
        double mt = 440.0 * pow(2.0, ((double)m - 69.0) / 12.0);
        check("mtof", audrey_mtof(m), mt, 1e-6, 0);
        double r = fabs((double)audrey_mtof(m) - mt) / mt;
        if (r > worst_rel[0]) worst_rel[0] = r;

        float l = 1e-4f + 1e4f * t; /* log2 */
        check("log2", audrey_log2f(l), log2(l), 1e-6, 1e-6);

        float a = AUDREY_PI * 0.4995f * t; /* biquad tan argument */
        check("tan", audrey_tanf(a), tan(a), 2e-6, 1e-7);
        float c = AUDREY_TWOPI * t; /* cos over a full turn */
        check("cos", audrey_cosf(c), cos(c), 0, 2e-7);

        float db = -90.0f + 102.0f * t; /* dB range of FeedbackGain */
        check("db2lin", audrey_dbfs2lin(db), pow(10.0, (double)db / 20.0), 2e-6, 0);

        check("tension", audrey_ftension(t, -3.0f), expm1((double)t * -3.0) / expm1(-3.0), 2e-6, 1e-7);
        check("sqrt", audrey_sqrtf(l), sqrt(l), 1e-6, 0);
        float lr = 100.0f * audrey_pow10f(t * audrey_log10f(180.0f)); /* LPF LOG map */
        check("logmap", lr, 100.0 * pow(10.0, (double)t * log10(180.0)), 2e-6, 0);
    }
    printf("mtof worst relative error: %.3g (%.4f cents)\n", worst_rel[0], 1200.0 * log2(1.0 + worst_rel[0]));
    if (failures) {
        printf("%d math checks failed\n", failures);
        return 1;
    }
    printf("math OK\n");
    return 0;
}
