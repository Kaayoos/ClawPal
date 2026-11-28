/* Printer: the PC's 3D printers and their prints, opening by itself while one prints, with a
 * full-screen alert when a watched print finishes, fails or pauses. The page is
 * buddy_printer_page.c; this file is its entry and its alert. */
#include "buddy_app.h"
#include "buddy_ui_kit.h"
#include "buddy_theme.h"
#include "buddy_alert_scene.h"
#include "buddy_printer_page.h"
#include "buddy_printer_watch.h"
#include "buddy_printer_app.h"
#include <stdio.h>

#define C_ACCENT   BUDDY_COLOR_ACCENT
#define C_WARNING  BUDDY_COLOR_WARNING
/* Below a task waiting for an answer, which matters more than a print. */
#define ALERT_URGENCY 1

static struct {
    lv_obj_t *screen, *page;
    /* A print that finished, failed or paused: the printer's id while it shows, 0 otherwise. */
    kit_prompt_t alert;
    buddy_print_watch_t watch;
    buddy_print_alert_t alert_kind, pending_alert;
    unsigned pending_index;
    uint8_t alert_id, alert_state;
} pa;

static lv_obj_t *create(lv_obj_t *screen)
{
    pa.screen = screen;
    pa.page = buddy_printer_page_create(screen);
    return pa.page;
}

static void show(bool shown) { kit_visible(pa.page, shown); }

/* ---- The print alert: a print the display watched finished, failed or paused ---- */

static void hide_alert(void)
{
    if (!pa.alert_id) return;
    pa.alert_id = 0;
    pa.alert_kind = BUDDY_PRINT_ALERT_NONE;
    kit_visible(pa.alert.page, false);
    buddy_ui_alert_hidden(pa.alert.page);
}

static void alert_clicked(lv_event_t *event)
{
    bool show = lv_event_get_user_data(event) != NULL;
    uint8_t id = pa.alert_id;
    hide_alert();
    if (!show || !buddy_ui_app_enabled(BUDDY_APP_PRINTER)) return;
    buddy_printer_page_show(id);
    buddy_ui_select_app(BUDDY_APP_PRINTER);
}

/* A new alert replaces the one on screen; it leaves by a tap, or once its printer starts
 * another print or drops off the PC's list. Nothing here reaches the PC or the printer. */
static void refresh_alert(buddy_print_alert_t alert, unsigned index)
{
    const buddy_app_env_t *env = buddy_ui_env();
    const buddy_printers_t *printers = &env->stats->printers;
    if (alert == BUDDY_PRINT_ALERT_NONE || index >= printers->count || env->connection == BUDDY_PROVISIONING) {
        if (!pa.alert_id) return;
        const buddy_printer_t *current = NULL;
        for (unsigned i = 0; printers->present && i < printers->count; ++i)
            if (printers->items[i].id == pa.alert_id) current = &printers->items[i];
        if (!current || env->connection == BUDDY_PROVISIONING ||
            (current->state != pa.alert_state && buddy_print_active(current->state))) hide_alert();
        return;
    }
    const buddy_printer_t *p = &printers->items[index];
    if (!pa.alert.page) kit_prompt_create(&pa.alert, pa.screen, alert_clicked);
    pa.alert_id = p->id;
    pa.alert_kind = alert;
    pa.alert_state = p->state;
    bool finished = alert == BUDDY_PRINT_ALERT_FINISHED, failed = alert == BUDDY_PRINT_ALERT_FAILED;
    uint32_t ink = finished ? C_ACCENT : C_WARNING;
    kit_visible(pa.alert.logo, false);
    lv_label_set_text(pa.alert.eyebrow, BT(finished ? BT_PRINT_FINISHED_TITLE : failed ? BT_PRINT_FAILED_TITLE : BT_PRINT_PAUSED_TITLE));
    lv_obj_set_style_text_color(pa.alert.eyebrow, kit_color(ink), 0);
    lv_label_set_text(pa.alert.title, p->file[0] ? p->file : p->name);
    lv_label_set_text(pa.alert.body, BT(finished ? BT_PRINT_FINISHED_BODY : failed ? BT_PRINT_FAILED_BODY :
        p->reason == BUDDY_PRINT_REASON_FILAMENT ? BT_PRINT_FILAMENT_BODY : p->reason == BUDDY_PRINT_REASON_ERROR ? BT_PRINT_ERROR_BODY : BT_PRINT_PAUSED_BODY));
    pa.alert.rows = 0;
    kit_prompt_row(&pa.alert, BT(BT_PRINTER), p->name);
    if (!finished) {
        char value[16];
        snprintf(value, sizeof(value), "%u%%", (unsigned)p->progress);
        kit_prompt_row(&pa.alert, BT(BT_PRINT_PROGRESS_LABEL), value);
        kit_prompt_row(&pa.alert, BT(BT_PRINT_CODE_LABEL), p->error);
    }
    lv_label_set_text(pa.alert.secondary_label, BT(BT_CLOSE));
    lv_label_set_text(pa.alert.primary_label, BT(BT_PRINT_SHOW_PRINTER));
    kit_prompt_primary(pa.alert.primary, pa.alert.primary_label, C_ACCENT);
    buddy_alert_scene_set(pa.alert.scene, BUDDY_ALERT_SCENE_PRINTER, ink, p);
    kit_prompt_layout(&pa.alert, false);
    kit_visible(pa.alert.page, true);
    buddy_ui_alert_shown(pa.alert.page, ALERT_URGENCY, finished ? BUDDY_MASCOT_HAPPY : failed ? BUDDY_MASCOT_ERROR : BUDDY_MASCOT_THINKING);
}

/* Each frame feeds the watch; what it saw is shown once the shell has settled the open app. */
static void update(const buddy_stats_t *stats)
{
    pa.pending_index = 0;
    pa.pending_alert = buddy_print_watch_update(&pa.watch, &stats->printers, &pa.pending_index);
    buddy_printer_page_update(&stats->printers, true);
}

static void update_late(void)
{
    refresh_alert(buddy_ui_app_enabled(BUDDY_APP_PRINTER) ? pa.pending_alert : BUDDY_PRINT_ALERT_NONE, pa.pending_index);
}

static void connection(buddy_connection_state_t state)
{
    buddy_printer_page_update(NULL, state == BUDDY_PC_CONNECTED && buddy_ui_env()->have_stats);
    if (state == BUDDY_PROVISIONING) hide_alert();
}

static void settings(const buddy_settings_t *settings, bool enabled)
{
    (void)settings;
    if (!enabled) hide_alert();
}

static const char *status(char *buffer, size_t size, bool home)
{
    (void)buffer; (void)size; (void)home;
    return buddy_printer_page_status();
}

/* The PC reports at least one printer, so the Printer app has something to show. */
static bool offered(void)
{
    const buddy_app_env_t *env = buddy_ui_env();
    return env->have_stats && env->stats->printers.present && env->stats->printers.count > 0;
}

/* A print is being prepared, printed or is paused on some printer. */
static bool wants_screen(void)
{
    const buddy_app_env_t *env = buddy_ui_env();
    if (!env->have_stats || !env->stats->printers.present) return false;
    for (unsigned i = 0; i < env->stats->printers.count; ++i) if (buddy_print_active(env->stats->printers.items[i].state)) return true;
    return false;
}

static bool auto_open(const buddy_stats_t *stats) { return stats->auto_open_printer; }

unsigned buddy_printer_app_alert(void) { return pa.alert_id ? (unsigned)pa.alert_kind : 0; }

/* A printer: the frame, the gantry with its nozzle and a part growing on the bed. */
static void icon(buddy_icon_pen_t *pen)
{
    int size = pen->size;
    buddy_icon_box(pen, 12, 10, 76, 80, size / 12);
    buddy_icon_line(pen, 12, 30, 88, 30); buddy_icon_line(pen, 44, 30, 44, 44); buddy_icon_line(pen, 56, 30, 56, 44);
    buddy_icon_line(pen, 44, 44, 50, 52); buddy_icon_line(pen, 56, 44, 50, 52); buddy_icon_line(pen, 26, 78, 74, 78);
    pen->rect.bg_opa = LV_OPA_COVER; pen->rect.bg_color = pen->line.color;
    buddy_icon_box(pen, 40, 64, 20, 14, size / 24);
}

const buddy_app_def_t buddy_printer_app = {
    .id = BUDDY_APP_PRINTER, .key = "printer",
    .name = BT_PRINTER, .short_name = BT_PRINTER, .description = BT_YOUR_PRINTS_AT_A_GLANCE,
    .sizes = BUDDY_APP_SIZE_ALL, .auto_rank = 3,
    .icon = icon,
    .create = create, .show = show,
    .update = update, .update_late = update_late, .connection = connection, .settings = settings,
    .status = status, .offered = offered, .wants_screen = wants_screen, .auto_open = auto_open,
};
