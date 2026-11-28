#pragma once
/* Small widgets the shell and the app pages share, so every page is built from the same parts. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "lvgl.h"

static inline lv_color_t kit_color(uint32_t value) { return lv_color_hex(value); }
/* A plain, unclickable, unscrollable box. */
lv_obj_t *kit_box(lv_obj_t *parent, int x, int y, int w, int h);
/* One line of text that ends in dots when it does not fit. */
lv_obj_t *kit_text(lv_obj_t *parent, const char *value, int x, int y, int width, const lv_font_t *font, uint32_t ink);
/* A hairline; square looks separate with space instead and draw nothing. */
void kit_rule(lv_obj_t *parent, int x, int y, int w, int h);
void kit_visible(lv_obj_t *obj, bool show);
void kit_set_label(lv_obj_t *label, const char *value);
void kit_countdown_text(char *buffer, size_t size, uint32_t seconds);
lv_obj_t *kit_surface_card(lv_obj_t *parent, int radius);
lv_obj_t *kit_progress_bar(lv_obj_t *parent, int x, int y, int width);
lv_obj_t *kit_action_button(lv_obj_t *parent, const char *label, int x, int y, int width, int height, lv_obj_t **caption);
void kit_button_enabled(lv_obj_t *button, bool enabled);

/* Compact layouts (the 480 x 480 and 320 x 240 screens). */
void kit_place(lv_obj_t *o, int x, int y, int w, int h);
void kit_small_text(lv_obj_t *o, int x, int y, int w, int h, const lv_font_t *font);
void kit_scrollable(lv_obj_t *o);
/* Fits every label to the screen's width and drops hairlines. */
void kit_fit_labels(lv_obj_t *parent, int width);
/* An invisible mark where a scrolled view begins. */
lv_obj_t *kit_view_start(lv_obj_t *page, int y);
/* Scrolling settles on the given children only, one view per swipe. */
void kit_snap_views(lv_obj_t *page, lv_obj_t *const *stops, unsigned count);

/* ---- Full-screen prompts: the approval request and the apps' alerts share this shape ---- */
#define KIT_PROMPT_ROWS 3
typedef struct {
    lv_obj_t *page, *scene, *logo, *eyebrow, *title, *body, *details;
    lv_obj_t *names[KIT_PROMPT_ROWS], *values[KIT_PROMPT_ROWS];
    lv_obj_t *track, *countdown, *secondary, *secondary_label, *primary, *primary_label;
    unsigned rows;
} kit_prompt_t;
/* The picture in a tile, an eyebrow, a title and a body; a details card above a quiet secondary
 * and a filled primary button. Secondary passes NULL to `clicked`, primary 1. Starts hidden. */
void kit_prompt_create(kit_prompt_t *view, lv_obj_t *screen, lv_event_cb_t clicked);
void kit_prompt_row(kit_prompt_t *view, const char *name, const char *value);
void kit_prompt_layout(kit_prompt_t *view, bool countdown);
void kit_prompt_primary(lv_obj_t *button, lv_obj_t *label, uint32_t ink);

/* Wall-clock seconds, or 0 until SNTP has set a plausible date. */
#include <time.h>
int64_t kit_wall_clock(void);
/* "14:05", or "2:05 PM" with the 12-hour clock. */
void kit_hour_text(char *buffer, size_t size, const struct tm *local);
