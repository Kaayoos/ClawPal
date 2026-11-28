/* Weather: outside at a glance, from Open-Meteo, with a crab dressed for it. The page is
 * buddy_weather_page.c; this file is its entry. */
#include "buddy_app.h"
#include "buddy_ui_kit.h"
#include "buddy_theme.h"
#include "buddy_weather.h"
#include "buddy_weather_units.h"
#include "buddy_weather_page.h"
#include <stdio.h>

static lv_obj_t *page;

static lv_obj_t *create(lv_obj_t *screen)
{
    page = buddy_weather_page_create(screen);
    return page;
}

static void show(bool shown) { kit_visible(page, shown); }

static void animate(void)
{
    const buddy_app_env_t *env = buddy_ui_env();
    if (env->active_app == BUDDY_APP_WEATHER && !env->menu_open) buddy_weather_page_tick();
}

static void weather_changed(const buddy_weather_t *weather) { buddy_weather_page_update(weather); }

static const char *status(char *buffer, size_t size, bool home)
{
    const buddy_weather_t *weather = buddy_ui_env()->weather;
    char temperature[24];
    if (home) {
        if (weather->available) {
            buddy_settings_t settings=buddy_settings_get();
            buddy_weather_format_temperature(temperature,sizeof(temperature),weather->temperature_c,settings.weather_fahrenheit);
            snprintf(buffer,size,"%s%s",temperature,weather->stale?BT(BT_CACHED):"");
        }
        else snprintf(buffer, size, BT(BT_UNAVAILABLE));
        return buffer;
    }
    if (weather->available) {
        buddy_weather_format_temperature(temperature,sizeof(temperature),weather->temperature_c,buddy_ui_env()->settings->weather_fahrenheit);
        snprintf(buffer,size,"%s\n%s",temperature,buddy_weather_description(weather->code,weather->is_day));
    }
    else snprintf(buffer,size,"%s",weather->failed ? BT(BT_WEATHER_UNAVAILABLE) : BT(BT_WEATHER_LOADING));
    return buffer;
}

/* The forecast's source, always credited. */
static unsigned footer(char *buffer, size_t size, bool chip)
{
    (void)chip;
    snprintf(buffer, size, "%s", BT(BT_WEATHER_BY_OPEN_METEO));
    return 0;
}

/* Home's row shows the current conditions themselves; the mark draws at 26 px per scale step. */
static lv_obj_t *home_icon(lv_obj_t *box, int size)
{
    lv_obj_t *mark = size < 66 ? kit_box(box, 9, 9, 26, 26) : kit_box(box, 5, 5, 56, 56);
    lv_obj_add_event_cb(mark, buddy_weather_page_draw_mark, LV_EVENT_DRAW_MAIN, NULL);
    return mark;
}

/* A sun behind a cloud. */
static void icon(buddy_icon_pen_t *pen)
{
    pen->line.color = pen->rect.border_color = lv_color_hex(BUDDY_COLOR_WEATHER_APP);
    buddy_icon_box(pen, 13, 12, 38, 38, LV_RADIUS_CIRCLE);
    pen->rect.bg_opa = LV_OPA_COVER; pen->rect.bg_color = lv_color_hex(BUDDY_COLOR_BG);
    buddy_icon_box(pen, 20, 47, 64, 34, 16);
    buddy_icon_box(pen, 34, 33, 36, 42, 18);
    pen->rect.border_width = 0;
    buddy_icon_box(pen, 27, 57, 47, 20, 0);
}

const buddy_app_def_t buddy_weather_app = {
    .id = BUDDY_APP_WEATHER, .key = "weather",
    .name = BT_WEATHER, .short_name = BT_WEATHER, .description = BT_OUTSIDE_AT_A_GLANCE,
    .sizes = BUDDY_APP_SIZE_ALL, .flags = BUDDY_APP_OFFLINE,
    .icon = icon, .home_icon = home_icon,
    .create = create, .show = show, .animate = animate, .weather_changed = weather_changed,
    .status = status, .footer = footer,
};
