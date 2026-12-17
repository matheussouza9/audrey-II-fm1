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
/* BLE API: only referenced by screen.c to keep it linked. */
int fm1_ble_scan(void) { return 0; }
int fm1_ble_connect(unsigned index) { (void)index; return 0; }
int fm1_ble_disconnect(void) { return 0; }
void fm1_ble_get_status(struct fm1_ble_status *status) { memset(status, 0, sizeof *status); }
int fm1_ble_get_device(unsigned index, struct fm1_ble_device *device) { (void)index; (void)device; return -1; }
void fm1_bluetooth_get_status(struct fm1_bluetooth_status *status) { memset(status, 0, sizeof *status); }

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

    /* STRING page. MAIN encoder (index 6) drives feedback gain. */
    for (int i = 0; i < 20; ++i) { next.encoders[6] = 3; poll(1); }
    expect("feedback after 20x3 fast detents", audrey_synth_get(AUDREY_FEEDBACK_GAIN), 1.0f); /* clamps */
    next.buttons = 1U << 7; /* GLO held: fine */
    next.encoders[6] = -50; poll(1);
    next.buttons = 0; poll(1);
    expect("feedback after fine -50", audrey_synth_get(AUDREY_FEEDBACK_GAIN), 0.9f);
    next.encoders[2] = -10; poll(1); /* K1 on STRING is feedback too */
    expect("feedback from K1 (fast)", audrey_synth_get(AUDREY_FEEDBACK_GAIN), 0.6f);
    float vol = audrey_synth_get(AUDREY_OUTPUT_VOLUME);
    next.encoders[5] = -2; poll(1); /* K4 = vol */
    expect("vol from K4", audrey_synth_get(AUDREY_OUTPUT_VOLUME), vol - 0.02f);

    /* Key 11 (E4 on the panel) at octave -2 -> MIDI 64-24 = 40 */
    next.keys = 1U << 11; poll(1); next.keys = 0; poll(1);
    expect("pitch from key", audrey_synth_get(AUDREY_FREQUENCY), (40.0f - 16.0f) / 56.0f);
    if (!led[14 + 11]) { printf("FAIL key LED not lit\n"); ++failures; }
    next.knob = 1023; poll(1); /* master notice */
    dump(dir, "ui_string");

    /* FX -> TONE: K3 (index 4) = reverb mix */
    press(2);
    if (!led[2]) { printf("FAIL FX LED off on TONE page\n"); ++failures; }
    float mix = audrey_synth_get(AUDREY_REVERB_MIX);
    next.encoders[4] = 10; poll(1);
    expect("reverb mix from K3 on TONE (fast)", audrey_synth_get(AUDREY_REVERB_MIX), mix + 0.3f);
    float lpf = audrey_synth_get(AUDREY_FEEDBACK_LPF);
    next.encoders[3] = -3; poll(1); /* K2 = lowpass, fast detents */
    expect("lowpass from K2 on TONE", audrey_synth_get(AUDREY_FEEDBACK_LPF), lpf - 0.09f);
    clock_ms += 2000; poll(1);
    dump(dir, "ui_tone");

    /* FX -> DELAY: K3 (index 4) = echo time, K4 (index 5) = !! */
    press(2);
    float before = audrey_synth_get(AUDREY_ECHO_TIME);
    next.encoders[4] = 5; poll(1);
    expect("echo time +5 fast detents", audrey_synth_get(AUDREY_ECHO_TIME), before + 0.15f);
    next.encoders[6] = 4; poll(1); /* MAIN stays feedback on every page */
    expect("feedback from MAIN on DELAY", audrey_synth_get(AUDREY_FEEDBACK_GAIN), 0.72f);
    next.encoders[2] = 20; poll(1); /* K1 = delay mix (echo send) */
    expect("delay mix from K1", audrey_synth_get(AUDREY_ECHO_SEND), 0.6f);
    next.encoders[3] = 3; poll(1); /* K2 = repeats */
    expect("repeats from K2", audrey_synth_get(AUDREY_ECHO_FEEDBACK), audrey_default_norm[AUDREY_ECHO_FEEDBACK] + 0.09f);
    next.encoders[5] = 1; poll(1);
    if (!audrey_synth_half_time() || !led[12]) { printf("FAIL !! on from K4\n"); ++failures; }
    dump(dir, "ui_delay");
    next.encoders[5] = -1; poll(1);
    if (audrey_synth_half_time()) { printf("FAIL !! off from K4\n"); ++failures; }
    press(12); /* PLAY toggles !! too */
    if (!audrey_synth_half_time() || !led[12]) { printf("FAIL !! from PLAY\n"); ++failures; }
    next.buttons = 1U << 8; next.encoders[4] = 1; poll(1); next.buttons = 0; poll(1); /* HOME+turn: reset */
    expect("echo time reset", audrey_synth_get(AUDREY_ECHO_TIME), audrey_default_norm[AUDREY_ECHO_TIME]);

    /* FX wraps to STRING; E1 steps pages both ways. */
    press(2);
    if (led[2]) { printf("FAIL FX LED on STRING page\n"); ++failures; }
    next.encoders[0] = -1; poll(1); /* STRING -> DELAY */
    before = audrey_synth_get(AUDREY_ECHO_TIME);
    next.encoders[4] = 1; poll(1);
    expect("E1 back to DELAY", audrey_synth_get(AUDREY_ECHO_TIME), before + 0.01f);
    next.encoders[0] = 1; poll(1); /* DELAY -> STRING */
    float body = audrey_synth_get(AUDREY_FEEDBACK_BODY);
    next.encoders[4] = 1; poll(1); /* K3 on STRING = body */
    expect("E1 forward to STRING", audrey_synth_get(AUDREY_FEEDBACK_BODY), body + 0.01f);

    /* GLO: hold + turn = fine adjust (no page change); a bare tap = debug page. */
    float fb = audrey_synth_get(AUDREY_FEEDBACK_GAIN);
    next.buttons = 1U << 7; next.encoders[6] = 1; poll(1); next.encoders[6] = 0; poll(1);
    next.buttons = 0; poll(1);
    expect("GLO fine adjust", audrey_synth_get(AUDREY_FEEDBACK_GAIN), fb + 0.002f);
    dump(dir, "ui_before_debug");
    if (!led[8] || led[7]) { printf("FAIL panel: HOME LED on, GLO LED off\n"); ++failures; }
    press(7); /* GLO opens the global menu on DEBUG */
    if (!led[7] || led[8]) { printf("FAIL menu: GLO LED on, HOME LED off\n"); ++failures; }
    dump(dir, "ui_debug");
    body = audrey_synth_get(AUDREY_FEEDBACK_BODY);
    next.encoders[4] = 1; poll(1); /* K3 does nothing in the global menu */
    expect("K3 ignored in debug", audrey_synth_get(AUDREY_FEEDBACK_BODY), body);
    next.encoders[0] = 1; poll(1); /* E1 selects the next page: ABOUT */
    dump(dir, "ui_about");
    press(7); /* GLO again stays in the menu */
    if (!led[7]) { printf("FAIL GLO LED dropped in menu\n"); ++failures; }
    press(8); /* HOME returns to the panel */
    if (led[7] || !led[8]) { printf("FAIL panel LEDs after HOME\n"); ++failures; }
    next.encoders[4] = 1; poll(1);
    expect("K3 back after the global menu", audrey_synth_get(AUDREY_FEEDBACK_BODY), body + 0.01f);
    press(7); /* reopening shows the page left last: ABOUT */
    press(2); /* FX steps back to DEBUG */
    dump(dir, "ui_debug_again");
    press(8);

    printf(failures ? "UI simulation: %d failures\n" : "UI simulation OK\n", failures);
    return failures ? 1 : 0;
}
