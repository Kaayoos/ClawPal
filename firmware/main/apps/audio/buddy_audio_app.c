/* Audio: every app's volume on the PC, as faders. The page is buddy_audio_page.c. */
#include "buddy_app.h"
#include "buddy_ui_kit.h"
#include "buddy_audio_page.h"

static lv_obj_t *page;

static lv_obj_t *create(lv_obj_t *screen) { page = buddy_audio_page_create(screen); return page; }
static void show(bool shown) { kit_visible(page, shown); }
static void update(const buddy_stats_t *stats) { buddy_audio_page_update(stats); }
static void connection(buddy_connection_state_t state) { buddy_audio_page_set_connected(state == BUDDY_PC_CONNECTED); }
static void sender(buddy_music_control_callback_t send) { buddy_audio_page_set_sender(send); }
static const char *status(char *buffer, size_t size, bool home) { (void)buffer; (void)size; (void)home; return buddy_audio_page_status(); }

/* Three faders at different levels, the mixer's own mark. */
static void icon(buddy_icon_pen_t *pen)
{
    buddy_icon_line(pen, 26, 14, 26, 86); buddy_icon_line(pen, 50, 14, 50, 86); buddy_icon_line(pen, 74, 14, 74, 86);
    pen->rect.bg_opa = LV_OPA_COVER; pen->rect.bg_color = pen->line.color;
    int r = pen->size / 16;
    buddy_icon_box(pen, 16, 54, 20, 14, r); buddy_icon_box(pen, 40, 24, 20, 14, r); buddy_icon_box(pen, 64, 64, 20, 14, r);
}

const buddy_app_def_t buddy_audio_app = {
    .id = BUDDY_APP_AUDIO, .key = "audio",
    .name = BT_AUDIO, .short_name = BT_AUDIO, .description = BT_EVERY_APP_S_VOLUME,
    .sizes = BUDDY_APP_SIZE_ALL,
    .icon = icon,
    .create = create, .show = show, .update = update, .connection = connection, .sender = sender,
    .status = status,
};
