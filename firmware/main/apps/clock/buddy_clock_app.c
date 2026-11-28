/* Clock: a quieter view of the time, with the day's weather under it and a sleepy crab. */
#include "buddy_app.h"
#include "buddy_ui_kit.h"
#include "buddy_theme.h"
#include "buddy_language_fonts.h"
#include "buddy_clock_font.h"
#include "buddy_ui_motion.h"
#include "buddy_weather.h"
#include "buddy_weather_units.h"
#include "buddy_weather_page.h"
#include "board.h"
#include <stdio.h>
#include <string.h>

#define C_CLOCK_BG   BUDDY_COLOR_CLOCK_BG
#define C_CLOCK_TEXT BUDDY_COLOR_CLOCK_TEXT
#define C_CLOCK_DATE BUDDY_COLOR_MUTED

static struct {
    lv_obj_t *page, *large, *date, *mascot;
    lv_obj_t *weather_row, *weather_icon, *weather_text, *weather_note;
    bool weather_available, weather_day;
    uint8_t weather_code;
} ck;

/* Clock: one centred column with large numerals. There is no room for the crab here. */
static void tiny_clock(void){
    int w=BOARD_DISPLAY_WIDTH,top=22;
    kit_visible(ck.mascot,false);
    // The numerals' glyphs rise a few pixels above their line box; the gaps allow for it.
    kit_small_text(ck.large,12,top,w-24,70,&buddy_clock_font);kit_small_text(ck.date,12,top+82,w-24,22,&buddy_language_font_16);
    kit_place(ck.weather_row,12,top+110,w-24,28);kit_small_text(ck.weather_note,12,top+140,w-24,20,&buddy_language_font_14);
}

static lv_obj_t *create(lv_obj_t *screen)
{
    ck.page = kit_box(screen, 0, 0, 800, 440);
    lv_obj_set_style_bg_color(ck.page, kit_color(C_CLOCK_BG), 0);
    lv_obj_set_style_bg_opa(ck.page, LV_OPA_COVER, 0);
    ck.large = kit_text(ck.page, "--:--", 60, 145, 680, &buddy_clock_font, C_CLOCK_TEXT);
    lv_obj_set_style_text_align(ck.large, LV_TEXT_ALIGN_CENTER, 0);
    ck.date = kit_text(ck.page, "", 80, 251, 640, &buddy_language_font_24, C_CLOCK_DATE);
    lv_obj_set_style_text_align(ck.date, LV_TEXT_ALIGN_CENTER, 0);
    ck.weather_row = kit_box(ck.page, 28, 290, 744, 26);
    ck.weather_icon = kit_box(ck.weather_row, 0, 0, 28, 26);
    lv_obj_add_event_cb(ck.weather_icon, buddy_weather_page_draw_mark, LV_EVENT_DRAW_MAIN, NULL);
    ck.weather_text = kit_text(ck.weather_row, BT(BT_WEATHER_LOADING), 0, 1, 744,
                           &buddy_language_font_20, C_CLOCK_DATE);
    ck.weather_note = kit_text(ck.page, "", 28, 418, 744,
                           &buddy_language_font_14, C_CLOCK_DATE);
    lv_obj_set_style_text_align(ck.weather_note, LV_TEXT_ALIGN_CENTER, 0);
    ck.mascot = lv_img_create(ck.page);
    lv_obj_set_pos(ck.mascot, 352, 316);
    lv_img_set_antialias(ck.mascot, false);
    lv_obj_clear_flag(ck.mascot, LV_OBJ_FLAG_CLICKABLE);
    return ck.page;
}

/* Runs after every page exists, as the compact and theme layouts always have. */
static void layout(void)
{
    if (BOARD_DISPLAY_WIDTH < 800) {
        int w=BOARD_DISPLAY_WIDTH,body=BOARD_DISPLAY_HEIGHT-44;
        kit_place(ck.page,0,0,w,body);
        if(BOARD_DISPLAY_HEIGHT<400)tiny_clock();
        else{kit_small_text(ck.large,12,115,w-24,96,&buddy_clock_font);kit_small_text(ck.date,12,215,w-24,28,&buddy_language_font_16);
            kit_place(ck.weather_row,12,250,w-24,28);kit_small_text(ck.weather_note,12,397,w-24,22,&buddy_language_font_14);lv_obj_set_pos(ck.mascot,(w-96)/2,286);}
    }
}

static void theme(void)
{
    buddy_theme_numerals(ck.large);
    if (!buddy_theme_has_mascot()) kit_visible(ck.mascot, false);
}

static void settle(void)
{
    buddy_ui_motion_cancel(ck.large);
    buddy_ui_motion_cancel(ck.date);
}

static void show(bool shown)
{
    kit_visible(ck.page, shown);
    if (!shown) settle();
}

static void enter(void)
{
    buddy_ui_motion_enter(ck.large, 8, 200, 0);
    buddy_ui_motion_enter(ck.date, 6, 180, 20);
}

static void time_changed(void)
{
    const buddy_app_env_t *env = buddy_ui_env();
    lv_label_set_text(ck.large, env->time_text);
    lv_label_set_text(ck.date, env->date_text);
}

static void weather_changed(const buddy_weather_t *weather)
{
    char reading[96], note[160];
    if (weather->available) {
        const char *description = buddy_weather_description(weather->code, weather->is_day);
        char temperature[24];buddy_weather_format_temperature(temperature,sizeof(temperature),weather->temperature_c,buddy_ui_env()->settings->weather_fahrenheit);
        snprintf(reading,sizeof(reading),"%s  /  %s",temperature,description?description:BT(BT_WEATHER));
    } else {
        snprintf(reading, sizeof(reading), "%s", weather->failed || weather->age_s ?
                 BT(BT_WEATHER_UNAVAILABLE) : BT(BT_WEATHER_LOADING));
    }
    if (weather->available && weather->stale) {
        unsigned minutes = weather->age_s / 60;
        snprintf(note, sizeof(note), BT(BT_S_UPDATED_U_MIN_AGO),
                 buddy_weather_city(), minutes);
    } else {
        snprintf(note, sizeof(note), "%s", buddy_weather_city());
    }
    bool changed_icon = ck.weather_available != weather->available ||
                        ck.weather_code != weather->code || ck.weather_day != weather->is_day;
    ck.weather_available = weather->available; ck.weather_code = weather->code; ck.weather_day = weather->is_day;
    if (strcmp(lv_label_get_text(ck.weather_text), reading) != 0) {
        lv_label_set_text(ck.weather_text, reading);
        lv_point_t size;
        const lv_font_t *font=BOARD_DISPLAY_WIDTH<800?&buddy_language_font_16:&buddy_language_font_20;
        lv_obj_set_style_text_font(ck.weather_text,font,0);
        lv_txt_get_size(&size, reading, font, 0, 0, 700, LV_TEXT_FLAG_NONE);
        int icon_width = weather->available ? 38 : 0;
        int row_width=lv_obj_get_width(ck.weather_row);
        if(size.x>row_width-icon_width-2)size.x=row_width-icon_width-2;
        int left = (row_width - size.x - icon_width) / 2;
        lv_obj_set_pos(ck.weather_icon, left, 0);
        lv_obj_set_pos(ck.weather_text, left + icon_width, 1);
        lv_obj_set_width(ck.weather_text, size.x + 2);
    }
    if (strcmp(lv_label_get_text(ck.weather_note), note) != 0)
        lv_label_set_text(ck.weather_note, note);
    kit_visible(ck.weather_icon, weather->available);
    if (changed_icon) lv_obj_invalidate(ck.weather_icon);
}

static void settings(const buddy_settings_t *settings, bool enabled)
{
    (void)enabled;
    kit_visible(ck.weather_row, settings->weather_enabled);
    kit_visible(ck.weather_note, settings->weather_enabled);
}

static const char *status(char *buffer, size_t size, bool home)
{
    (void)buffer; (void)size; (void)home;
    return buddy_ui_env()->time_text;
}

static buddy_mascot_state_t mascot(void)
{
    if (buddy_ui_env()->pc_away) return BUDDY_MASCOT_SLEEPING;
    return buddy_ui_pc_fresh() ? BUDDY_MASCOT_IDLE : BUDDY_MASCOT_SLEEPING;
}

static lv_obj_t *crab(void) { return ck.mascot; }

/* The crab settles in for a nap as the Clock opens. */
static bool hop(lv_obj_t **actor, int *rest_y, buddy_mascot_state_t *state)
{
    *actor = ck.mascot;
    *rest_y = BOARD_DISPLAY_WIDTH < 800 ? (BOARD_DISPLAY_HEIGHT < 400 ? 96 : 286) : 316;
    *state = BUDDY_MASCOT_SLEEPING;
    return true;
}

/* Why the Clock opened by itself, unless the timer pill has the footer. */
static unsigned footer(char *buffer, size_t size, bool chip)
{
    if (!chip && buddy_ui_env()->opened_offline) snprintf(buffer, size, "%s", BT(BT_YOUR_PC_APPS_RETURN_WHEN_IT_RECONNECTS));
    return 0;
}

static void clock_icon(buddy_icon_pen_t *pen)
{
    buddy_icon_box(pen, 17, 19, 66, 66, LV_RADIUS_CIRCLE);
    buddy_icon_line(pen, 50, 52, 50, 32);
    buddy_icon_line(pen, 50, 52, 67, 60);
}

const buddy_app_def_t buddy_clock_app = {
    .id = BUDDY_APP_CLOCK, .key = "clock",
    .name = BT_CLOCK, .short_name = BT_CLOCK, .description = BT_A_QUIETER_VIEW_OF_THE_TIME,
    .sizes = BUDDY_APP_SIZE_ALL, .flags = BUDDY_APP_OFFLINE | BUDDY_APP_FROM_HOME,
    .icon = clock_icon,
    .create = create, .layout = layout, .theme = theme,
    .show = show, .enter = enter, .settle = settle,
    .time_changed = time_changed, .weather_changed = weather_changed, .settings = settings,
    .status = status, .mascot = mascot, .crab = crab, .hop = hop, .footer = footer,
};
