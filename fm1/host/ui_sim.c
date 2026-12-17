/* Host simulation of the FM-1 panel for fm1/app/screen.c.
 * Mocks the FM1 SDK panel/LCD API, scripts some knob and button moves,
 * checks the engine received them, and dumps LCD frames as PPM images.
 * Usage: ui_sim <out_dir> */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "instrument.h"
#include "fm1_device.h"
#include "fm1_engine_control.h"
#include "audrey_synth.h"

static uint16_t lcd[FM1_SCREEN_WIDTH * FM1_SCREEN_HEIGHT];
static struct fm1_controls next;
static uint32_t clock_ms;
static int led[41];
static int failures;

/* ---- SDK mocks ---- */
void fm1_controls_init(void) {}
void fm1_controls_read(struct fm1_controls *s)
{
    *s = next;
    memset(next.encoders, 0, sizeof next.encoders); /* detents are consumed */
}
void fm1_led_set(unsigned key, int on) { if (key < 41) led[key] = on; }
uint32_t fm1_millis(void) { return clock_ms; }
void fm1_screen_init(void) {}
void fm1_screen_fill(unsigned x, unsigned y, unsigned w, unsigned h, uint16_t c)
{
    for (unsigned r = y; r < y + h; ++r) for (unsigned q = x; q < x + w; ++q) lcd[r * FM1_SCREEN_WIDTH + q] = c;
}
int fm1_screen_pending(void) { return 0; }
int fm1_screen_submit(unsigned x, unsigned y, unsigned w, unsigned h, uint16_t *px, size_t count)
{
    if (x + w > FM1_SCREEN_WIDTH || y + h > FM1_SCREEN_HEIGHT || count < w * h || w * h > FM1_SCREEN_DMA_PIXELS) {
        printf("FAIL invalid screen submit %u,%u %ux%u\n", x, y, w, h);
        ++failures;
        return -1;
    }
    for (unsigned r = 0; r < h; ++r) memcpy(&lcd[(y + r) * FM1_SCREEN_WIDTH + x], &px[r * w], w * 2);
    return 0;
}
static unsigned master_level = 100;
int groove_master_update(unsigned adc)
{
    unsigned level = adc * 127U / 1023U;
    if (level == master_level) return 0;
    master_level = level;
    return 1;
}
unsigned fm1_engine_output_level(void) { return master_level; }
void fm1_audio_stats_read(struct fm1_audio_stats *s) { memset(s, 0, sizeof *s); s->peak_ticks = 9000; }
uint32_t fm1_device_clock(void) { return 24000000U; }

/* ---- helpers ---- */
static void poll(unsigned times)
{
    for (unsigned i = 0; i < times; ++i) { clock_ms += 1; groove_screen_control(); }
}
static void dump(const char *dir, const char *name)
{
    poll(40); /* let every dirty band flush */
    char path[512];
    snprintf(path, sizeof path, "%s/%s.ppm", dir, name);
    FILE *f = fopen(path, "wb");
    if (!f) { perror(path); exit(1); }
    fprintf(f, "P6\n%u %u\n255\n", FM1_SCREEN_WIDTH, FM1_SCREEN_HEIGHT);
    for (unsigned i = 0; i < FM1_SCREEN_WIDTH * FM1_SCREEN_HEIGHT; ++i) {
        uint16_t c = lcd[i];
        unsigned char rgb[3] = {(unsigned char)((c >> 11) * 255 / 31), (unsigned char)(((c >> 5) & 63) * 255 / 63),
                                (unsigned char)((c & 31) * 255 / 31)};
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}
static void expect(const char *what, float got, float want)
{
    float d = got - want;
    if (d < -1e-4f || d > 1e-4f) { printf("FAIL %s: got %.4f want %.4f\n", what, got, want); ++failures; }
}
static void press(unsigned button) { next.buttons |= 1U << button; poll(1); next.buttons &= ~(1U << button); poll(1); }

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : ".";
    audrey_synth_init();
    next.knob = 800;
    groove_screen_init();
    dump(dir, "ui_boot");

    /* MAIN encoder (index 6) drives feedback gain: +60 detents at 1% */
    for (int i = 0; i < 20; ++i) { next.encoders[6] = 3; poll(1); }
    expect("feedback after 20x3 fast detents", audrey_synth_get(AUDREY_FEEDBACK_GAIN), 1.0f); /* clamps */
    next.buttons = 1U << 7; /* GLO held: fine */
    next.encoders[6] = -50; poll(1);
    next.buttons = 0; poll(1);
    expect("feedback after fine -50", audrey_synth_get(AUDREY_FEEDBACK_GAIN), 0.9f);

    /* Key 11 (E4 on the panel) at octave -2 -> MIDI 64-24 = 40 */
    next.keys = 1U << 11; poll(1); next.keys = 0; poll(1);
    expect("pitch from key", audrey_synth_get(AUDREY_FREQUENCY), (40.0f - 16.0f) / 56.0f);
    if (!led[14 + 11]) { printf("FAIL key LED not lit\n"); ++failures; }
    next.knob = 1023; poll(1); /* master notice */
    dump(dir, "ui_loop");

    /* FX -> echo page; K2 (index 3) = echo time */
    press(2);
    float before = audrey_synth_get(AUDREY_ECHO_TIME);
    next.encoders[3] = 5; poll(1);
    expect("echo time +5 detents", audrey_synth_get(AUDREY_ECHO_TIME), before + 0.15f);
    next.encoders[6] = 4; poll(1); /* MAIN is unused on the echo page */
    expect("feedback unchanged on echo page", audrey_synth_get(AUDREY_FEEDBACK_GAIN), 0.9f);
    press(12); /* PLAY: half time */
    if (!audrey_synth_half_time() || !led[12]) { printf("FAIL half time toggle\n"); ++failures; }
    next.buttons = 1U << 8; next.encoders[3] = 1; poll(1); next.buttons = 0; poll(1); /* HOME+turn: reset */
    expect("echo time reset", audrey_synth_get(AUDREY_ECHO_TIME), audrey_default_norm[AUDREY_ECHO_TIME]);
    clock_ms += 2000; poll(1);
    dump(dir, "ui_echo");

    printf(failures ? "UI simulation: %d failures\n" : "UI simulation OK\n", failures);
    return failures ? 1 : 0;
}
