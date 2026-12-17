/* SPDX-License-Identifier: GPL-3.0-only WITH GPL-3.0-linking-exception
 * Audrey II for M-VAVE FM-1: panel UI. Replaces FM1 Open's app/screen.c.
 *
 * The FM1 SDK calls groove_screen_init() once and groove_screen_control()
 * repeatedly from its control task. This file reads the panel, writes knob
 * positions to the Audrey engine (audrey_synth_set) and draws the LCD in the
 * style of the Audrey II panel: black, gold rings, white knobs.
 *
 * Panel map (see README.md):
 *   K1-K4      : the four knobs drawn along the bottom of the screen, on
 *                three pages that follow the signal flow:
 *                  STRING  feedback, frequency, body, vol
 *                  TONE    highpass, lowpass, dry-wet, decay
 *                  DELAY   mix, repeats, time, !! (half-time echo)
 *   MAIN       : feedback gain on every page (the "big knob")
 *   E1         : previous / next page
 *   FX         : next page             PLAY : toggle !! (half-time echo)
 *   OCT- / OCT+: keyboard octave       GLO (hold): fine adjust
 *   GLO (tap)  : global menu (DEBUG, ABOUT pages, chosen with E1 or FX like the
 *                main pages). HOME goes back to the panel. The LED of the
 *                current side stays on: GLO in the menu, HOME on the panel.
 *   HOME (hold) + knob: reset that parameter to its power-up value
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

/* RGB565, taken from the Audrey II panel. */
enum {
    BACK = 0x0861,  /* #0d0d0d panel black */
    GOLD = 0xcd0b,  /* #c9a15a print gold */
    DIM = 0x5a45,   /* #5a4828 faded gold */
    TRACK = 0x3963, /* #3a2e1a unlit ring */
    WHITE = 0xf79d, /* #f2f0ea knob caps */
    NOTCH = 0x0000,
    AMBER = 0xfd20,
    RED = 0xf800
};

/* Physical buttons (bit numbers of fm1_controls.buttons), as in FM1 Open. */
enum { OCT_DOWN, OCT_UP, FX, SCL, ENV, LFO, EDIT, GLO, HOME, SAVE, ARP, SEQ, PLAY, REC };
#define BUTTON(b) (1U << (b))
#define KEY_LED_BASE 14U /* fm1_led_set(): 0..13 buttons, 14..40 note keys */
#define KEY_COUNT 27U    /* F3..G5 */
#define KEY_FIRST_NOTE 53

/* ---- Pages ------------------------------------------------------------- */
/* Encoder indices follow FM1 Open: 2..5 are its K1-K4 knobs (its own screens
 * label them that way), 6 is the main data encoder, 0 the first of the left
 * pair. If a physical knob turns out to be somewhere else, edit these. */
enum { ENC_E1 = 0, ENC_K1 = 2, ENC_MAIN = 6 };
enum { SLOT_HALF = 0xff }; /* the !! toggle, not an engine parameter */

typedef struct {
    uint8_t param;     /* audrey_param, or SLOT_HALF */
    const char *label; /* panel label under the knob, <= 9 characters */
    const char *name;  /* name in the focus area, <= 10 characters */
} ui_slot;

typedef struct { const char *title; ui_slot slots[4]; } ui_page;

static const ui_page pages[] = {
    {"STRING",
     {{AUDREY_FEEDBACK_GAIN, "FEEDBACK", "FEEDBACK"},
      {AUDREY_FREQUENCY, "FREQUENCY", "FREQUENCY"},
      {AUDREY_FEEDBACK_BODY, "BODY", "BODY"},
      {AUDREY_OUTPUT_VOLUME, "VOL", "VOLUME"}}},
    {"TONE",
     {{AUDREY_FEEDBACK_HPF, "HIGHPASS", "HIGHPASS"},
      {AUDREY_FEEDBACK_LPF, "LOWPASS", "LOWPASS"},
      {AUDREY_REVERB_MIX, "DRY-WET", "REVERB MIX"},
      {AUDREY_REVERB_DECAY, "DECAY", "DECAY"}}},
    {"DELAY",
     {{AUDREY_ECHO_SEND, "MIX", "DELAY MIX"},
      {AUDREY_ECHO_FEEDBACK, "REPEATS", "REPEATS"},
      {AUDREY_ECHO_TIME, "TIME", "DELAY TIME"},
      {SLOT_HALF, "!!", "HALF TIME"}}},
};
#define PAGE_COUNT (sizeof pages / sizeof pages[0])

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
        {'!', 0, 0, 0x5f, 0, 0},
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
 * control poll, only for bands marked dirty. Every shape below clips itself
 * to the current band. */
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

/* rows [y0, y1) of the screen that fall in the current band */
static int band_rows(int *y0, int *y1)
{
    if (*y0 < (int)band_top) *y0 = (int)band_top;
    if (*y1 > (int)(band_top + BAND_ROWS)) *y1 = (int)(band_top + BAND_ROWS);
    return *y0 < *y1;
}

static void fill(int x, int y, int w, int h, uint16_t color)
{
    int y0 = y, y1 = y + h;
    if (!band_rows(&y0, &y1)) return;
    int x0 = x < 0 ? 0 : x;
    int x1 = x + w > (int)FM1_SCREEN_WIDTH ? (int)FM1_SCREEN_WIDTH : x + w;
    for (int row = y0; row < y1; ++row) {
        uint16_t *line = band_px + (unsigned)(row - (int)band_top) * FM1_SCREEN_WIDTH;
        for (int col = x0; col < x1; ++col) line[col] = color;
    }
}

static void frame(int x, int y, int w, int h, uint16_t color)
{
    fill(x, y, w, 1, color);
    fill(x, y + h - 1, w, 1, color);
    fill(x, y, 1, h, color);
    fill(x + w - 1, y, 1, h, color);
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

static void text_center(int cx, int y, const char *s, unsigned scale, uint16_t color)
{
    text(cx - ((int)text_width(s, scale) - (int)scale) / 2, y, s, scale, color);
}

/* Angle of (x, y) in degrees, 0..360, clockwise from +x (screen y points down).
 * Polynomial atan, good to about 0.01 degrees: plenty for 1-pixel rings. */
static float angle_deg(float x, float y)
{
    const float ax = audrey_absf(x), ay = audrey_absf(y);
    const float hi = audrey_maxf(ax, ay);
    if (hi == 0.0f) return 0.0f;
    const float a = audrey_minf(ax, ay) / hi, s = a * a;
    float r = ((-0.0464964749f * s + 0.15931422f) * s - 0.327622764f) * s * a + a;
    if (ay > ax) r = 1.57079637f - r;
    if (x < 0.0f) r = 3.14159274f - r;
    if (y < 0.0f) r = -r;
    float deg = r * 57.2957795f;
    return deg < 0.0f ? deg + 360.0f : deg;
}

/* Knob sweep: 270 degrees, from bottom-left (value 0) over the top to
 * bottom-right (value 1), like a pot. */
#define SWEEP_START 135.0f
#define SWEEP 270.0f

/* A panel knob: white cap with a black pointer, inside a gold value ring.
 * r is the cap radius; the ring sits ring_gap pixels outside it. */
static void draw_knob(int cx, int cy, int r, int ring_gap, int ring_w, float value)
{
    const int ring = r + ring_gap, reach = ring + ring_w;
    int y0 = cy - reach, y1 = cy + reach + 1;
    if (!band_rows(&y0, &y1)) return;
    float ps, pc;
    audrey_sincosf((SWEEP_START + SWEEP * value) * 0.0174532925f, &ps, &pc);
    const float cap2 = (float)(r * r) + 0.5f;
    const float ring_in = (float)ring - (float)ring_w * 0.5f, ring_out = (float)ring + (float)ring_w * 0.5f;
    const float in2 = ring_in * ring_in, out2 = ring_out * ring_out;
    const float track_in = ((float)ring - 0.5f) * ((float)ring - 0.5f);
    const float track_out = ((float)ring + 0.5f) * ((float)ring + 0.5f);
    const float lit = SWEEP * value;
    for (int y = y0; y < y1; ++y) {
        uint16_t *line = band_px + (unsigned)(y - (int)band_top) * FM1_SCREEN_WIDTH;
        const float dy = (float)(y - cy);
        for (int x = cx - reach; x <= cx + reach; ++x) {
            if (x < 0 || x >= (int)FM1_SCREEN_WIDTH) continue;
            const float dx = (float)(x - cx), d2 = dx * dx + dy * dy;
            if (d2 <= cap2) {
                /* pointer: a 3-pixel bar from 30% to 90% of the radius */
                const float along = dx * pc + dy * ps, across = audrey_absf(dx * ps - dy * pc);
                const int pointer = across <= 1.2f && along >= (float)r * 0.3f && along <= (float)r * 0.92f;
                line[x] = pointer ? NOTCH : WHITE;
            } else if (d2 >= in2 && d2 <= out2) {
                float u = angle_deg(dx, dy) - SWEEP_START;
                if (u < 0.0f) u += 360.0f;
                if (u > SWEEP) continue;
                if (u <= lit) line[x] = GOLD;
                else if (d2 >= track_in && d2 <= track_out) line[x] = TRACK;
            }
        }
    }
}

/* The feedback vortex: thin concentric rings that light up from the inside
 * as feedback gain rises. Clipped to rows [clip0, clip1). */
static void draw_vortex(int cx, int cy, int r0, int step, unsigned count, unsigned lit, int clip0, int clip1)
{
    const int reach = r0 + step * (int)(count - 1) + 1;
    int y0 = cy - reach, y1 = cy + reach + 1;
    if (y0 < clip0) y0 = clip0;
    if (y1 > clip1) y1 = clip1;
    if (!band_rows(&y0, &y1)) return;
    for (int y = y0; y < y1; ++y) {
        uint16_t *line = band_px + (unsigned)(y - (int)band_top) * FM1_SCREEN_WIDTH;
        const float dy = (float)(y - cy);
        for (int x = cx - reach; x <= cx + reach; ++x) {
            if (x < 0 || x >= (int)FM1_SCREEN_WIDTH) continue;
            const float dx = (float)(x - cx), d = audrey_sqrtf(dx * dx + dy * dy) - (float)r0;
            if (d < -0.5f) continue;
            const int i = (int)(d / (float)step + 0.5f);
            if (i >= (int)count || audrey_absf(d - (float)(i * step)) > 0.5f) continue;
            line[x] = (unsigned)i < lit ? (i & 1 ? DIM : GOLD) : TRACK;
        }
    }
}

/* The !! toggle switch, drawn like the panel's bat-handle switch. */
static void draw_switch(int cx, int cy, int scale, int on)
{
    const int w = 8 * scale, h = 15 * scale;
    frame(cx - w, cy - h, 2 * w, 2 * h, GOLD);
    fill(cx - w + 2 * scale, on ? cy - h + 2 * scale : cy + scale, 2 * w - 4 * scale, h - 3 * scale, WHITE);
    fill(cx - w + 2 * scale, on ? cy - 2 * scale : cy + scale, 2 * w - 4 * scale, scale, NOTCH);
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

/* ---- Layout ------------------------------------------------------------ */
/* Header (title, page), focus area (the last knob touched, big, inside the
 * feedback vortex), the K1-K4 knob row in panel order, footer. */
enum {
    HEADER_LINE = 26,
    FOCUS_Y0 = 28, FOCUS_Y1 = 124, FOCUS_CX = 52, FOCUS_CY = 76, FOCUS_TEXT_X = 112,
    ROW_Y0 = 134, ROW_Y1 = 220, ROW_CY = 158, ROW_PITCH = 60, ROW_X0 = 30,
    FOOTER_LINE = 221, FOOTER_Y = 228,
    VORTEX_RINGS = 6
};

/* ---- UI state ---------------------------------------------------------- */
static unsigned page;
static uint8_t focus = AUDREY_FEEDBACK_GAIN; /* audrey_param or SLOT_HALF */
static int octave; /* keyboard shift in octaves, -3..0 */
static uint32_t previous_buttons, previous_keys;
static int lit_key = -1;
static const char *notice;
static char notice_text[24];
static uint32_t notice_until, stats_at;
/* Audio load, % of one block: mean of the last 0.5 s, and the slowest block of
 * the last 4 s with its split (parameter updates / engine / limiter). */
static unsigned cpu_avg, cpu_peak, hold_windows;
/* Debug page figures, all % of one 128-frame block. */
static struct {
    unsigned reverb, echo, rest, params, limit; /* averages over the last 0.5 s */
    unsigned pk_params, pk_engine, pk_limit;    /* split of the slowest block (4 s) */
    unsigned sdk_peak;                          /* stock peak since boot */
    unsigned handlers;                          /* parameter recomputes in the window */
    unsigned check;                             /* changes when any figure changes */
} dbg;
enum { VIEW_PANEL, VIEW_DEBUG, VIEW_ABOUT };
static uint8_t view, glo_used;           /* view: VIEW_* */
static uint8_t global_page = VIEW_DEBUG; /* last global page shown */
static unsigned battery_raw;   /* smoothed ADC, 0..1023 */
static int battery_seen;
static uint32_t previous_glo;
static uint32_t xruns, xrun_base;
static uint8_t stats_seen;
static uint16_t led_state;
static char shown[AUDREY_PARAM_COUNT][16];
static uint8_t shown_pos[AUDREY_PARAM_COUNT];
static int shown_half = -1;
static unsigned shown_lit = ~0U;

static void mark_header(void) { mark(0, FOCUS_Y0); }
static void mark_focus(void) { mark(FOCUS_Y0, FOCUS_Y1 - FOCUS_Y0); }
static void mark_row(void) { mark(ROW_Y0, ROW_Y1 - ROW_Y0); }
static void mark_footer(void) { mark(FOOTER_LINE, FM1_SCREEN_HEIGHT - FOOTER_LINE); }
static void mark_all(void) { dirty_bands = (1U << BANDS) - 1U; }

static int on_page(unsigned param)
{
    for (unsigned i = 0; i < 4; ++i)
        if (pages[page].slots[i].param == param) return 1;
    return 0;
}

/* Where a parameter lives: its page and K index (first match). */
static const ui_slot *find_slot(unsigned param, unsigned *page_out, unsigned *index_out)
{
    for (unsigned p = 0; p < PAGE_COUNT; ++p)
        for (unsigned i = 0; i < 4; ++i)
            if (pages[p].slots[i].param == param) {
                if (page_out) *page_out = p;
                if (index_out) *index_out = i;
                return &pages[p].slots[i];
            }
    return NULL;
}

static void show_notice(const char *s, uint32_t now, uint32_t ms)
{
    notice = s;
    notice_until = now + ms;
    mark_footer();
}

static void set_focus(uint8_t param)
{
    if (focus == param) return;
    focus = param;
    mark_focus();
}

/* Short value for the knob row: the frequency shows just its note name. */
static void short_value(unsigned param, char out[16])
{
    strcpy(out, shown[param]);
    if (param == AUDREY_FREQUENCY) {
        for (char *c = out; *c; ++c)
            if (*c == ' ') { *c = 0; break; }
    }
}

/* Debug page: where the audio time goes. One row = label, bar, percent of the
 * time available for one 128-frame block (so 100% is an audio dropout). */
static void debug_row(int y, const char *label, unsigned pct, uint16_t colour)
{
    char s[12];
    text(6, y, label, 1, colour);
    fill(150, y + 1, 62, 5, TRACK);
    fill(150, y + 1, (int)(pct > 100U ? 62U : pct * 62U / 100U), 5, colour == WHITE ? GOLD : colour);
    put_uint(s, pct);
    append(s, "%");
    text_right((int)FM1_SCREEN_WIDTH - 6, y, s, 1, WHITE);
}

static void draw_debug(void)
{
    char s[24];
    int y = 32;
    text(6, y, "AVERAGE OVER 0.5 S", 1, DIM); y += 12;
    debug_row(y, "CPU TOTAL", cpu_avg, WHITE); y += 12;
    debug_row(y, " REVERB", dbg.reverb, GOLD); y += 12;
    debug_row(y, " ECHO", dbg.echo, GOLD); y += 12;
    debug_row(y, " STRINGS+FILTERS", dbg.rest, GOLD); y += 12;
    debug_row(y, " KNOB UPDATES", dbg.params, GOLD); y += 12;
    debug_row(y, " LIMITER", dbg.limit, GOLD); y += 14;
    text(6, y, "SLOWEST BLOCK IN 4 S", 1, DIM); y += 12;
    debug_row(y, "CPU TOTAL", cpu_peak, WHITE); y += 12;
    debug_row(y, " ENGINE", dbg.pk_engine, GOLD); y += 12;
    debug_row(y, " KNOB UPDATES", dbg.pk_params, GOLD); y += 12;
    debug_row(y, " LIMITER", dbg.pk_limit, GOLD); y += 14;
    debug_row(y, "SDK PEAK SINCE BOOT", dbg.sdk_peak, DIM); y += 12;
    strcpy(s, "OVERLOADS ");
    put_uint(s + strlen(s), xruns);
    text(6, y, s, 1, xruns ? RED : DIM);
    strcpy(s, "RECOMPUTES ");
    put_uint(s + strlen(s), dbg.handlers);
    text_right((int)FM1_SCREEN_WIDTH - 6, y, s, 1, DIM);
    y += 12;
    strcpy(s, "BATTERY ADC ");
    put_uint(s + strlen(s), battery_raw);
    append(s, "/1023");
    text(6, y, s, 1, WHITE);
}

/* About page: who made what. The font has no commas or brackets. */
static void draw_about(void)
{
    char s[24];
    int y = 36;
    strcpy(s, "FM-1 PORT ");
    append(s, AUDREY_VERSION);
    text(6, y, s, 1, WHITE); y += 14;
    text(6, y, "BUILT ON FM1 OPEN BY M-VAVE", 1, DIM); y += 18;
    text(6, y, "ORIGINAL AUDREY II", 1, GOLD); y += 12;
    text(6, y, "NICK DONALDSON", 1, WHITE); y += 10;
    text(6, y, "  CONCEPT AND FIRMWARE", 1, DIM); y += 12;
    text(6, y, "ROEY TSEMAH", 1, WHITE); y += 10;
    text(6, y, "  VISUAL AND HARDWARE DESIGN", 1, DIM); y += 14;
    text(6, y, "FM-1 PORT", 1, GOLD); y += 12;
    text(6, y, "MATHEUS SOUZA", 1, WHITE); y += 10;
    text(6, y, "  PORTED THE FIRMWARE TO THE FM-1", 1, DIM); y += 14;
    text(6, y, "REVERB", 1, GOLD); y += 12;
    text(6, y, "SEAN COSTELLO VIA DAISYSP", 1, DIM); y += 14;
    text(6, y, "LICENSE", 1, GOLD); y += 12;
    text(6, y, "MIT ENGINE   GPL-3.0 PANEL UI", 1, DIM);
}

static void draw_screen(void)
{
    char s[24];
    const int half = audrey_synth_half_time();
    fill(0, (int)band_top, FM1_SCREEN_WIDTH, BAND_ROWS, BACK);

    /* Header: name, page title and page dots */
    text(6, 5, "AUDREY II", 2, GOLD);
    text(6 + (int)text_width("AUDREY II", 2) + 6, 12, AUDREY_VERSION, 1, DIM); /* small, on the title's baseline */
    text_right((int)FM1_SCREEN_WIDTH - 6, 5, view == VIEW_DEBUG ? "DEBUG" : (view == VIEW_ABOUT ? "ABOUT" : pages[page].title), 1, WHITE);
    {
        const unsigned count = view == VIEW_PANEL ? (unsigned)PAGE_COUNT : 2U;
        const unsigned now_at = view == VIEW_PANEL ? page : (unsigned)view - VIEW_DEBUG;
        for (unsigned p = 0; p < count; ++p)
            fill((int)FM1_SCREEN_WIDTH - 10 - (int)(count - 1 - p) * 9, 16, 4, 4, p == now_at ? GOLD : TRACK);
    }
    fill(0, HEADER_LINE, FM1_SCREEN_WIDTH, 1, DIM);

    if (view == VIEW_DEBUG) {
        draw_debug();
    } else if (view == VIEW_ABOUT) {
        draw_about();
    } else {
    /* Focus area: the vortex always shows feedback; the knob is the last one turned. */
    draw_vortex(FOCUS_CX, FOCUS_CY, 31, 3, VORTEX_RINGS, shown_lit, FOCUS_Y0, FOCUS_Y1);
    unsigned fp = 0, fi = 0;
    const ui_slot *fs = find_slot(focus, &fp, &fi);
    if (focus == SLOT_HALF) {
        draw_switch(FOCUS_CX, FOCUS_CY, 2, half);
        text(FOCUS_TEXT_X, 74, half ? "ON" : "OFF", 2, GOLD);
    } else {
        draw_knob(FOCUS_CX, FOCUS_CY, 20, 5, 3, (float)shown_pos[focus] / 255.0f);
        text(FOCUS_TEXT_X, 74, shown[focus], 2, GOLD);
    }
    if (fs) {
        text(FOCUS_TEXT_X, 50, fs->name, 2, WHITE);
        if (focus == AUDREY_FEEDBACK_GAIN) {
            strcpy(s, "MAIN / K1 STRING");
        } else {
            strcpy(s, "K");
            put_uint(s + 1, fi + 1U);
            append(s, " ");
            append(s, pages[fp].title);
        }
        text(FOCUS_TEXT_X, 100, s, 1, DIM);
    }

    /* Knob row: K1-K4 left to right, as on the FM-1 */
    for (unsigned i = 0; i < 4; ++i) {
        const ui_slot *slot = &pages[page].slots[i];
        const int cx = ROW_X0 + (int)i * ROW_PITCH;
        if (slot->param == SLOT_HALF) {
            draw_switch(cx, ROW_CY, 1, half);
            strcpy(s, half ? "ON" : "OFF");
        } else {
            draw_knob(cx, ROW_CY, 14, 5, 3, (float)shown_pos[slot->param] / 255.0f);
            short_value(slot->param, s);
        }
        text_center(cx, 186, slot->label, 1, slot->param == focus ? WHITE : GOLD);
        text_center(cx, 198, s, 1, WHITE);
        strcpy(s, "K");
        put_uint(s + 1, i + 1U);
        text_center(cx, 210, s, 1, DIM);
    }
    }

    /* Footer: notice, or status */
    fill(0, FOOTER_LINE, FM1_SCREEN_WIDTH, 1, DIM);
    if (notice) {
        text(6, FOOTER_Y, notice, 1, AMBER);
    } else {
        strcpy(s, "OCT ");
        if (octave < 0) { append(s, "-"); put_uint(s + strlen(s), (uint32_t)-octave); }
        else put_uint(s + strlen(s), (uint32_t)octave);
        text(6, FOOTER_Y, s, 1, DIM);
        if (half) text_center((int)FM1_SCREEN_WIDTH / 2, FOOTER_Y, "!! HALF", 1, AMBER);
        strcpy(s, "BAT ");
        put_uint(s + strlen(s), battery_raw);
        text_right((int)FM1_SCREEN_WIDTH - 6, FOOTER_Y, s, 1, xruns ? RED : DIM);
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

/* Re-format values; mark the parts of the screen that changed. */
static void refresh_values(void)
{
    for (unsigned p = 0; p < AUDREY_PARAM_COUNT; ++p) {
        char s[16];
        format_value(p, s);
        uint8_t pos = (uint8_t)(audrey_synth_get(p) * 255.0f + 0.5f);
        if (strcmp(s, shown[p]) || pos != shown_pos[p]) {
            strcpy(shown[p], s);
            shown_pos[p] = pos;
            if (on_page(p)) mark_row();
            if (p == focus) mark_focus();
        }
    }
    const int half = audrey_synth_half_time();
    if (half != shown_half) {
        shown_half = half;
        if (on_page(SLOT_HALF)) mark_row();
        if (focus == SLOT_HALF) mark_focus();
        mark_footer();
    }
    const unsigned lit = (unsigned)(audrey_synth_get(AUDREY_FEEDBACK_GAIN) * (float)VORTEX_RINGS + 0.5f);
    if (lit != shown_lit) {
        shown_lit = lit;
        mark_focus();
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
    set_led(FX, page != 0);
    set_led(GLO, view != VIEW_PANEL);
    set_led(HOME, view == VIEW_PANEL);
    set_led(PLAY, audrey_synth_half_time());
    set_led(OCT_DOWN, octave > -3);
    set_led(OCT_UP, octave < 0);
}

static void set_page(unsigned p)
{
    if (p == page) return;
    page = p;
    mark_header();
    mark_row();
}

static void set_pitch_from_key(unsigned key)
{
    float note = (float)(KEY_FIRST_NOTE + (int)key + 12 * octave);
    audrey_synth_set(AUDREY_FREQUENCY, (note - 16.0f) / 56.0f);
    set_focus(AUDREY_FREQUENCY);
    if (lit_key >= 0) fm1_led_set(KEY_LED_BASE + (unsigned)lit_key, 0);
    lit_key = (int)key;
    fm1_led_set(KEY_LED_BASE + key, 1);
}

/* One knob's detents applied to a slot. */
static void turn(uint8_t param, int delta, int fine, int reset)
{
    if (!delta) return;
    set_focus(param);
    if (param == SLOT_HALF) {
        audrey_synth_set_half_time(reset ? 0 : delta > 0);
        return;
    }
    if (reset) {
        audrey_synth_set(param, audrey_default_norm[param]);
        return;
    }
    int mag = delta < 0 ? -delta : delta;
    float step = fine ? 0.002f : (mag >= 3 ? 0.03f : 0.01f);
    audrey_synth_set(param, audrey_synth_get(param) + (float)delta * step);
}

/* FM1 Open's build requires the BLE MIDI host API to stay in the firmware
 * (the stock UI's Bluetooth page calls it). Audrey has no Bluetooth page, so
 * reference it here: BLE MIDI keeps working and the SDK link check passes. */
typedef void (*keep_fn)(void);
static const keep_fn volatile keep_linked[] = {
    (keep_fn)fm1_ble_scan, (keep_fn)fm1_ble_connect, (keep_fn)fm1_ble_disconnect,
    (keep_fn)fm1_ble_get_status, (keep_fn)fm1_ble_get_device, (keep_fn)fm1_bluetooth_get_status,
};
static volatile uintptr_t keep_sink;

/* ---- SDK entry points --------------------------------------------------- */

void groove_screen_init(void)
{
    audrey_render_init(); /* idempotent; the audio start path calls it too */
    for (unsigned i = 0; i < sizeof keep_linked / sizeof keep_linked[0]; ++i) keep_sink ^= (uintptr_t)keep_linked[i];
    page = 0;
    focus = AUDREY_FEEDBACK_GAIN;
    octave = -2; /* keys F3..G5 -> F1..G3, around Audrey's default E2 */
    previous_buttons = previous_keys = previous_glo = 0;
    view = VIEW_PANEL; global_page = VIEW_DEBUG; glo_used = 0;
    battery_seen = 0;
    lit_key = -1;
    notice = NULL;
    cpu_peak = 0;
    xruns = xrun_base = 0;
    stats_seen = 0;
    led_state = 0;
    memset(shown, 0, sizeof shown);
    memset(shown_pos, 0, sizeof shown_pos);
    shown_half = -1;
    shown_lit = ~0U;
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

    /* Battery pin, raw ADC, lightly smoothed (the SDK gives no volts or charger state). */
    {
        const unsigned old = battery_raw;
        battery_raw = battery_seen ? (battery_raw * 15U + c.battery + 8U) / 16U : c.battery;
        battery_seen = 1;
        if (battery_raw != old) {
            mark_footer();
            if (view == VIEW_DEBUG) mark(FOCUS_Y0, FOOTER_LINE - FOCUS_Y0);
        }
    }

    /* MASTER pot keeps the SDK's master gain path (fm1_output_mix). */
    if (groove_master_update(c.knob)) {
        unsigned level = fm1_engine_output_level();
        strcpy(notice_text, "MASTER ");
        put_uint(notice_text + strlen(notice_text), (level * 100U + 63U) / 127U);
        show_notice(notice_text, now, 1200U);
    }

    /* GLO is fine adjust while held; a tap with no knob turned opens the global
     * menu. HOME goes back to the panel. */
    if (pressed & BUTTON(GLO)) glo_used = 0;
    if (c.buttons & BUTTON(GLO)) {
        int moved = c.encoders[ENC_E1] || c.encoders[ENC_MAIN] || (c.buttons & BUTTON(HOME));
        for (unsigned i = 0; i < 4; ++i) moved |= c.encoders[ENC_K1 + i] != 0;
        if (moved) glo_used = 1;
    }
    if ((previous_glo & ~c.buttons & BUTTON(GLO)) && !glo_used) {
        if (view == VIEW_PANEL) {
            view = global_page;
            mark_all();
        }
    }
    if ((pressed & BUTTON(HOME)) && view != VIEW_PANEL) {
        global_page = view;
        view = VIEW_PANEL;
        mark_all();
    }
    previous_glo = c.buttons;
    const int in_debug = view != VIEW_PANEL;

    /* Pages: FX steps forward, E1 steps either way. */
    if (in_debug && ((pressed & BUTTON(FX)) || c.encoders[ENC_E1])) {
        view = view == VIEW_DEBUG ? VIEW_ABOUT : VIEW_DEBUG; /* two pages: either direction */
        mark_all();
    }
    if (!in_debug && (pressed & BUTTON(FX))) set_page((page + 1U) % PAGE_COUNT);
    if (!in_debug && c.encoders[ENC_E1]) {
        int step = c.encoders[ENC_E1] > 0 ? 1 : -1;
        set_page((unsigned)(((int)page + step + (int)PAGE_COUNT) % (int)PAGE_COUNT));
    }
    if (pressed & BUTTON(PLAY)) audrey_synth_set_half_time(!audrey_synth_half_time());
    if (pressed & (BUTTON(OCT_DOWN) | BUTTON(OCT_UP))) {
        int next = octave + !!(pressed & BUTTON(OCT_UP)) - !!(pressed & BUTTON(OCT_DOWN));
        octave = next < -3 ? -3 : (next > 0 ? 0 : next);
        if (lit_key >= 0) { fm1_led_set(KEY_LED_BASE + (unsigned)lit_key, 0); lit_key = -1; }
        mark_footer();
    }

    /* Knobs: MAIN is always feedback; K1-K4 follow the page. */
    const int fine = (c.buttons & BUTTON(GLO)) != 0;
    const int reset = (c.buttons & BUTTON(HOME)) != 0;
    turn(AUDREY_FEEDBACK_GAIN, c.encoders[ENC_MAIN], fine, reset);
    for (unsigned i = 0; i < 4 && !in_debug; ++i) turn(pages[page].slots[i].param, c.encoders[ENC_K1 + i], fine, reset);

    /* Keys: newest pressed key sets the string pitch. */
    if (keys_down)
        for (unsigned k = KEY_COUNT; k-- > 0;)
            if (keys_down & (1U << k)) { set_pitch_from_key(k); break; }

    /* Audio load: time inside audrey_render per block, from audrey_synth's
     * profiler (the stock peak_ticks never resets, so it can only climb). */
    if (now - stats_at >= 500U) {
        stats_at = now;
        struct fm1_audio_stats st;
        fm1_audio_stats_read(&st);
        struct audrey_load ld;
        audrey_synth_load_read(&ld);
        const uint32_t block_ticks = fm1_device_clock() / 1000U * FM1_BLOCK_FRAMES / 44U;
        const uint32_t unit = block_ticks / 100U + 1U;
        const unsigned avg = (unsigned)(ld.avg_total / unit), peak = (unsigned)(ld.pk_total / unit);
        const unsigned before = dbg.check;
        if (hold_windows == 0 || peak >= cpu_peak) {
            cpu_peak = peak;
            dbg.pk_params = (unsigned)(ld.pk_params / unit);
            dbg.pk_engine = (unsigned)(ld.pk_engine / unit);
            dbg.pk_limit = (unsigned)(ld.pk_limit / unit);
            hold_windows = 8;
        } else {
            --hold_windows;
        }
        const unsigned eng = (unsigned)(ld.avg_engine / unit);
        dbg.sdk_peak = (unsigned)(st.peak_ticks / unit);
        dbg.reverb = (unsigned)(ld.avg_reverb / unit);
        dbg.echo = (unsigned)(ld.avg_echo / unit);
        dbg.rest = eng > dbg.reverb + dbg.echo ? eng - dbg.reverb - dbg.echo : 0;
        dbg.params = (unsigned)(ld.avg_params / unit);
        dbg.limit = (unsigned)(ld.avg_limit / unit);
        dbg.handlers = ld.handler_calls;
        dbg.check = avg * 3U + cpu_peak * 5U + dbg.reverb * 7U + dbg.echo * 11U + dbg.rest * 13U +
                    dbg.params * 17U + dbg.limit * 19U + dbg.pk_params * 23U + dbg.pk_engine * 29U +
                    dbg.pk_limit * 31U + dbg.sdk_peak * 37U + dbg.handlers * 41U;
        if (!stats_seen) { stats_seen = 1; xrun_base = st.overruns; } /* ignore start-up */
        const uint32_t x = st.overruns - xrun_base;
        if (x != xruns) show_notice("AUDIO OVERLOAD", now, 2500U);
        if (dbg.check != before || avg != cpu_avg || x != xruns) {
            cpu_avg = avg;
            xruns = x;
            mark_footer();
            if (view == VIEW_DEBUG) mark(FOCUS_Y0, FOOTER_LINE - FOCUS_Y0);
        }
    }
    if (notice && (int32_t)(now - notice_until) >= 0) {
        notice = NULL;
        mark_footer();
    }

    refresh_values();
    update_leds();
    flush_one_band();
}

/* Other FM1 Open screen hooks. Audrey has no sequencer, so transport and
 * tap-tempo requests are ignored. */
void groove_screen_tap(uint32_t now) { (void)now; }
void groove_screen_mmc(unsigned command) { (void)command; }
