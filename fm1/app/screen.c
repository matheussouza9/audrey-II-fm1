/* SPDX-License-Identifier: GPL-3.0-only WITH GPL-3.0-linking-exception
 * Audrey II for M-VAVE FM-1: panel UI. Replaces FM1 Open's app/screen.c.
 *
 * The FM1 SDK calls groove_screen_init() once and groove_screen_control()
 * repeatedly from its control task. This file reads the panel, writes knob
 * positions to the Audrey engine (audrey_synth_set) and draws the LCD.
 *
 * Panel map (see fm1/README.md):
 *   Page LOOP  : 7 encoders -> feedback, pitch, body, LPF, HPF, reverb mix/decay
 *   Page ECHO  : K1-K4      -> echo send, time, feedback, output level
 *   FX         : switch page           PLAY : half-time echo (Daisy toggle)
 *   OCT- / OCT+: keyboard octave       GLO (hold): fine adjust
 *   HOME (hold) + encoder: reset that parameter to its power-up value
 *   Keys       : set string pitch chromatically
 *   MASTER pot : FM-1 master volume (unchanged SDK behaviour)
 *
 * The 5x7 font is FM1 Open's (app/screen.c, GPL-3.0 with linking exception).
 */
#include "instrument.h"
#include "fm1_device.h"
#include "fm1_engine_control.h"
#include "audrey_synth.h"
#include "audrey_math.h"
#include "audrey_render.h"
#include <string.h>

enum {
    BACK = 0x0000,
    PANEL = 0x18e3,
    TEXT = 0xef5d,
    ACCENT = 0x07ff,
    DIM = 0x738e,
    GREEN = 0x07e0,
    AMBER = 0xfd20,
    RED = 0xf800
};

/* Physical buttons (bit numbers of fm1_controls.buttons), as in FM1 Open. */
enum { OCT_DOWN, OCT_UP, FX, SCL, ENV, LFO, EDIT, GLO, HOME, SAVE, ARP, SEQ, PLAY, REC };
#define BUTTON(b) (1U << (b))
#define KEY_LED_BASE 14U /* fm1_led_set(): 0..13 buttons, 14..40 note keys */
#define KEY_COUNT 27U    /* F3..G5 */
#define KEY_FIRST_NOTE 53

/* ---- Pages: which encoder drives which parameter ---------------------- */
/* Encoder indices follow FM1 Open: 2..5 are the four K1-K4 knobs it uses for
 * per-track controls, 6 is its main data encoder, 0 and 1 the left pair.
 * If a physical knob turns out to be in a different place, edit these. */
typedef struct { uint8_t param, encoder; const char *name; } ui_row;

static const ui_row page_loop[] = {
    {AUDREY_FEEDBACK_GAIN, 6, "FEEDBACK"},
    {AUDREY_FREQUENCY, 0, "PITCH"},
    {AUDREY_FEEDBACK_BODY, 1, "BODY"},
    {AUDREY_FEEDBACK_LPF, 2, "LOWPASS"},
    {AUDREY_FEEDBACK_HPF, 3, "HIGHPASS"},
    {AUDREY_REVERB_MIX, 4, "REVERB MIX"},
    {AUDREY_REVERB_DECAY, 5, "REVERB DECAY"},
};
static const ui_row page_echo[] = {
    {AUDREY_ECHO_SEND, 2, "ECHO SEND"},
    {AUDREY_ECHO_TIME, 3, "ECHO TIME"},
    {AUDREY_ECHO_FEEDBACK, 4, "ECHO FEEDBACK"},
    {AUDREY_OUTPUT_VOLUME, 5, "OUTPUT LEVEL"},
};
typedef struct { const char *title; const ui_row *rows; unsigned count; } ui_page;
static const ui_page pages[] = {
    {"LOOP", page_loop, sizeof page_loop / sizeof page_loop[0]},
    {"ECHO", page_echo, sizeof page_echo / sizeof page_echo[0]},
};
#define PAGE_COUNT (sizeof pages / sizeof pages[0])

static const char *const encoder_names[7] = {"E1", "E2", "K1", "K2", "K3", "K4", "MAIN"};

/* ---- Font -------------------------------------------------------------- */
/* Five columns per glyph, bit 0 at the top. Digits followed by uppercase. */
static const uint8_t font[36][5] = {
    {0x3e, 0x51, 0x49, 0x45, 0x3e}, {0, 0x42, 0x7f, 0x40, 0},       {0x42, 0x61, 0x51, 0x49, 0x46},
    {0x21, 0x41, 0x45, 0x4b, 0x31}, {0x18, 0x14, 0x12, 0x7f, 0x10}, {0x27, 0x45, 0x45, 0x45, 0x39},
    {0x3c, 0x4a, 0x49, 0x49, 0x30}, {0x01, 0x71, 0x09, 0x05, 0x03}, {0x36, 0x49, 0x49, 0x49, 0x36},
    {0x06, 0x49, 0x49, 0x29, 0x1e}, {0x7e, 0x11, 0x11, 0x11, 0x7e}, {0x7f, 0x49, 0x49, 0x49, 0x36},
    {0x3e, 0x41, 0x41, 0x41, 0x22}, {0x7f, 0x41, 0x41, 0x22, 0x1c}, {0x7f, 0x49, 0x49, 0x49, 0x41},
    {0x7f, 0x09, 0x09, 0x09, 0x01}, {0x3e, 0x41, 0x49, 0x49, 0x7a}, {0x7f, 0x08, 0x08, 0x08, 0x7f},
    {0, 0x41, 0x7f, 0x41, 0},       {0x20, 0x40, 0x41, 0x3f, 0x01}, {0x7f, 0x08, 0x14, 0x22, 0x41},
    {0x7f, 0x40, 0x40, 0x40, 0x40}, {0x7f, 0x02, 0x0c, 0x02, 0x7f}, {0x7f, 0x04, 0x08, 0x10, 0x7f},
    {0x3e, 0x41, 0x41, 0x41, 0x3e}, {0x7f, 0x09, 0x09, 0x09, 0x06}, {0x3e, 0x41, 0x51, 0x21, 0x5e},
    {0x7f, 0x09, 0x19, 0x29, 0x46}, {0x46, 0x49, 0x49, 0x49, 0x31}, {0x01, 0x01, 0x7f, 0x01, 0x01},
    {0x3f, 0x40, 0x40, 0x40, 0x3f}, {0x1f, 0x20, 0x40, 0x20, 0x1f}, {0x3f, 0x40, 0x38, 0x40, 0x3f},
    {0x63, 0x14, 0x08, 0x14, 0x63}, {0x07, 0x08, 0x70, 0x08, 0x07}, {0x61, 0x51, 0x49, 0x45, 0x43}};

static const uint8_t *glyph(char c)
{
    static const uint8_t punct[][6] = {
        /* char, 5 columns */
        {'.', 0, 0x60, 0x60, 0, 0},       {'-', 0x08, 0x08, 0x08, 0x08, 0x08},
        {'+', 0x08, 0x08, 0x3e, 0x08, 0x08}, {'%', 0x23, 0x13, 0x08, 0x64, 0x62},
        {'/', 0x20, 0x10, 0x08, 0x04, 0x02}, {':', 0, 0x36, 0x36, 0, 0},
        {'#', 0x14, 0x7f, 0x14, 0x7f, 0x14}, {'>', 0, 0x41, 0x22, 0x14, 0x08},
    };
    if (c >= '0' && c <= '9') return font[c - '0'];
    if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
    if (c >= 'A' && c <= 'Z') return font[10 + c - 'A'];
    for (unsigned i = 0; i < sizeof punct / sizeof punct[0]; ++i)
        if (punct[i][0] == (uint8_t)c) return &punct[i][1];
    return NULL; /* space and unknown characters draw nothing */
}

/* ---- Band renderer ----------------------------------------------------- */
/* The screen is drawn in 16-row bands into one DMA buffer, one band per
 * control poll, only for bands marked dirty. */
enum { BAND_ROWS = 16, BANDS = FM1_SCREEN_HEIGHT / BAND_ROWS };
_Static_assert(FM1_SCREEN_WIDTH * BAND_ROWS <= FM1_SCREEN_DMA_PIXELS, "LCD band capacity");
static uint16_t band_px[FM1_SCREEN_WIDTH * BAND_ROWS];
static unsigned band_top;
static uint32_t dirty_bands;

static void mark(unsigned y, unsigned h)
{
    if (!h) return;
    for (unsigned b = y / BAND_ROWS; b <= (y + h - 1) / BAND_ROWS && b < BANDS; ++b) dirty_bands |= 1U << b;
}

static void fill(int x, int y, int w, int h, uint16_t color)
{
    int y0 = y < (int)band_top ? (int)band_top : y;
    int y1 = y + h > (int)(band_top + BAND_ROWS) ? (int)(band_top + BAND_ROWS) : y + h;
    int x0 = x < 0 ? 0 : x;
    int x1 = x + w > (int)FM1_SCREEN_WIDTH ? (int)FM1_SCREEN_WIDTH : x + w;
    for (int row = y0; row < y1; ++row) {
        uint16_t *line = band_px + (unsigned)(row - (int)band_top) * FM1_SCREEN_WIDTH;
        for (int col = x0; col < x1; ++col) line[col] = color;
    }
}

static unsigned text_width(const char *s, unsigned scale) { return (unsigned)strlen(s) * 6U * scale; }

static void text(int x, int y, const char *s, unsigned scale, uint16_t color)
{
    if (y >= (int)(band_top + BAND_ROWS) || y + 7 * (int)scale <= (int)band_top) return;
    for (; *s; ++s, x += 6 * (int)scale) {
        const uint8_t *g = glyph(*s);
        if (!g) continue;
        for (int col = 0; col < 5; ++col)
            for (int row = 0; row < 7; ++row)
                if (g[col] & (1U << row))
                    fill(x + col * (int)scale, y + row * (int)scale, (int)scale, (int)scale, color);
    }
}

static void text_right(int right, int y, const char *s, unsigned scale, uint16_t color)
{
    text(right - (int)text_width(s, scale) + (int)scale, y, s, scale, color);
}

/* ---- Value formatting (no printf: the SDK libc has no float formatting) - */
static char *put_uint(char *out, uint32_t v)
{
    char tmp[11];
    unsigned n = 0;
    do { tmp[n++] = (char)('0' + v % 10U); v /= 10U; } while (v);
    while (n) *out++ = tmp[--n];
    *out = 0;
    return out;
}

/* value with `decimals` digits after the point, rounded; optional forced sign */
static char *put_fixed(char *out, float value, unsigned decimals, int plus)
{
    uint32_t scale = 1;
    for (unsigned i = 0; i < decimals; ++i) scale *= 10U;
    int negative = value < 0.0f;
    float mag = negative ? -value : value;
    uint32_t scaled = (uint32_t)(mag * (float)scale + 0.5f);
    if (negative && scaled) *out++ = '-';
    else if (plus) *out++ = '+';
    out = put_uint(out, scaled / scale);
    if (decimals) {
        *out++ = '.';
        uint32_t frac = scaled % scale;
        for (uint32_t div = scale / 10U; div; div /= 10U) { *out++ = (char)('0' + frac / div); frac %= div; }
        *out = 0;
    }
    return out;
}

static void append(char *out, const char *s) { strcpy(out + strlen(out), s); }

static void format_value(unsigned param, char out[16])
{
    static const char *const names[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    const float v = audrey_synth_display_value(param);
    out[0] = 0;
    switch (param) {
    case AUDREY_FREQUENCY: {
        int note = (int)(v + 0.5f);
        strcpy(out, names[note % 12]);
        put_uint(out + strlen(out), (uint32_t)(note / 12 - 1));
        append(out, " ");
        const float hz = audrey_mtof(v); /* same mtof as the engine */
        put_fixed(out + strlen(out), hz, hz < 100.0f ? 1 : 0, 0);
        append(out, "HZ");
        break;
    }
    case AUDREY_FEEDBACK_GAIN:
        put_fixed(out, v, 1, 1);
        append(out, "DB");
        break;
    case AUDREY_FEEDBACK_BODY:
        put_fixed(out, v * 1000.0f, 1, 0);
        append(out, "MS");
        break;
    case AUDREY_FEEDBACK_LPF:
    case AUDREY_FEEDBACK_HPF:
        if (v >= 1000.0f) { put_fixed(out, v / 1000.0f, v >= 10000.0f ? 1 : 2, 0); append(out, "KHZ"); }
        else { put_fixed(out, v, 0, 0); append(out, "HZ"); }
        break;
    case AUDREY_REVERB_DECAY:
        put_fixed(out, v, 2, 0);
        break;
    case AUDREY_ECHO_TIME:
        put_fixed(out, v * 1000.0f, 0, 0);
        append(out, "MS");
        break;
    default: /* mix, send, echo feedback, output */
        put_fixed(out, v * 100.0f, 0, 0);
        append(out, "%");
        break;
    }
}

/* ---- UI state ---------------------------------------------------------- */
enum { HEADER_H = 18, ROW_Y = 22, ROW_H = 28, FOOTER_Y = 224 };

static unsigned page;
static int octave; /* keyboard shift in octaves, -3..0 */
static uint32_t previous_buttons, previous_keys;
static int lit_key = -1;
static const char *notice;
static char notice_text[24];
static uint32_t notice_until, stats_at;
static unsigned cpu_peak;
static uint32_t xruns, xrun_base;
static uint8_t stats_seen;
static uint16_t led_state;
static char shown[AUDREY_PARAM_COUNT][16];
static uint8_t shown_bar[AUDREY_PARAM_COUNT];

static const ui_row *row_of(unsigned param, unsigned *index)
{
    for (unsigned i = 0; i < pages[page].count; ++i)
        if (pages[page].rows[i].param == param) { if (index) *index = i; return &pages[page].rows[i]; }
    return NULL;
}

static void mark_row(unsigned index) { mark(ROW_Y + index * ROW_H, ROW_H); }
static void mark_all(void) { dirty_bands = (1U << BANDS) - 1U; }

static void show_notice(const char *s, uint32_t now, uint32_t ms)
{
    notice = s;
    notice_until = now + ms;
    mark(FOOTER_Y, FM1_SCREEN_HEIGHT - FOOTER_Y);
}

static void draw_screen(void)
{
    fill(0, (int)band_top, FM1_SCREEN_WIDTH, BAND_ROWS, BACK);

    /* Header: name, page tabs */
    text(6, 2, "AUDREY II", 2, ACCENT);
    for (unsigned p = 0; p < PAGE_COUNT; ++p) {
        int right = (int)FM1_SCREEN_WIDTH - 6 - (int)(PAGE_COUNT - 1 - p) * 34;
        text_right(right, 6, pages[p].title, 1, p == page ? TEXT : DIM);
        if (p == page) fill(right - (int)text_width(pages[p].title, 1) + 1, 15, (int)text_width(pages[p].title, 1) - 1, 1, ACCENT);
    }
    fill(0, HEADER_H, FM1_SCREEN_WIDTH, 1, PANEL);

    /* Parameter rows */
    for (unsigned i = 0; i < pages[page].count; ++i) {
        const ui_row *r = &pages[page].rows[i];
        const int y = ROW_Y + (int)(i * ROW_H);
        text(6, y + 2, encoder_names[r->encoder], 1, DIM);
        text(36, y + 2, r->name, 1, TEXT);
        text_right((int)FM1_SCREEN_WIDTH - 6, y + 2, shown[r->param], 1,
                   r->param == AUDREY_FEEDBACK_GAIN ? AMBER : ACCENT);
        const int bar_w = (int)FM1_SCREEN_WIDTH - 12;
        const int filled = (int)shown_bar[r->param] * bar_w / 255;
        fill(6, y + 13, bar_w, 7, PANEL);
        fill(6, y + 13, filled, 7, r->param == AUDREY_FEEDBACK_GAIN ? AMBER : ACCENT);
    }

    /* Footer: notice, or status */
    fill(0, FOOTER_Y - 2, FM1_SCREEN_WIDTH, 1, PANEL);
    if (notice) {
        text(6, FOOTER_Y + 4, notice, 1, AMBER);
    } else {
        char s[16];
        text(6, FOOTER_Y + 4, audrey_synth_half_time() ? "HALF TIME" : "FULL TIME", 1,
             audrey_synth_half_time() ? AMBER : DIM);
        strcpy(s, "OCT ");
        if (octave < 0) { append(s, "-"); put_uint(s + strlen(s), (uint32_t)-octave); }
        else put_uint(s + strlen(s), (uint32_t)octave);
        text(96, FOOTER_Y + 4, s, 1, DIM);
        strcpy(s, "CPU ");
        put_uint(s + strlen(s), cpu_peak);
        append(s, "%");
        text_right((int)FM1_SCREEN_WIDTH - 6, FOOTER_Y + 4, s, 1,
                   xruns ? RED : (cpu_peak > 75 ? AMBER : GREEN));
    }
}

static void flush_one_band(void)
{
    if (!dirty_bands || fm1_screen_pending()) return;
    unsigned band = 0;
    while (!(dirty_bands & (1U << band))) ++band;
    band_top = band * BAND_ROWS;
    draw_screen();
    if (fm1_screen_submit(0, band_top, FM1_SCREEN_WIDTH, BAND_ROWS, band_px,
                          FM1_SCREEN_WIDTH * BAND_ROWS) == 0)
        dirty_bands &= ~(1U << band);
}

/* Re-format values; mark rows whose text or bar moved. */
static void refresh_values(void)
{
    for (unsigned p = 0; p < AUDREY_PARAM_COUNT; ++p) {
        char s[16];
        format_value(p, s);
        float norm = audrey_synth_get(p);
        uint8_t bar = (uint8_t)(norm * 255.0f + 0.5f);
        if (strcmp(s, shown[p]) || bar != shown_bar[p]) {
            strcpy(shown[p], s);
            shown_bar[p] = bar;
            unsigned index;
            if (row_of(p, &index)) mark_row(index);
        }
    }
}

static void set_led(unsigned led, int on)
{
    uint16_t bit = (uint16_t)(1U << led);
    if (!!(led_state & bit) == !!on) return;
    led_state = (uint16_t)(on ? led_state | bit : led_state & ~bit);
    fm1_led_set(led, on);
}

static void update_leds(void)
{
    set_led(FX, page == 1);
    set_led(PLAY, audrey_synth_half_time());
    set_led(OCT_DOWN, octave > -3);
    set_led(OCT_UP, octave < 0);
}

static void set_pitch_from_key(unsigned key)
{
    float note = (float)(KEY_FIRST_NOTE + (int)key + 12 * octave);
    audrey_synth_set(AUDREY_FREQUENCY, (note - 16.0f) / 56.0f);
    if (lit_key >= 0) fm1_led_set(KEY_LED_BASE + (unsigned)lit_key, 0);
    lit_key = (int)key;
    fm1_led_set(KEY_LED_BASE + key, 1);
}

/* ---- SDK entry points --------------------------------------------------- */

void groove_screen_init(void)
{
    audrey_render_init(); /* idempotent; the audio start path calls it too */
    page = 0;
    octave = -2; /* keys F3..G5 -> F1..G3, around Audrey's default E2 */
    previous_buttons = previous_keys = 0;
    lit_key = -1;
    notice = NULL;
    cpu_peak = 0;
    xruns = xrun_base = 0;
    stats_seen = 0;
    led_state = 0;
    memset(shown, 0, sizeof shown);
    memset(shown_bar, 0, sizeof shown_bar);
    fm1_controls_init();
    for (unsigned led = 0; led < KEY_LED_BASE + KEY_COUNT; ++led) fm1_led_set(led, 0);
    fm1_screen_init();
    fm1_screen_fill(0, 0, FM1_SCREEN_WIDTH, FM1_SCREEN_HEIGHT, BACK);
    stats_at = fm1_millis();
    refresh_values();
    update_leds();
    mark_all();
}

void groove_screen_control(void)
{
    struct fm1_controls c;
    fm1_controls_read(&c);
    const uint32_t now = fm1_millis();
    const uint32_t pressed = c.buttons & ~previous_buttons;
    const uint32_t keys_down = c.keys & ~previous_keys;
    previous_buttons = c.buttons;
    previous_keys = c.keys;

    /* MASTER pot keeps the SDK's master gain path (fm1_output_mix). */
    if (groove_master_update(c.knob)) {
        unsigned level = fm1_engine_output_level();
        strcpy(notice_text, "MASTER ");
        put_uint(notice_text + strlen(notice_text), (level * 100U + 63U) / 127U);
        show_notice(notice_text, now, 1200U);
    }

    if (pressed & BUTTON(FX)) {
        page = (page + 1U) % PAGE_COUNT;
        mark_all();
    }
    if (pressed & BUTTON(PLAY)) {
        audrey_synth_set_half_time(!audrey_synth_half_time());
        mark(FOOTER_Y, FM1_SCREEN_HEIGHT - FOOTER_Y);
    }
    if (pressed & (BUTTON(OCT_DOWN) | BUTTON(OCT_UP))) {
        int next = octave + !!(pressed & BUTTON(OCT_UP)) - !!(pressed & BUTTON(OCT_DOWN));
        octave = next < -3 ? -3 : (next > 0 ? 0 : next);
        if (lit_key >= 0) { fm1_led_set(KEY_LED_BASE + (unsigned)lit_key, 0); lit_key = -1; }
        mark(FOOTER_Y, FM1_SCREEN_HEIGHT - FOOTER_Y);
    }

    /* Encoders: relative detents on the current page. */
    const int fine = (c.buttons & BUTTON(GLO)) != 0;
    const int reset = (c.buttons & BUTTON(HOME)) != 0;
    for (unsigned i = 0; i < pages[page].count; ++i) {
        const ui_row *r = &pages[page].rows[i];
        int delta = c.encoders[r->encoder];
        if (!delta) continue;
        if (reset) {
            audrey_synth_set(r->param, audrey_default_norm[r->param]);
            continue;
        }
        int mag = delta < 0 ? -delta : delta;
        float step = fine ? 0.002f : (mag >= 3 ? 0.03f : 0.01f);
        audrey_synth_set(r->param, audrey_synth_get(r->param) + (float)delta * step);
    }

    /* Keys: newest pressed key sets the string pitch. */
    if (keys_down)
        for (unsigned k = KEY_COUNT; k-- > 0;)
            if (keys_down & (1U << k)) { set_pitch_from_key(k); break; }

    /* Audio load: peak ISR time as % of one 128-frame block. */
    if (now - stats_at >= 500U) {
        stats_at = now;
        struct fm1_audio_stats st;
        fm1_audio_stats_read(&st);
        uint32_t block_ticks = fm1_device_clock() / 1000U * FM1_BLOCK_FRAMES / 44U;
        unsigned peak = block_ticks ? (unsigned)(st.peak_ticks / (block_ticks / 100U + 1U)) : 0U;
        if (!stats_seen) { stats_seen = 1; xrun_base = st.overruns; } /* ignore start-up */
        const uint32_t x = st.overruns - xrun_base;
        if (x != xruns) show_notice("AUDIO OVERLOAD", now, 2500U);
        if (peak != cpu_peak || x != xruns) {
            cpu_peak = peak;
            xruns = x;
            mark(FOOTER_Y, FM1_SCREEN_HEIGHT - FOOTER_Y);
        }
    }
    if (notice && (int32_t)(now - notice_until) >= 0) {
        notice = NULL;
        mark(FOOTER_Y, FM1_SCREEN_HEIGHT - FOOTER_Y);
    }

    refresh_values();
    update_leds();
    flush_one_band();
}

/* Other FM1 Open screen hooks. Audrey has no sequencer, so transport and
 * tap-tempo requests are ignored. */
void groove_screen_tap(uint32_t now) { (void)now; }
void groove_screen_mmc(unsigned command) { (void)command; }
