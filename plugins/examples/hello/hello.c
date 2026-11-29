/* Hello: the example ClawPal plugin (docs/PLUGINS.md).
 *
 * A word in pixel letters that rides a wave, a counter the display remembers, and one line
 * fetched over the display's own Wi-Fi. It reads the screen size and the look, so the same
 * build fits every board and all four looks. Its two settings (plugin.json) show on the PC app's
 * Plugins page; the display keeps their values in the plugin's storage. */
#include <stdio.h>
#include <string.h>
#include "clawpal_plugin.h"

#define WORD "HELLO"
#define LETTERS 5
#define ZEN_URL "https://api.github.com/zen"

/* 5 x 7 pixel letters, one byte per row, high bit on the left. */
static const uint8_t glyphs[][7] = {
    {0x11, 0x11, 0x11, 0x1f, 0x11, 0x11, 0x11}, /* H */
    {0x1f, 0x10, 0x10, 0x1e, 0x10, 0x10, 0x1f}, /* E */
    {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1f}, /* L */
    {0x0e, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0e}, /* O */
};
static const uint8_t word_glyph[LETTERS] = {0, 1, 2, 2, 3};

static struct {
    lv_obj_t *page, *letters[LETTERS], *pixels[LETTERS][35];
    lv_obj_t *card, *count, *count_caption, *tap, *tap_label;
    lv_obj_t *line_card, *line, *line_caption, *fetch, *fetch_label;
    lv_timer_t *wave;
    unsigned phase;
    uint32_t taps;
    int lift;          /* how far the letters rise and fall: the "wave" setting */
    bool fetch_on_open; /* the "fetch_on_open" setting */
    bool fetching;
    char zen[160];
} hello;

static void paint(void)
{
    uint32_t accent = cp_color(CP_COLOR_ACCENT), text = cp_color(CP_COLOR_TEXT), muted = cp_color(CP_COLOR_MUTED);
    for (int l = 0; l < LETTERS; ++l)
        for (int p = 0; p < 35; ++p)
            if (hello.pixels[l][p]) lv_obj_set_style_bg_color(hello.pixels[l][p], lv_color_hex(l == 0 ? accent : text), 0);
    lv_obj_set_style_text_color(hello.count, lv_color_hex(text), 0);
    lv_obj_set_style_text_color(hello.count_caption, lv_color_hex(muted), 0);
    lv_obj_set_style_text_color(hello.line, lv_color_hex(text), 0);
    lv_obj_set_style_text_color(hello.line_caption, lv_color_hex(muted), 0);
    lv_obj_set_style_radius(hello.card, cp_round(14), 0);
    lv_obj_set_style_radius(hello.line_card, cp_round(14), 0);
}

/* Settings are text in the plugin's storage; the display wrote each one's default at install. */
static void read_settings(void)
{
    char value[16] = "";
    int n = cp_store_get("wave", value, sizeof(value) - 1);
    value[n > 0 ? n : 0] = 0;
    hello.lift = !strcmp(value, "still") ? 0 : !strcmp(value, "lively") ? 9 : 6;
    /* Small screens have only a few pixels above the word. */
    if (cp_page_height() < 300 && hello.lift > 7) hello.lift = 7;
    n = cp_store_get("fetch_on_open", value, sizeof(value) - 1);
    hello.fetch_on_open = n != 1 || value[0] != '0';
    if (!hello.lift)
        for (int l = 0; l < LETTERS; ++l) if (hello.letters[l]) lv_obj_set_style_translate_y(hello.letters[l], 0, 0);
}

static void show_count(void)
{
    char text[24];
    snprintf(text, sizeof(text), "%lu", (unsigned long)hello.taps);
    cp_set_text(hello.count, text);
}

static void tapped(lv_event_t *event)
{
    (void)event;
    ++hello.taps;
    cp_store_set("taps", &hello.taps, sizeof(hello.taps));
    show_count();
}

static void fetched(int status, const char *body, size_t length, void *user)
{
    (void)user;
    hello.fetching = false;
    cp_button_enabled(hello.fetch, true);
    if (status == 200 && length) {
        /* One short line of text; keep the first line only. */
        size_t n = length < sizeof(hello.zen) - 1 ? length : sizeof(hello.zen) - 1;
        memcpy(hello.zen, body, n);
        hello.zen[n] = 0;
        char *newline = strchr(hello.zen, '\n');
        if (newline) *newline = 0;
        cp_set_text(hello.line, hello.zen);
        cp_log("fetched %u bytes", (unsigned)length);
    } else {
        cp_set_text(hello.line, cp_str(status == CP_HTTP_OFFLINE ? "offline" : "failed"));
        cp_log("fetch failed: %d", status);
    }
}

static void fetch(void)
{
    if (hello.fetching) return;
    int started = cp_http_get(ZEN_URL, 512, fetched, NULL);
    if (started < 0) { fetched(started, "", 0, NULL); return; }
    hello.fetching = true;
    cp_button_enabled(hello.fetch, false);
    cp_set_text(hello.line, cp_str("fetching"));
}

static void fetch_clicked(lv_event_t *event) { (void)event; fetch(); }

static void wave(lv_timer_t *timer)
{
    (void)timer;
    ++hello.phase;
    /* Each letter rises and falls a few pixels, a quarter of a turn behind the one before. */
    for (int l = 0; l < LETTERS; ++l) {
        int angle = (int)((hello.phase * 12 + (unsigned)l * 45) % 360);
        int lift = lv_trigo_sin((int16_t)angle) * hello.lift / LV_TRIGO_SIN_MAX;
        lv_obj_set_style_translate_y(hello.letters[l], (lv_coord_t)lift, 0);
    }
}

static void create(lv_obj_t *page)
{
    hello.page = page;
    read_settings();
    const int w = cp_screen_width(), h = cp_page_height();
    const bool wide = w >= 800, small = h < 300;
    const int margin = wide ? 32 : small ? 10 : 20;
    /* The word fills the width it is given, in whole pixels. */
    const int word_w = wide ? 400 : w - 2 * margin;
    int cell = word_w / (LETTERS * 6);
    if (cell > (small ? 7 : 12)) cell = small ? 7 : 12;
    const int letter_w = cell * 6, word_x = wide ? margin : (w - letter_w * LETTERS + cell) / 2;
    const int word_y = wide ? 40 : small ? 8 : 24;
    for (int l = 0; l < LETTERS; ++l) {
        lv_obj_t *letter = cp_box(page, word_x + l * letter_w, word_y, cell * 5, cell * 7);
        hello.letters[l] = letter;
        const uint8_t *rows = glyphs[word_glyph[l]];
        for (int y = 0; y < 7; ++y)
            for (int x = 0; x < 5; ++x) {
                if (!(rows[y] & (0x10 >> x))) continue;
                lv_obj_t *px = cp_box(letter, x * cell, y * cell, cell - (cell > 4 ? 1 : 0), cell - (cell > 4 ? 1 : 0));
                lv_obj_set_style_bg_opa(px, LV_OPA_COVER, 0);
                hello.pixels[l][y * 5 + x] = px;
            }
    }
    const lv_font_t *big = cp_font(small ? 32 : 48), *body = cp_font(small ? 14 : wide ? 20 : 16), *caption = cp_font(small ? 14 : 16);
    /* Wide: the counter beside the word and the line below. Square and small: stacked. */
    const int card_y = wide ? 40 : word_y + cell * 7 + (small ? 10 : 24);
    const int card_x = wide ? 470 : margin, card_w = wide ? w - 470 - margin : w - 2 * margin;
    const int card_h = wide ? 150 : small ? 64 : 120;
    hello.card = cp_card(page, 14);
    lv_obj_set_pos(hello.card, card_x, card_y);
    lv_obj_set_size(hello.card, card_w, card_h);
    const int pad = small ? 8 : 16;
    const int button_w = small ? 96 : 130, button_h = small ? 40 : 52;
    hello.count = cp_text(hello.card, "0", pad, small ? 4 : pad, card_w - button_w - 3 * pad, big, cp_color(CP_COLOR_TEXT));
    hello.count_caption = cp_text(hello.card, cp_str("taps"), pad, small ? 4 + lv_font_get_line_height(big) - 4 : pad + lv_font_get_line_height(big),
                                  card_w - button_w - 3 * pad, caption, cp_color(CP_COLOR_MUTED));
    if (small) cp_visible(hello.count_caption, false);
    hello.tap = cp_button(hello.card, cp_str("tap"), card_w - button_w - pad, (card_h - button_h) / 2, button_w, button_h, &hello.tap_label);
    lv_obj_add_event_cb(hello.tap, tapped, LV_EVENT_CLICKED, NULL);

    const int line_y = wide ? 220 : card_y + card_h + (small ? 8 : 16);
    const int line_h = h - line_y - (small ? 6 : margin);
    hello.line_card = cp_card(page, 14);
    lv_obj_set_pos(hello.line_card, margin, line_y);
    lv_obj_set_size(hello.line_card, w - 2 * margin, line_h);
    const int text_w = w - 2 * margin - button_w - 3 * pad;
    hello.line_caption = cp_text(hello.line_card, cp_str("from_github"), pad, pad / 2 + 2, text_w, caption, cp_color(CP_COLOR_MUTED));
    if (small) cp_visible(hello.line_caption, false);
    hello.line = cp_text(hello.line_card, cp_str("press_fetch"), pad, small ? 6 : pad / 2 + 2 + lv_font_get_line_height(caption) + 4, text_w, body,
                         cp_color(CP_COLOR_TEXT));
    lv_label_set_long_mode(hello.line, LV_LABEL_LONG_WRAP);
    lv_obj_set_height(hello.line, line_h - (small ? 12 : lv_font_get_line_height(caption) + pad + 8));
    hello.fetch = cp_button(hello.line_card, cp_str("fetch"), w - 2 * margin - button_w - pad, (line_h - button_h) / 2, button_w, button_h,
                            &hello.fetch_label);
    lv_obj_add_event_cb(hello.fetch, fetch_clicked, LV_EVENT_CLICKED, NULL);

    uint32_t taps = 0;
    if (cp_store_get("taps", &taps, sizeof(taps)) == (int)sizeof(taps)) hello.taps = taps;
    show_count();
    cp_theme_numerals(hello.count);
    paint();
    hello.wave = lv_timer_create(wave, 60, NULL);
    /* One line straight away when there is Wi-Fi (unless the setting says not to); Fetch gets
     * another. */
    if (hello.fetch_on_open && cp_wifi_connected()) fetch();
}

static void show(bool shown)
{
    /* The wave runs only while someone can see it. */
    if (!hello.wave) return;
    if (shown) lv_timer_resume(hello.wave); else lv_timer_pause(hello.wave);
}

/* The look, the language or a setting changed. */
static void theme(void)
{
    read_settings();
    paint();
    cp_set_text(hello.count_caption, cp_str("taps"));
    cp_set_text(hello.tap_label, cp_str("tap"));
    cp_set_text(hello.fetch_label, cp_str("fetch"));
    cp_set_text(hello.line_caption, cp_str("from_github"));
}

static const char *status(char *buffer, size_t size, bool home)
{
    (void)home;
    snprintf(buffer, size, cp_str("status_taps"), (unsigned long)hello.taps);
    return buffer;
}

static void destroy(void) { hello.wave = NULL; hello.page = NULL; }

static cp_app_t app = {
    .create = create, .show = show, .theme = theme, .status = status, .destroy = destroy,
};
CLAWPAL_PLUGIN(app)
