/* Shortcuts: a deck of the PC's actions, a tap away. The page is buddy_shortcuts_page.c. */
#include "buddy_app.h"
#include "buddy_ui_kit.h"
#include "buddy_shortcuts_page.h"

static lv_obj_t *page;

static lv_obj_t *create(lv_obj_t *screen) { page = buddy_shortcuts_page_create(screen); return page; }
static void show(bool shown) { kit_visible(page, shown); }
static void update(const buddy_stats_t *stats) { buddy_shortcuts_page_update(stats); }
static void connection(buddy_connection_state_t state) { buddy_shortcuts_page_set_connected(state == BUDDY_PC_CONNECTED); }
static void tick(void) { buddy_shortcuts_page_tick(); }
static void sender(buddy_music_control_callback_t send) { buddy_shortcuts_page_set_sender(send); }
static const char *status(char *buffer, size_t size, bool home) { (void)buffer; (void)size; (void)home; return buddy_shortcuts_page_status(); }

static void icon(buddy_icon_pen_t *pen)
{
    int r = pen->size / 12;
    buddy_icon_box(pen, 14, 14, 32, 32, r); buddy_icon_box(pen, 54, 14, 32, 32, r);
    buddy_icon_box(pen, 14, 54, 32, 32, r); buddy_icon_box(pen, 54, 54, 32, 32, r);
}

const buddy_app_def_t buddy_shortcuts_app = {
    .id = BUDDY_APP_SHORTCUTS, .key = "shortcuts",
    .name = BT_SHORTCUTS, .short_name = BT_SHORTCUTS, .description = BT_YOUR_PC_AT_A_TAP,
    .sizes = BUDDY_APP_SIZE_ALL,
    .icon = icon,
    .create = create, .show = show, .update = update, .connection = connection, .tick = tick, .sender = sender,
    .status = status,
};
