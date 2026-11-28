/* Pins: parts of the PC's screen pinned to the display. The page is buddy_pins_page.c; this file
 * is its entry and decides when a new pin opens the app. */
#include "buddy_app.h"
#include "buddy_ui_kit.h"
#include "buddy_pins_page.h"
#include <string.h>

static struct {
    lv_obj_t *page;
    /* Pins seen on this connection, by id; a later new one may open the Pins app. */
    uint32_t ids[8];
    bool seen;
} pn;

static lv_obj_t *create(lv_obj_t *screen)
{
    pn.page = buddy_pins_page_create(screen);
    return pn.page;
}

static void show(bool shown) { kit_visible(pn.page, shown); }
/* A hidden Pins page decodes nothing; it decodes the pin on screen once it shows. */
static void seen(bool seen) { buddy_pins_page_set_visible(seen); }
static void sender(buddy_music_control_callback_t send) { buddy_pins_page_set_sender(send); }

/* The Pins page follows telemetry. With auto-open on in the PC app, a pin the user has just made
 * opens the app on it; pins already there when the PC connects never do. */
static void update(const buddy_stats_t *stats)
{
    const buddy_app_env_t *env = buddy_ui_env();
    buddy_pins_page_update(stats->pins.present ? &stats->pins : NULL, stats->pins.present && env->connection == BUDDY_PC_CONNECTED);
    if (!stats->pins.present) {
        memset(pn.ids, 0, sizeof(pn.ids));
        pn.seen = false;
        buddy_ui_leave_app(BUDDY_APP_PINS);
        return;
    }
    uint8_t fresh = 0;
    for (unsigned i = 0; i < stats->pins.count; ++i) {
        uint8_t id = stats->pins.items[i].id;
        if (pn.ids[id / 32] & (1U << (id % 32))) continue;
        pn.ids[id / 32] |= 1U << (id % 32);
        fresh = id;
    }
    bool first = !pn.seen;
    pn.seen = true;
    if (first || !fresh || !stats->auto_open_pins || !buddy_ui_app_enabled(BUDDY_APP_PINS) || buddy_ui_screen_held() || env->menu_open ||
        env->connection != BUDDY_PC_CONNECTED) return;
    buddy_pins_page_show(fresh);
    if (env->active_app != BUDDY_APP_PINS) buddy_ui_show_app(BUDDY_APP_PINS);
}

static void connection(buddy_connection_state_t state)
{
    if (state != BUDDY_PC_CONNECTED) { buddy_pins_page_update(NULL, false); memset(pn.ids, 0, sizeof(pn.ids)); pn.seen = false; }
}

static const char *status(char *buffer, size_t size, bool home)
{
    (void)buffer; (void)size; (void)home;
    return buddy_pins_page_status();
}

/* The PC has the Pins app: its tile shows even with nothing pinned, to explain the shortcut. */
static bool offered(void)
{
    const buddy_app_env_t *env = buddy_ui_env();
    return env->have_stats && env->stats->pins.present;
}

/* Pins: a screen with a selection's corners on it, the PC app's own gesture. */
static void icon(buddy_icon_pen_t *pen)
{
    buddy_icon_box(pen, 10, 18, 80, 60, pen->size / 12);
    buddy_icon_line(pen, 30, 36, 40, 36); buddy_icon_line(pen, 30, 36, 30, 44); buddy_icon_line(pen, 70, 36, 60, 36); buddy_icon_line(pen, 70, 36, 70, 44);
    buddy_icon_line(pen, 30, 62, 40, 62); buddy_icon_line(pen, 30, 62, 30, 54); buddy_icon_line(pen, 70, 62, 60, 62); buddy_icon_line(pen, 70, 62, 70, 54);
    buddy_icon_line(pen, 36, 88, 64, 88);
}

const buddy_app_def_t buddy_pins_app = {
    .id = BUDDY_APP_PINS, .key = "pins",
    .name = BT_PINS, .short_name = BT_PINS, .description = BT_PINS_DESCRIPTION,
    .sizes = BUDDY_APP_SIZE_ALL,
    .icon = icon,
    .create = create, .show = show, .seen = seen, .sender = sender,
    .update = update, .connection = connection, .status = status, .offered = offered,
};
