/* Timer: a countdown for anything, with a ring that drains, steppers, presets and a pill in the
 * footer while another app is open. */
#include "buddy_app.h"
#include "buddy_ui_kit.h"
#include "buddy_theme.h"
#include "buddy_language_fonts.h"
#include "buddy_ui_motion.h"
#include "buddy_timer_app.h"
#include "board.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

#define C_BG       BUDDY_COLOR_BG
#define C_PRESSED  BUDDY_COLOR_PRESSED
#define C_TEXT     BUDDY_COLOR_TEXT
#define C_MUTED    BUDDY_COLOR_MUTED
#define C_RULE     BUDDY_COLOR_RULE
#define C_ACCENT   BUDDY_COLOR_ACCENT
#define C_WARNING  BUDDY_COLOR_WARNING

static struct {
    lv_obj_t *page, *heading, *mascot, *status, *time, *ring, *end;
    lv_obj_t *buttons[2], *button_labels[2], *adjust[6], *units[3], *captions[3];
    lv_obj_t *presets[4], *preset_labels[4];
    /* The footer pill while another app is open. */
    lv_obj_t *link, *link_title, *link_progress;
    uint32_t remaining_ms, tick, duration_s, last_seconds;
    uint32_t celebration_tick;
    bool running, started, completed, celebrating;
    bool primary_pause, link_shown;
} tm;

static const uint32_t timer_preset_minutes[4] = { 1U, 5U, 15U, 25U };

static uint32_t timer_duration_ms(void)
{
    return tm.duration_s * 1000U;
}

static void refresh_timer(void)
{
    if (!tm.page) return;
    uint32_t seconds = (tm.remaining_ms + 999U) / 1000U;
    char buffer[24];
    snprintf(buffer, sizeof(buffer), "%02lu:%02lu:%02lu", (unsigned long)(seconds / 3600U),
             (unsigned long)(seconds / 60U % 60U), (unsigned long)(seconds % 60U));
    lv_label_set_text(tm.time, buffer);
    tm.last_seconds = seconds;
    lv_label_set_text(tm.status, tm.running ? BT(BT_RUNNING) : tm.completed ? BT(BT_TIME_S_UP) :
        tm.started ? BT(BT_PAUSED) : tm.duration_s ? BT(BT_READY) : BT(BT_SET_A_DURATION));
    lv_obj_set_style_text_color(tm.status, kit_color(tm.completed ? C_WARNING : tm.running ? C_ACCENT : C_MUTED), 0);
    lv_label_set_text(tm.button_labels[0], tm.running ? BT(BT_PAUSE) :
        tm.completed ? BT(BT_START_AGAIN) : tm.started ? BT(BT_RESUME) : BT(BT_START));
    kit_button_enabled(tm.buttons[0], tm.duration_s > 0);
    /* The ring drains with the time left; a finished timer glows full in amber. */
    uint32_t duration = timer_duration_ms();
    uint32_t remaining = tm.remaining_ms < duration ? tm.remaining_ms : duration;
    lv_arc_set_value(tm.ring, tm.completed ? 1000 : duration ? (int16_t)((uint64_t)remaining * 1000U / duration) : 0);
    lv_obj_set_style_arc_color(tm.ring, tm.completed ? kit_color(C_WARNING) : tm.started ? kit_color(C_ACCENT) :
        lv_color_mix(kit_color(C_ACCENT), kit_color(C_BG), 110), LV_PART_INDICATOR);
    int64_t now = kit_wall_clock();
    if (tm.running && now) {
        time_t ends = (time_t)(now + (seconds ? seconds : 0));
        struct tm local;
        localtime_r(&ends, &local);
        char hour[40];
        kit_hour_text(hour, sizeof(hour), &local);
        snprintf(buffer, sizeof(buffer), BT(BT_ENDS_AT_S), hour);
        kit_set_label(tm.end, buffer);
    } else kit_set_label(tm.end, tm.completed ? BT(BT_TIME_S_UP) : "");
    lv_obj_set_style_text_color(tm.end, kit_color(tm.completed ? C_WARNING : C_MUTED), 0);
    const uint32_t units[] = { tm.duration_s / 3600U, tm.duration_s / 60U % 60U,
                               tm.duration_s % 60U };
    const uint32_t limits[] = { 23U, 59U, 59U };
    bool editable = !tm.started && !tm.running;
    for (unsigned i = 0; i < 3; ++i) {
        snprintf(buffer, sizeof(buffer), "%02lu", (unsigned long)units[i]);
        lv_label_set_text(tm.units[i], buffer);
        kit_button_enabled(tm.adjust[i * 2], editable && units[i] > 0);
        kit_button_enabled(tm.adjust[i * 2 + 1], editable && units[i] < limits[i]);
    }
    for (unsigned i = 0; i < 4; ++i) {
        bool selected = tm.duration_s == timer_preset_minutes[i] * 60U;
        kit_button_enabled(tm.presets[i], editable);
        /* Cased looks fill the chosen duration with orange, like a chosen card in the PC app. */
        lv_obj_set_style_bg_color(tm.presets[i], kit_color(selected ? (buddy_theme.cased ? C_ACCENT : C_RULE) : BUDDY_COLOR_SURFACE), 0);
        lv_obj_set_style_text_color(tm.preset_labels[i], kit_color(selected ? (buddy_theme.cased ? BUDDY_COLOR_FRAME_INK : C_ACCENT) : C_TEXT), 0);
    }
    buddy_ui_refresh_status();
    buddy_ui_refresh_footer();
}

static void advance_timer(void)
{
    uint32_t now = lv_tick_get();
    /* The short, unsigned interval handles LVGL's tick wrap without wall-clock drift. */
    uint32_t elapsed = now - tm.tick;
    tm.tick = now;
    if (!tm.running) return;
    if (elapsed >= tm.remaining_ms) {
        tm.running = false;
        tm.started = false;
        tm.completed = true;
        tm.remaining_ms = 0;
        tm.celebrating = true;
        tm.celebration_tick = now;
        refresh_timer();
        buddy_ui_refresh_footer();
    } else {
        tm.remaining_ms -= elapsed;
        if ((tm.remaining_ms + 999U) / 1000U != tm.last_seconds) refresh_timer();
    }
}

static void timer_clicked(lv_event_t *event)
{
    unsigned action = (unsigned)(uintptr_t)lv_event_get_user_data(event);
    if (action > 1) return;
    if (lv_event_get_code(event) == LV_EVENT_PRESSED) {
        /* Preserve Pause intent if the countdown finishes before release. */
        tm.primary_pause = tm.running;
        return;
    }
    advance_timer();
    if (action == 0) {
        if (tm.primary_pause && !tm.running) return;
        if (!tm.duration_s) return;
        if (tm.completed) tm.remaining_ms = timer_duration_ms();
        tm.running = !tm.running;
        tm.started = true;
    } else {
        tm.running = false;
        tm.started = false;
        tm.remaining_ms = timer_duration_ms();
    }
    tm.tick = lv_tick_get();
    tm.completed = false;
    tm.celebrating = false;
    refresh_timer();
    buddy_ui_refresh_footer();
}

static void timer_adjust_clicked(lv_event_t *event)
{
    if (tm.running || tm.started) return;
    unsigned action = (unsigned)(uintptr_t)lv_event_get_user_data(event);
    if (action >= 6) return;
    static const uint32_t steps[] = { 3600U, 60U, 1U };
    static const uint32_t limits[] = { 23U, 59U, 59U };
    unsigned unit = action / 2;
    uint32_t value = tm.duration_s / steps[unit];
    if (unit) value %= 60U;
    bool increase = action % 2;
    if ((increase && value >= limits[unit]) || (!increase && !value)) return;
    if (increase) tm.duration_s += steps[unit];
    else tm.duration_s -= steps[unit];
    tm.remaining_ms = timer_duration_ms();
    tm.completed = false;
    tm.celebrating = false;
    refresh_timer();
    buddy_ui_refresh_footer();
}

static void timer_preset_clicked(lv_event_t *event)
{
    unsigned preset = (unsigned)(uintptr_t)lv_event_get_user_data(event);
    if (tm.running || tm.started || preset >= 4) return;
    tm.duration_s = timer_preset_minutes[preset] * 60U;
    tm.remaining_ms = timer_duration_ms();
    tm.completed = false;
    tm.celebrating = false;
    refresh_timer();
    buddy_ui_refresh_footer();
}

/* Places the countdown ring; the crab, time and end time sit inside it. */
static void timer_ring_layout(int x, int y, int size, const lv_font_t *time_font, bool mascot)
{
    lv_obj_set_pos(tm.ring, x, y);
    lv_obj_set_size(tm.ring, size, size);
    lv_obj_set_style_arc_width(tm.ring, size / buddy_theme.ring_div, LV_PART_MAIN);
    lv_obj_set_style_arc_width(tm.ring, size / buddy_theme.ring_div, LV_PART_INDICATOR);
    lv_obj_set_style_text_font(tm.time, time_font, 0);
    int time_h = lv_font_get_line_height(time_font);
    mascot = mascot && buddy_theme_has_mascot();
    kit_visible(tm.mascot, mascot);
    lv_obj_align(tm.mascot, LV_ALIGN_CENTER, 0, -time_h / 2 - 44);
    lv_obj_align(tm.time, LV_ALIGN_CENTER, 0, mascot ? time_h / 2 : -10);
    lv_obj_align(tm.end, LV_ALIGN_CENTER, 0, (mascot ? time_h / 2 : -10) + time_h / 2 + 16);
}

static lv_obj_t *timer_chip(lv_obj_t *parent, const char *label, lv_obj_t **caption)
{
    lv_obj_t *chip = kit_box(parent, 0, 0, 10, 10);
    lv_obj_add_flag(chip, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(chip, buddy_theme_round(LV_RADIUS_CIRCLE), 0);
    lv_obj_set_style_bg_color(chip, kit_color(BUDDY_COLOR_SURFACE), 0);
    lv_obj_set_style_bg_opa(chip, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(chip, kit_color(C_PRESSED), LV_STATE_PRESSED);
    *caption = kit_text(chip, label, 0, 0, 10, &buddy_language_font_16, C_TEXT);
    lv_obj_set_style_text_align(*caption, LV_TEXT_ALIGN_CENTER, 0);
    return chip;
}

/* Stepper rows (caption, minus, value, plus), one per unit. */
static void timer_stepper_rows(int x, int y, int width, int row_height, int step)
{
    for (unsigned i = 0; i < 3; ++i) {
        int top = y + (int)i * step;
        lv_obj_set_pos(tm.captions[i], x, top + (row_height - 22) / 2);
        lv_obj_set_size(tm.captions[i], width - 180, 24);
        lv_obj_set_pos(tm.adjust[i * 2], x + width - 168, top);
        lv_obj_set_pos(tm.adjust[i * 2 + 1], x + width - 52, top);
        lv_obj_set_pos(tm.units[i], x + width - 116, top + (row_height - 30) / 2);
        lv_obj_set_size(tm.units[i], 64, 30);
        for (unsigned j = 0; j < 2; ++j) lv_obj_set_size(tm.adjust[i * 2 + j], 52, row_height);
    }
}

static void timer_presets_layout(int x, int y, int width, int height)
{
    int chip = (width - 3 * 8) / 4;
    for (unsigned i = 0; i < 4; ++i) {
        lv_obj_set_pos(tm.presets[i], x + (int)i * (chip + 8), y);
        lv_obj_set_size(tm.presets[i], chip, height);
        lv_obj_set_width(tm.preset_labels[i], chip - 8);
        lv_obj_align(tm.preset_labels[i], LV_ALIGN_CENTER, 0, 0);
    }
}

static void timer_buttons_layout(int x, int y, int width, int height)
{
    int primary = (width - 12) * 3 / 5;
    lv_obj_set_pos(tm.buttons[0], x, y);
    lv_obj_set_size(tm.buttons[0], primary, height);
    lv_obj_set_pos(tm.buttons[1], x + primary + 12, y);
    lv_obj_set_size(tm.buttons[1], width - primary - 12, height);
    for (unsigned i = 0; i < 2; ++i) {
        lv_obj_set_width(tm.button_labels[i], (i ? width - primary - 12 : primary) - 16);
        lv_obj_align(tm.button_labels[i], LV_ALIGN_CENTER, 0, 0);
    }
}

static void create_timer_page(lv_obj_t *screen)
{
    tm.page = kit_box(screen, 0, 0, 800, 440);
    tm.heading = kit_text(tm.page, BT(BT_TIMER), 28, 26, 420, &buddy_language_font_24, C_TEXT);
    tm.status = kit_text(tm.page, BT(BT_READY), 508, 29, 264, &buddy_language_font_16, C_ACCENT);
    lv_obj_set_style_text_align(tm.status, LV_TEXT_ALIGN_RIGHT, 0);
    kit_rule(tm.page, 28, 84, 744, 1);

    /* A full ring that starts at the top and drains clockwise. */
    tm.ring = lv_arc_create(tm.page);
    lv_obj_remove_style_all(tm.ring);
    lv_arc_set_bg_angles(tm.ring, 0, 360);
    lv_arc_set_rotation(tm.ring, 270);
    lv_arc_set_range(tm.ring, 0, 1000);
    lv_obj_set_style_arc_color(tm.ring, kit_color(C_RULE), LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(tm.ring, !buddy_theme.square, LV_PART_INDICATOR);
    lv_obj_clear_flag(tm.ring, LV_OBJ_FLAG_CLICKABLE);
    tm.mascot = lv_img_create(tm.ring);
    lv_img_set_antialias(tm.mascot, false);
    lv_obj_clear_flag(tm.mascot, LV_OBJ_FLAG_CLICKABLE);
    tm.time = lv_label_create(tm.ring);
    lv_label_set_text(tm.time, "00:05:00");
    lv_obj_set_style_text_color(tm.time, kit_color(C_TEXT), 0);
    tm.end = lv_label_create(tm.ring);
    lv_label_set_text(tm.end, "");
    lv_obj_set_style_text_font(tm.end, &buddy_language_font_16, 0);
    timer_ring_layout(40, 104, 304, &buddy_language_font_48, true);

    const char *units[] = { BT(BT_HOURS), BT(BT_MINUTES), BT(BT_SECONDS) };
    for (unsigned i = 0; i < 3; ++i) {
        tm.captions[i] = kit_text(tm.page, units[i], 0, 0, 100, &buddy_language_font_16, C_MUTED);
        tm.units[i] = kit_text(tm.page, "00", 0, 0, 64, &buddy_language_font_24, C_TEXT);
        lv_obj_set_style_text_align(tm.units[i], LV_TEXT_ALIGN_CENTER, 0);
        for (unsigned j = 0; j < 2; ++j) {
            unsigned action = i * 2 + j;
            lv_obj_t *caption;
            tm.adjust[action] = kit_action_button(tm.page, j ? LV_SYMBOL_PLUS : LV_SYMBOL_MINUS, 0, 0, 52, 48, &caption);
            lv_obj_set_style_radius(tm.adjust[action], buddy_theme_round(LV_RADIUS_CIRCLE), 0);
            lv_obj_add_event_cb(tm.adjust[action], timer_adjust_clicked, LV_EVENT_PRESSED,
                (void *)(uintptr_t)action);
            lv_obj_add_event_cb(tm.adjust[action], timer_adjust_clicked, LV_EVENT_LONG_PRESSED_REPEAT,
                (void *)(uintptr_t)action);
        }
    }
    timer_stepper_rows(380, 104, 392, 48, 60);

    for (unsigned i = 0; i < 4; ++i) {
        char label[24];
        snprintf(label, sizeof(label), BT(BT_LU_MIN), (unsigned long)timer_preset_minutes[i]);
        tm.presets[i] = timer_chip(tm.page, label, &tm.preset_labels[i]);
        lv_obj_add_event_cb(tm.presets[i], timer_preset_clicked, LV_EVENT_CLICKED, (void *)(uintptr_t)i);
    }
    timer_presets_layout(380, 292, 392, 44);

    const char *labels[] = { BT(BT_START), BT(BT_RESET) };
    for (unsigned i = 0; i < 2; ++i) {
        tm.buttons[i] = kit_action_button(tm.page, labels[i], 0, 0, 100, 56, &tm.button_labels[i]);
        lv_obj_set_style_radius(tm.buttons[i], buddy_theme_round(LV_RADIUS_CIRCLE), 0);
        lv_obj_add_event_cb(tm.buttons[i], timer_clicked, LV_EVENT_CLICKED, (void *)(uintptr_t)i);
        if (!i) lv_obj_add_event_cb(tm.buttons[i], timer_clicked, LV_EVENT_PRESSED, NULL);
    }
    /* Start is the one filled action on the page. */
    lv_obj_set_style_bg_color(tm.buttons[0], kit_color(C_ACCENT), 0);
    lv_obj_set_style_bg_color(tm.buttons[0], lv_color_darken(kit_color(C_ACCENT), LV_OPA_30), LV_STATE_PRESSED);
    lv_obj_set_style_text_color(tm.button_labels[0], kit_color(C_BG), 0);
    timer_buttons_layout(380, 352, 392, 56);
    refresh_timer();
}

/* Timer: the ring with Start and Reset beside it; a swipe brings the steppers and presets. */
static void tiny_timer(void){
    int w=BOARD_DISPLAY_WIDTH,body=BOARD_DISPLAY_HEIGHT-44,ring=136,col=ring+28,cw=w-col-12;
    kit_small_text(tm.heading,12,8,w-150,26,&buddy_language_font_20);kit_small_text(tm.status,w-142,11,130,22,&buddy_language_font_14);
    timer_ring_layout(14,46,ring,&buddy_language_font_24,false);
    for(unsigned i=0;i<2;++i){int y=i?122:68,h=i?40:46;kit_place(tm.buttons[i],col,y,cw,h);
        lv_obj_set_width(tm.button_labels[i],cw-16);lv_obj_align(tm.button_labels[i],LV_ALIGN_CENTER,0,0);}
    timer_stepper_rows(12,body+8,w-24,40,46);timer_presets_layout(12,body+150,w-24,36);
    lv_obj_t *stops[]={kit_view_start(tm.page,0),kit_view_start(tm.page,body),kit_view_start(tm.page,2*body-2)};
    kit_snap_views(tm.page,stops,2);
}

static lv_obj_t *create(lv_obj_t *screen)
{
    tm.duration_s = 5U * 60U;
    tm.remaining_ms = timer_duration_ms();
    tm.tick = lv_tick_get();
    create_timer_page(screen);
    return tm.page;
}

static void layout(void)
{
    if (BOARD_DISPLAY_WIDTH >= 800) return;
    int w=BOARD_DISPLAY_WIDTH,body=BOARD_DISPLAY_HEIGHT-44;bool tiny=BOARD_DISPLAY_HEIGHT<400;
    kit_place(tm.page,0,0,w,body);kit_scrollable(tm.page);kit_fit_labels(tm.page,w);
    kit_fit_labels(tm.page,w);
    if(tiny)tiny_timer();
    else{
        // Timer: ring beside the steppers.
        kit_small_text(tm.heading,12,10,w-150,28,&buddy_language_font_20);kit_small_text(tm.status,w-142,12,130,26,&buddy_language_font_14);
        timer_ring_layout(12,52,190,&buddy_language_font_32,false);timer_stepper_rows(216,56,w-228,48,58);
        timer_presets_layout(12,262,w-24,44);timer_buttons_layout(12,320,w-24,52);
    }
}

static void theme(void)
{
    buddy_theme_numerals(tm.time);
    if (!buddy_theme_has_mascot()) kit_visible(tm.mascot, false);
    lv_obj_t *headings[] = { tm.heading, tm.units[0], tm.units[1], tm.units[2] };
    for (unsigned i = 0; i < sizeof(headings) / sizeof(headings[0]); ++i) buddy_theme_heading(headings[i]);
}

static void show(bool shown) { kit_visible(tm.page, shown); }

static void tick(void)
{
    advance_timer();
    if (tm.celebrating && lv_tick_elaps(tm.celebration_tick) >= 2400U)
        tm.celebrating = false;
}

static void settings(const buddy_settings_t *settings, bool enabled)
{
    (void)settings;
    if (!enabled) { tm.running = false; tm.started = false; tm.completed = false; }
}

static const char *status(char *buffer, size_t size, bool home)
{
    if (home) {
        uint32_t seconds = (tm.remaining_ms + 999U) / 1000U;
        snprintf(buffer, size, "%lu:%02lu%s", (unsigned long)(seconds / 60), (unsigned long)(seconds % 60), tm.running ? BT(BT_RUNNING_12D2CF) : BT(BT_READY_5BA178));
        return buffer;
    }
    char time[24];
    kit_countdown_text(time, sizeof(time), (tm.remaining_ms + 999U) / 1000U);
    snprintf(buffer, size, "%s\n%s", time, tm.running ? BT(BT_RUNNING) :
        tm.completed ? BT(BT_TIME_S_UP) : tm.started ? BT(BT_PAUSED) : BT(BT_READY));
    return buffer;
}

static bool holds_screen(void) { return tm.running; }

/* The crab cheers when time is up and types while the countdown runs, even with the PC away. */
static buddy_mascot_state_t mascot(void)
{
    if (tm.celebrating && lv_tick_elaps(tm.celebration_tick) < 2400)
        return BUDDY_MASCOT_HAPPY;
    return tm.running ? BUDDY_MASCOT_TYPING : BUDDY_MASCOT_IDLE;
}

static lv_obj_t *crab(void) { return tm.mascot; }

static void link_clicked(lv_event_t *event)
{
    (void)event;
    buddy_ui_select_app(BUDDY_APP_TIMER);
}

/* A slim pill inside the footer band, below its rule and clear of the screen edge. */
static lv_obj_t *chip_create(lv_obj_t *screen)
{
    tm.link = kit_box(screen, 420, 446, 208, 30);
    lv_obj_add_flag(tm.link, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_bg_color(tm.link, kit_color(C_PRESSED), 0);
    lv_obj_set_style_bg_opa(tm.link, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(tm.link, kit_color(C_RULE), LV_STATE_PRESSED);
    lv_obj_set_style_radius(tm.link, buddy_theme_round(8), 0);
    lv_obj_add_event_cb(tm.link, link_clicked, LV_EVENT_CLICKED, NULL);
    tm.link_title = kit_text(tm.link, BT(BT_TIMER), 12, 4, 184, &buddy_language_font_14, C_ACCENT);
    lv_obj_set_height(tm.link_title, 18);
    tm.link_progress = kit_progress_bar(tm.link, 12, 23, 184);
    lv_obj_set_height(tm.link_progress, 2);
    if (BOARD_DISPLAY_WIDTH < 800) {
        int w=BOARD_DISPLAY_WIDTH,body=BOARD_DISPLAY_HEIGHT-44;
        // The running-timer shortcut is a slim pill between Apps and Home.
        if(BOARD_DISPLAY_HEIGHT<400){kit_place(tm.link,100,body+6,w-200,32);kit_small_text(tm.link_title,8,5,w-216,20,&buddy_language_font_14);kit_place(tm.link_progress,8,27,w-216,2);}
        else{kit_place(tm.link,100,body+7,w-200,30);kit_small_text(tm.link_title,10,4,w-220,18,&buddy_language_font_14);kit_place(tm.link_progress,10,23,w-220,2);}
    }
    /* Cased looks: the pill is a dark block on the orange rail, clear of the frame below it. */
    if (!buddy_theme_case()) return tm.link;
    lv_obj_set_style_bg_color(tm.link, kit_color(BUDDY_COLOR_FRAME_INK), 0);
    lv_obj_set_style_bg_color(tm.link, kit_color(C_PRESSED), LV_STATE_PRESSED);
    lv_obj_set_height(tm.link, 28);
    lv_obj_set_y(tm.link, BOARD_DISPLAY_HEIGHT - 44 + (44 - buddy_theme_frame() - 28) / 2);
    return tm.link;
}

static bool chip(bool allowed)
{
    char buf[128];
    bool shortcut = allowed && (tm.started || tm.completed);
    if (shortcut != tm.link_shown) {
        tm.link_shown = shortcut;
        kit_visible(tm.link, shortcut);
        if (shortcut) buddy_ui_motion_enter(tm.link, 4, 160, 0);
        else buddy_ui_motion_cancel(tm.link);
    }
    if (shortcut) {
        char time[24];
        kit_countdown_text(time, sizeof(time), (tm.remaining_ms + 999U) / 1000U);
        if (tm.completed) snprintf(buf, sizeof(buf), BT(BT_TIMER_FINISHED));
        else snprintf(buf, sizeof(buf), "%s %s", tm.running ? BT(BT_TIMER) : BT(BT_PAUSED), time);
        kit_set_label(tm.link_title, buf);
        lv_obj_set_style_text_color(tm.link_title, kit_color(tm.completed ? C_WARNING :
            tm.running ? C_ACCENT : C_MUTED), 0);
        uint32_t duration = tm.duration_s * 1000U;
        uint32_t remaining = tm.remaining_ms < duration ? tm.remaining_ms : duration;
        lv_bar_set_value(tm.link_progress, duration ?
            (int)((uint64_t)(duration - remaining) * 1000U / duration) : 0, LV_ANIM_OFF);
    }
    return shortcut;
}

void buddy_timer_app_state(uint32_t *remaining_s, bool *running, uint32_t *duration_s, bool *completed)
{
    *remaining_s = (tm.remaining_ms + 999U) / 1000U;
    *running = tm.running;
    *duration_s = tm.duration_s;
    *completed = tm.completed;
}

static void timer_icon(buddy_icon_pen_t *pen)
{
    buddy_icon_box(pen, 17, 19, 66, 66, LV_RADIUS_CIRCLE);
    buddy_icon_line(pen, 50, 52, 50, 32);
    buddy_icon_line(pen, 50, 52, 67, 60);
    buddy_icon_line(pen, 40, 8, 60, 8);
    buddy_icon_line(pen, 50, 8, 50, 16);
    buddy_icon_line(pen, 79, 17, 87, 25);
}

const buddy_app_def_t buddy_timer_app = {
    .id = BUDDY_APP_TIMER, .key = "timer",
    .name = BT_TIMER, .short_name = BT_TIMER, .description = BT_A_COUNTDOWN_FOR_ANYTHING,
    .sizes = BUDDY_APP_SIZE_ALL, .flags = BUDDY_APP_OFFLINE,
    .icon = timer_icon,
    .create = create, .layout = layout, .theme = theme, .show = show,
    .tick = tick, .settings = settings, .status = status, .holds_screen = holds_screen,
    .mascot = mascot, .crab = crab,
    .chip_create = chip_create, .chip = chip,
};
