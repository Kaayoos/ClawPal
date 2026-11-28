/* Static labels stay bound to their text so a language change retranslates them. */
#define BUDDY_LANGUAGE_LVGL
/* Small widgets the shell and the app pages share. Moved unchanged from buddy_ui.c and its compact
 * layout, so every page that uses them draws exactly as before. */
#include "buddy_ui_kit.h"
#include "buddy_theme.h"
#include "buddy_language_fonts.h"

#include "buddy_language.h"
#include "buddy_ui_motion.h"
#include "buddy_alert_scene.h"
#include "board.h"
#include "buddy_app.h"
#include <time.h>
#include <stdio.h>
#include <string.h>

#define C_BG       BUDDY_COLOR_BG
#define C_PRESSED  BUDDY_COLOR_PRESSED
#define C_TEXT     BUDDY_COLOR_TEXT
#define C_MUTED    BUDDY_COLOR_MUTED
#define C_RULE     BUDDY_COLOR_RULE
#define C_ACCENT   BUDDY_COLOR_ACCENT

lv_obj_t *kit_box(lv_obj_t *parent, int x, int y, int w, int h)
{
    lv_obj_t *obj = lv_obj_create(parent);
    lv_obj_remove_style_all(obj);
    lv_obj_set_pos(obj, x, y);
    lv_obj_set_size(obj, w, h);
    lv_obj_clear_flag(obj, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return obj;
}

lv_obj_t *kit_text(lv_obj_t *parent, const char *value, int x, int y,
                      int width, const lv_font_t *font, uint32_t ink)
{
    lv_obj_t *obj = lv_label_create(parent);
    lv_obj_set_pos(obj, x, y);
    lv_obj_set_width(obj, width);
    lv_obj_set_style_text_font(obj, font, 0);
    lv_obj_set_style_text_color(obj, kit_color(ink), 0);
    lv_obj_set_style_text_line_space(obj, 5, 0);
    lv_label_set_long_mode(obj, LV_LABEL_LONG_DOT);
    lv_label_set_text(obj, value);
    lv_obj_clear_flag(obj, LV_OBJ_FLAG_CLICKABLE);
    return obj;
}

void kit_rule(lv_obj_t *parent, int x, int y, int w, int h)
{
    /* Square looks separate with space and solid surfaces, never hairlines. */
    if (buddy_theme.square) return;
    lv_obj_t *obj = kit_box(parent, x, y, w, h);
    lv_obj_set_style_bg_color(obj, kit_color(C_RULE), 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
}

void kit_visible(lv_obj_t *obj, bool show)
{
    if (show) lv_obj_clear_flag(obj, LV_OBJ_FLAG_HIDDEN);
    else {
        if (!lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) buddy_ui_motion_cancel(obj);
        lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    }
}

void kit_set_label(lv_obj_t *label, const char *value)
{
    if (label && strcmp(lv_label_get_text(label), value) != 0) lv_label_set_text(label, value);
}

void kit_countdown_text(char *buffer, size_t size, uint32_t seconds)
{
    if (seconds >= 3600U)
        snprintf(buffer, size, "%02lu:%02lu:%02lu", (unsigned long)(seconds / 3600U),
                 (unsigned long)(seconds / 60U % 60U), (unsigned long)(seconds % 60U));
    else snprintf(buffer, size, "%02lu:%02lu", (unsigned long)(seconds / 60U),
                  (unsigned long)(seconds % 60U));
}

lv_obj_t *kit_surface_card(lv_obj_t *parent, int radius)
{
    lv_obj_t *card = kit_box(parent, 0, 0, 10, 10);
    lv_obj_set_style_bg_color(card, kit_color(BUDDY_COLOR_SURFACE), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(card, buddy_theme_round(radius), 0);
    /* Outlined themes draw the same card as a hairline on the page. */
    if (buddy_theme.outlined_cards) {
        lv_obj_set_style_bg_opa(card, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(card, 1, 0);
        lv_obj_set_style_border_color(card, kit_color(C_RULE), 0);
    }
    return card;
}

lv_obj_t *kit_progress_bar(lv_obj_t *parent, int x, int y, int width)
{
    lv_obj_t *bar = lv_bar_create(parent);
    lv_obj_remove_style_all(bar);
    lv_obj_set_pos(bar, x, y);
    lv_obj_set_size(bar, width, buddy_theme.track_h);
    lv_bar_set_range(bar, 0, 1000);
    lv_obj_set_style_bg_color(bar, kit_color(C_RULE), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(bar, kit_color(C_ACCENT), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_clear_flag(bar, LV_OBJ_FLAG_CLICKABLE);
    return bar;
}

lv_obj_t *kit_action_button(lv_obj_t *parent, const char *label, int x, int y,
                               int width, int height, lv_obj_t **caption)
{
    lv_obj_t *button = kit_box(parent, x, y, width, height);
    lv_obj_add_flag(button, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(button, kit_color(C_PRESSED), 0);
    lv_obj_set_style_bg_opa(button, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(button, kit_color(C_RULE), LV_STATE_PRESSED);
    lv_obj_set_style_radius(button, buddy_theme_round(8), 0);
    lv_obj_t *text_obj = kit_text(button, label, 8, 0, width - 16, &buddy_language_font_20, C_TEXT);
    lv_obj_set_style_text_align(text_obj, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(text_obj, LV_ALIGN_CENTER, 0, 0);
    if (caption) *caption = text_obj;
    return button;
}

void kit_button_enabled(lv_obj_t *button, bool enabled)
{
    if (enabled) lv_obj_clear_state(button, LV_STATE_DISABLED);
    else lv_obj_add_state(button, LV_STATE_DISABLED);
    lv_obj_set_style_opa(button, enabled ? LV_OPA_COVER : LV_OPA_40, 0);
}

/* Sizes for the three screen classes: 800 x 480, 480 x 480 and 320 x 240. `tile` is the side of
 * the pixel picture beside the text: 48 cells of five pixels on the wide screen. The square one
 * runs the text across the page and sets the picture on a `stage` in the space left under it;
 * the smallest screen has no room for it and lets the body give way to the details. */
typedef struct {
    int margin, tile, scale, gap, button_h, row_h, name_w;
    const lv_font_t *eyebrow, *title, *body, *detail, *button;
    bool stage;
} prompt_metrics_t;

static prompt_metrics_t prompt_metrics(void)
{
    prompt_metrics_t m;
    if (BOARD_DISPLAY_WIDTH >= 800)
        m = (prompt_metrics_t){ 32, 0, 5, 28, 64, 34, 160, &buddy_language_font_16, &buddy_language_font_32,
            &buddy_language_font_20, &buddy_language_font_20, &buddy_language_font_20 };
    else if (BOARD_DISPLAY_HEIGHT >= 400)
        m = (prompt_metrics_t){ 24, 0, 3, 20, 60, 30, 150, &buddy_language_font_16, &buddy_language_font_24,
            &buddy_language_font_16, &buddy_language_font_16, &buddy_language_font_20 };
    else m = (prompt_metrics_t){ 12, 0, 0, 10, 40, 22, 96, &buddy_language_font_14, &buddy_language_font_20,
        &buddy_language_font_14, &buddy_language_font_14, &buddy_language_font_16 };
    m.stage = BOARD_DISPLAY_WIDTH < 800 && BOARD_DISPLAY_HEIGHT >= 400;
    m.tile = m.stage ? 0 : BUDDY_ALERT_SCENE_CELLS * m.scale;
    return m;
}

#define PROMPT_LOGO 32

void kit_prompt_primary(lv_obj_t *button, lv_obj_t *label, uint32_t ink)
{
    lv_obj_set_style_bg_color(button, kit_color(ink), 0);
    lv_obj_set_style_bg_color(button, lv_color_darken(kit_color(ink), LV_OPA_30), LV_STATE_PRESSED);
    lv_obj_set_style_text_color(label, kit_color(C_BG), 0);
}

/* The crab in a tile, an eyebrow, a title and a body; a details card above a quiet
 * secondary and a filled primary button. Secondary passes NULL to `clicked`, primary 1. */
void kit_prompt_create(kit_prompt_t *view, lv_obj_t *screen, lv_event_cb_t clicked)
{
    const prompt_metrics_t m = prompt_metrics();
    const int width = BOARD_DISPLAY_WIDTH, height = BOARD_DISPLAY_HEIGHT;
    view->page = kit_box(screen, 0, 0, width, height);
    /* Clickable so presses never reach the app underneath. */
    lv_obj_add_flag(view->page, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(view->page, kit_color(C_BG), 0);
    lv_obj_set_style_bg_opa(view->page, LV_OPA_COVER, 0);
    /* The pixel picture stands on the page itself. The wide screen gives it a column of its own,
     * centred above the buttons, with the details under the text beside it; the square one sets
     * it at the top left and runs the details across the page. */
    const int button_y = height - m.margin - m.button_h;
    const bool side = width >= 800 && m.tile;
    if (m.tile || m.stage) {
        view->scene = buddy_alert_scene_create(view->page, m.scale);
        lv_obj_set_pos(view->scene, m.margin, side ? m.margin + (button_y - 14 - m.margin - m.tile) / 2 : m.margin);
    }
    int x = m.tile ? m.margin + m.tile + m.gap : m.margin, column = width - x - m.margin;
    const int card_x = side ? x : m.margin, card_w = side ? column : width - m.margin * 2;
    view->logo = lv_img_create(view->page);
    lv_img_set_zoom(view->logo, 256 * PROMPT_LOGO / 56);
    lv_obj_clear_flag(view->logo, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(view->logo, LV_OBJ_FLAG_HIDDEN);
    view->eyebrow = kit_text(view->page, "", x, m.margin, column, m.eyebrow, C_ACCENT);
    view->title = kit_text(view->page, "", x, m.margin, column, m.title, C_TEXT);
    lv_label_set_long_mode(view->title, LV_LABEL_LONG_WRAP);
    view->body = kit_text(view->page, "", x, m.margin, column, m.body, C_MUTED);
    view->details = kit_surface_card(view->page, 14);
    lv_obj_set_pos(view->details, card_x, 0);
    lv_obj_set_width(view->details, card_w);
    for (unsigned i = 0; i < KIT_PROMPT_ROWS; ++i) {
        view->names[i] = kit_text(view->details, "", 16, 0, m.name_w - 16, m.detail, C_MUTED);
        view->values[i] = kit_text(view->details, "", m.name_w, 0, card_w - m.name_w - 16, m.detail, C_TEXT);
        lv_obj_set_style_text_align(view->values[i], LV_TEXT_ALIGN_RIGHT, 0);
    }
    /* Time left to answer, shrinking towards the automatic denial. */
    view->track = kit_box(view->page, card_x, 0, card_w, 4);
    lv_obj_set_style_bg_color(view->track, kit_color(C_RULE), 0);
    lv_obj_set_style_bg_opa(view->track, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(view->track, buddy_theme_round(2), 0);
    view->countdown = kit_box(view->track, 0, 0, card_w, 4);
    lv_obj_set_style_bg_color(view->countdown, kit_color(C_ACCENT), 0);
    lv_obj_set_style_bg_opa(view->countdown, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(view->countdown, buddy_theme_round(2), 0);
    /* The quiet choice sits where a stray tap is most likely; the primary one needs a deliberate press. */
    const int button_w = (width - m.margin * 2 - 16) / 2;
    view->secondary = kit_action_button(view->page, "", m.margin, button_y, button_w, m.button_h, &view->secondary_label);
    view->primary = kit_action_button(view->page, "", m.margin + button_w + 16, button_y, button_w, m.button_h, &view->primary_label);
    lv_obj_set_style_radius(view->secondary, buddy_theme_round(12), 0);
    lv_obj_set_style_radius(view->primary, buddy_theme_round(12), 0);
    lv_obj_set_style_text_font(view->secondary_label, m.button, 0);
    lv_obj_set_style_text_font(view->primary_label, m.button, 0);
    lv_obj_add_event_cb(view->secondary, clicked, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(view->primary, clicked, LV_EVENT_CLICKED, (void *)1);
    lv_obj_add_flag(view->page, LV_OBJ_FLAG_HIDDEN);
    buddy_theme_type(view->page);
}

void kit_prompt_row(kit_prompt_t *view, const char *name, const char *value)
{
    if (view->rows >= KIT_PROMPT_ROWS || !value || !value[0]) return;
    lv_label_set_text(view->names[view->rows], name);
    lv_label_set_text(view->values[view->rows], value);
    ++view->rows;
}

/* Stacks the text column after its contents are set; details and the countdown sit just
 * above the buttons, and the body shortens (or hides) to fit between them. */
void kit_prompt_layout(kit_prompt_t *view, bool countdown)
{
    const prompt_metrics_t m = prompt_metrics();
    const int height = BOARD_DISPLAY_HEIGHT;
    const int x = m.tile ? m.margin + m.tile + m.gap : m.margin;
    const int button_y = height - m.margin - m.button_h;
    const bool logo = !lv_obj_has_flag(view->logo, LV_OBJ_FLAG_HIDDEN);
    /* The body's full height, measured as the label wraps it before it may shorten it with dots. */
    lv_label_set_long_mode(view->body, LV_LABEL_LONG_WRAP);
    lv_obj_set_height(view->body, LV_SIZE_CONTENT);
    lv_obj_update_layout(view->page);
    const int body_natural = lv_obj_get_height(view->body);
    const int eyebrow_line = lv_font_get_line_height(m.eyebrow), head = logo ? LV_MAX(PROMPT_LOGO, eyebrow_line) : eyebrow_line;
    lv_obj_set_pos(view->logo, x + PROMPT_LOGO / 2 - 28, m.margin + head / 2 - 28);
    lv_obj_set_pos(view->eyebrow, x + (logo ? PROMPT_LOGO + 10 : 0), m.margin + (head - eyebrow_line) / 2);
    lv_obj_set_width(view->eyebrow, BOARD_DISPLAY_WIDTH - m.margin - lv_obj_get_x(view->eyebrow));
    lv_obj_set_y(view->title, m.margin + head + 8);
    lv_obj_update_layout(view->page);
    const int body_y = lv_obj_get_y(view->title) + lv_obj_get_height(view->title) + 8;
    for (unsigned i = 0; i < KIT_PROMPT_ROWS; ++i) {
        kit_visible(view->names[i], i < view->rows);
        kit_visible(view->values[i], i < view->rows);
        lv_obj_set_y(view->names[i], 12 + (int)i * m.row_h);
        lv_obj_set_y(view->values[i], 12 + (int)i * m.row_h);
    }
    const int details_h = view->rows ? (int)view->rows * m.row_h + 24 - (m.row_h - lv_font_get_line_height(m.detail)) : 0;
    const int track_y = button_y - 14;
    const int details_y = (countdown ? track_y - 12 : button_y - 14) - details_h;
    kit_visible(view->details, view->rows > 0);
    lv_obj_set_y(view->details, details_y);
    lv_obj_set_height(view->details, details_h);
    kit_visible(view->track, countdown);
    lv_obj_set_y(view->track, track_y);
    const int body_bottom = (view->rows ? details_y : track_y) - 12;
    const int line = lv_font_get_line_height(m.body);
    const bool body = lv_label_get_text(view->body)[0] && body_bottom - body_y >= line;
    kit_visible(view->body, body);
    lv_obj_set_y(view->body, body_y);
    lv_label_set_long_mode(view->body, LV_LABEL_LONG_DOT);
    lv_obj_set_height(view->body, body ? (body_bottom - body_y) / (line + 5) * (line + 5) : 0);
    if (!m.stage || !view->scene) return;
    /* The stage is what the text leaves free above the details: the picture takes three-pixel
     * cells when they fit, two when they don't, and steps aside when neither does. */
    int text_bottom = body_y - 8;
    if (body) {
        int natural = body_natural + 5, room = (body_bottom - body_y) / (line + 5) * (line + 5);
        if (natural > room) natural = room;
        lv_obj_set_height(view->body, natural);
        text_bottom = body_y + natural;
    }
    const int stage_top = text_bottom + 12, stage_h = body_bottom - stage_top;
    const int scale = stage_h >= BUDDY_ALERT_SCENE_CELLS * 3 ? 3 : stage_h >= BUDDY_ALERT_SCENE_CELLS * 2 ? 2 : 0;
    kit_visible(view->scene, scale > 0);
    if (!scale) return;
    const int side = BUDDY_ALERT_SCENE_CELLS * scale;
    buddy_alert_scene_set_scale(view->scene, scale);
    lv_obj_set_pos(view->scene, (BOARD_DISPLAY_WIDTH - side) / 2, stage_top + (stage_h - side) / 2);
}

/* ---- Compact layouts ---- */
void kit_place(lv_obj_t *o,int x,int y,int w,int h)
{lv_obj_set_align(o,LV_ALIGN_TOP_LEFT);lv_obj_set_pos(o,x,y);lv_obj_set_size(o,w,h);}
void kit_small_text(lv_obj_t *o,int x,int y,int w,int h,const lv_font_t *font)
{kit_place(o,x,y,w,h);lv_obj_set_style_text_font(o,font,0);}
void kit_scrollable(lv_obj_t *o)
{lv_obj_add_flag(o,LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_CLICKABLE);lv_obj_set_scroll_dir(o,LV_DIR_VER);lv_obj_set_scrollbar_mode(o,LV_SCROLLBAR_MODE_AUTO);lv_obj_set_style_bg_color(o,kit_color(C_ACCENT),LV_PART_SCROLLBAR);lv_obj_set_style_width(o,3,LV_PART_SCROLLBAR);}
void kit_fit_labels(lv_obj_t *parent,int width)
{
    for(uint32_t i=0;i<lv_obj_get_child_cnt(parent);++i){lv_obj_t *o=lv_obj_get_child(parent,i);
        if(lv_obj_check_type(o,&lv_label_class)){int x=lv_obj_get_x(o);if(x>=width)x=12;lv_obj_set_x(o,x);lv_obj_set_width(o,LV_MAX(20,width-x-12));}
        else if(lv_obj_get_height(o)==1){kit_visible(o,false);}
    }
}
/* An invisible mark where a scrolled view begins. */
lv_obj_t *kit_view_start(lv_obj_t *page,int y)
{lv_obj_t *o=kit_box(page,0,y,2,2);lv_obj_clear_flag(o,LV_OBJ_FLAG_CLICKABLE);return o;}
/* Scrolling settles on the given children only, one view per swipe. */
void kit_snap_views(lv_obj_t *page,lv_obj_t *const *stops,unsigned count)
{
    for(uint32_t i=0;i<lv_obj_get_child_cnt(page);++i)lv_obj_clear_flag(lv_obj_get_child(page,i),LV_OBJ_FLAG_SNAPPABLE);
    for(unsigned i=0;i<count;++i)lv_obj_add_flag(stops[i],LV_OBJ_FLAG_SNAPPABLE);
    lv_obj_set_scroll_snap_y(page,LV_SCROLL_SNAP_START);lv_obj_add_flag(page,LV_OBJ_FLAG_SCROLL_ONE);
}
/* Wall-clock seconds, or 0 until SNTP has set a plausible date. */
int64_t kit_wall_clock(void)
{
    time_t now = time(NULL);
    return now >= 1700000000 ? (int64_t)now : 0;
}

void kit_hour_text(char *buffer, size_t size, const struct tm *local)
{
    char hour[24];
    strftime(hour, sizeof(hour), buddy_ui_env()->settings->use_24h ? "%H:%M" : "%I:%M", local);
    snprintf(buffer, size, "%s%s%s", hour, buddy_ui_env()->settings->use_24h ? "" : " ",
             buddy_ui_env()->settings->use_24h ? "" : BT(local->tm_hour < 12 ? BT_AM : BT_PM));
}

