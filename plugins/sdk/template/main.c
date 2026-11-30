/* @NAME@: a ClawPal plugin (docs/FIRST-PLUGIN.md).
 *
 * The page fills the screen above the display's footer. Read the screen's size and lay out for
 * it, and take colours from cp_color() so the app looks right in every look. */
#include <stdio.h>
#include <string.h>
#include "clawpal_plugin.h"

static struct {
    lv_obj_t *page, *greeting, *count, *button, *button_label;
    uint32_t taps;
} app_state;

/* The "greeting" setting from plugin.json: the PC app's Plugins page changes it, and the display
 * keeps it in this plugin's storage as text. */
static void show_greeting(void)
{
    char text[25] = "";
    int n = cp_store_get("greeting", text, sizeof(text) - 1);
    text[n > 0 ? n : 0] = 0;
    cp_set_text(app_state.greeting, text);
}

static void show_count(void)
{
    char text[48];
    snprintf(text, sizeof(text), cp_str("taps"), (unsigned long)app_state.taps);
    cp_set_text(app_state.count, text);
}

static void tapped(lv_event_t *event)
{
    (void)event;
    ++app_state.taps;
    show_count();
}

static void paint(void)
{
    lv_obj_set_style_text_color(app_state.greeting, lv_color_hex(cp_color(CP_COLOR_TEXT)), 0);
    lv_obj_set_style_text_color(app_state.count, lv_color_hex(cp_color(CP_COLOR_MUTED)), 0);
}

static void create(lv_obj_t *page)
{
    app_state.page = page;
    const int w = cp_screen_width(), h = cp_page_height();
    const bool small = h < 300;
    const int margin = small ? 12 : 24, button_h = small ? 40 : 56;
    app_state.greeting = cp_text(page, "", margin, margin, w - 2 * margin, cp_font(small ? 24 : 48), cp_color(CP_COLOR_TEXT));
    cp_theme_heading(app_state.greeting);
    app_state.count = cp_text(page, "", margin, h / 2 - 10, w - 2 * margin, cp_font(small ? 16 : 20), cp_color(CP_COLOR_MUTED));
    app_state.button = cp_button(page, cp_str("button"), margin, h - margin - button_h, small ? 120 : 180, button_h, &app_state.button_label);
    lv_obj_add_event_cb(app_state.button, tapped, LV_EVENT_CLICKED, NULL);
    show_greeting();
    show_count();
    paint();
}

/* The look, the language or a setting changed. */
static void theme(void)
{
    paint();
    show_greeting();
    show_count();
    cp_set_text(app_state.button_label, cp_str("button"));
}

static const char *status(char *buffer, size_t size, bool home)
{
    (void)home;
    snprintf(buffer, size, cp_str("taps"), (unsigned long)app_state.taps);
    return buffer;
}

static cp_app_t app = {.create = create, .theme = theme, .status = status};
CLAWPAL_PLUGIN(app)
