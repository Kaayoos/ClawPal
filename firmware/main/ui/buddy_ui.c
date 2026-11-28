/* The display's shell: it builds every app's page from the app list (buddy_apps.c), shows the one
 * that is open, and owns what all apps share: the footer with Apps and Home, the Apps menu, the
 * dim and wake handling, the crab's heartbeat, the start screen, apps opening by themselves, and
 * the approval and install screens. Apps never appear here by name; see ui/buddy_app.h. */
#include "buddy_weather_units.h"
#include "buddy_theme.h"
#include "buddy_language_fonts.h"
#define BUDDY_LANGUAGE_LVGL
#include "buddy_language.h"
#include "buddy_ui.h"
#include "board.h"
#include "buddy_display_power.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lvgl.h"
#include "esp_log.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "buddy_mascot.h"
#include "buddy_ui_motion.h"
#include "buddy_app_icons.h"
#include "buddy_alert_scene.h"
#include "buddy_ui_kit.h"
#include "buddy_app.h"

#define C_BG       BUDDY_COLOR_BG
#define C_PRESSED  BUDDY_COLOR_PRESSED
#define C_TEXT     BUDDY_COLOR_TEXT
#define C_MUTED    BUDDY_COLOR_MUTED
#define C_RULE     BUDDY_COLOR_RULE
#define C_ACCENT   BUDDY_COLOR_ACCENT
#define C_WARNING  BUDDY_COLOR_WARNING
#define CLOCK_DELAY_MS 30000U
#define TOUCH_WAKE_POLL_MS 40U
#define BACKLIGHT_RETRY_MS 1000U
#define CONFIRM_TIMEOUT_MS 60000U
#define INSTALL_FAILURE_MS 12000U
#define APP_TRANSITION_MS 1000U

static struct {
    lv_obj_t *screen;
    lv_obj_t *dim_overlay, *about_page, *about_version;
    /* Cased looks: the frame around every surface and the rail along the bottom. */
    lv_obj_t *case_frame, *rail;
    /* The apps that fit this screen, in the list's order, and each one's page by number. */
    const buddy_app_def_t *apps[BUDDY_APPS_MAX];
    unsigned app_count;
    lv_obj_t *pages[BUDDY_APPS_MAX];
    /* Apps that open by themselves, first to last. */
    const buddy_app_def_t *auto_order[BUDDY_APPS_MAX];
    unsigned auto_count;
    /* The time and date as the header shows them; apps read them through buddy_ui_env(). */
    char time_text[32], date_text[128];
    buddy_weather_t weather;
    lv_obj_t *chooser, *chooser_title, *app_rows[BUDDY_APPS_MAX], *app_names[BUDDY_APPS_MAX], *app_description[BUDDY_APPS_MAX];
    bool tiles_made, tile_held;
    lv_obj_t *apps_button, *apps_text, *nav_button;
    /* An app's pill in the footer while another app is open (the running Timer). */
    lv_obj_t *chip;
    const buddy_app_def_t *chip_app;
    lv_obj_t *app_transition, *transition_image;
    lv_obj_t *footer, *nav_text, *details_button, *details_text;
    lv_obj_t *startup, *startup_mascot;
    lv_img_dsc_t startup_frame;
    uint8_t *startup_pixels; /* The doubled crab, in PSRAM; NULL when the theme has none. */
    buddy_mascot_state_t mascot_state;
    uint32_t mascot_started, startup_started, happy_started;
    buddy_app_t active_app;
    buddy_mascot_state_t transition_mascot;
    uint32_t transition_started;
    bool offline_automatic, offline_handled, menu_open, transition_active;
    /* The open app opened by itself; it may close by itself too. */
    bool active_automatic;
    bool pc_launch_pending;
    uint64_t pc_launch_sequence;
    bool screen_dimmed, screen_off, night_hours, wake_touch_active;
    bool backlight_attempted, backlight_target_off;
    uint32_t last_touch_tick, power_tick, idle_ms, backlight_attempt_tick;
    /* Opening by itself, by app number: whether it wanted the screen last frame, and an open
     * waiting for the moment the open app allows it. */
    bool auto_seen[BUDDY_APPS_MAX], auto_pending[BUDDY_APPS_MAX];
    buddy_music_control_callback_t music_control_callback;
    buddy_confirm_callback_t confirm_callback;
    buddy_confirm_action_t confirm_action;
    uint32_t confirm_started;
    char confirm_detail[BUDDY_CONFIRM_DETAIL_SIZE], install_detail[BUDDY_CONFIRM_DETAIL_SIZE];
    /* The approval prompt. */
    kit_prompt_t confirm;
    /* Alerts the apps raise over everything, by urgency (buddy_ui_alert_shown). */
    struct { lv_obj_t *page; unsigned urgency; buddy_mascot_state_t mascot; } alerts[4];
    unsigned alert_count;
    /* A Wi-Fi firmware install in progress. */
    lv_obj_t *install_page, *install_title, *install_version, *install_track, *install_fill, *install_mascot;
    lv_obj_t *install_percent, *install_stage_label, *install_note;
    int install_crab; /* 96 for the doubled crab, 48 for the original on small screens */
    int install_stage_y;
    buddy_install_stage_t install_stage;
    uint32_t install_tick;
    lv_timer_t *overlay_timer;
    /* The PC reported it is locked or going to sleep. */
    bool pc_away;
    uint32_t away_tick;
    bool celebrating;
    buddy_stats_t stats;
    buddy_connection_state_t connection;
    char ssid[96], ip[48], message[192];
    bool have_stats;
    uint32_t last_stats_tick;
    lv_timer_t *history_timer, *mascot_timer;
} ui;

#define EACH_APP(def) for (unsigned app_i = 0; app_i < ui.app_count; ++app_i) for (const buddy_app_def_t *def = ui.apps[app_i]; def; def = NULL)

static void refresh_visibility(void);
static void refresh_display_power(void);
static void refresh_footer(void);
static void chooser_layout(void);
static void maybe_auto_app(void);
static bool music_connected(void);
static void refresh_app_cards(void);
static void animate_destination(void);
static void raise_overlays(void);

/* A PC that is connected and not locked or asleep. */
static bool pc_live(void)
{
    return ui.connection == BUDDY_PC_CONNECTED && !ui.pc_away;
}

static void dismiss_startup(void)
{
    if (!ui.startup) return;
    lv_obj_del(ui.startup);
    ui.startup = NULL;
    ui.startup_mascot = NULL;
    lv_img_cache_invalidate_src(&ui.startup_frame);
}

static buddy_settings_t view_settings = {.apps_off = "printer,pins", .offline_app = "clock", .weather_enabled = true, .dim_behavior = 1, .dim_after_seconds = 60, .dim_brightness = 40, .night_enabled = true, .night_start = 1, .night_end = 10};

const buddy_app_env_t *buddy_ui_env(void)
{
    static buddy_app_env_t env;
    env = (buddy_app_env_t){ .connection = ui.connection, .have_stats = ui.have_stats, .pc_away = ui.pc_away,
        .menu_open = ui.menu_open, .startup = ui.startup != NULL, .active_app = ui.active_app, .opened_offline = ui.offline_automatic,
        .last_stats_tick = ui.last_stats_tick, .stats = &ui.stats, .settings = &view_settings, .weather = &ui.weather,
        .time_text = ui.time_text, .date_text = ui.date_text, .ssid = ui.ssid, .ip = ui.ip, .message = ui.message,
        .send = ui.music_control_callback };
    return &env;
}
bool buddy_ui_pc_fresh(void) { return music_connected(); }

static const buddy_app_def_t *made(unsigned id)
{
    for (unsigned i = 0; i < ui.app_count; ++i) if (ui.apps[i]->id == id) return ui.apps[i];
    return NULL;
}

static const buddy_app_def_t *active_def(void) { return made(ui.active_app); }

/* Home's footer button opens this app while Home is open. */
static const buddy_app_def_t *from_home_app(void)
{
    EACH_APP(def) if (def->flags & BUDDY_APP_FROM_HOME) return def;
    return NULL;
}

/* The app the display shows while it waits for Wi-Fi setup. */
static buddy_app_t setup_app(void)
{
    EACH_APP(def) if (def->flags & BUDDY_APP_SETUP) return (buddy_app_t)def->id;
    return BUDDY_APP_HOME;
}

static bool app_enabled(buddy_app_t app)
{
    const buddy_app_def_t *def = made(app);
    return def && ((def->flags & BUDDY_APP_ALWAYS) || buddy_settings_app_on(&view_settings, def->key));
}
bool buddy_ui_app_enabled(unsigned id) { return app_enabled((buddy_app_t)id); }

/* The app chosen for while the PC is away, or Home when it is off or cannot be shown then. */
static buddy_app_t offline_app(const buddy_settings_t *settings)
{
    const buddy_app_def_t *def = buddy_apps_find_key(settings->offline_app);
    if (!def || !(def->flags & BUDDY_APP_OFFLINE) || !made(def->id) || !buddy_settings_app_on(settings, def->key)) return BUDDY_APP_HOME;
    return (buddy_app_t)def->id;
}

bool buddy_ui_screen_held(void)
{
    EACH_APP(def) if (def->holds_screen && def->holds_screen()) return true;
    return false;
}

/* Whether the app may open by itself over the one that is open now. */
static bool may_open_over(const buddy_app_def_t *def)
{
    const buddy_app_def_t *open = active_def();
    return (open && (open->flags & BUDDY_APP_YIELDS) && open->id != def->id) || ui.offline_automatic;
}

/* Drops waiting opens from this rank on (0: all of them). */
static void clear_pending(unsigned from_rank)
{
    for (unsigned k = 0; k < ui.auto_count; ++k)
        if (ui.auto_order[k]->auto_rank >= from_rank) ui.auto_pending[ui.auto_order[k]->id] = false;
}

/* Hands the screen to the first app that wants it and may open by itself, or to Home. */
static buddy_app_t preferred_connected_app(void)
{
    for (unsigned k = 0; k < ui.auto_count; ++k) {
        const buddy_app_def_t *def = ui.auto_order[k];
        if (def->auto_open(&ui.stats) && def->wants_screen() && app_enabled((buddy_app_t)def->id)) return (buddy_app_t)def->id;
    }
    return BUDDY_APP_HOME;
}

static void close_about(lv_event_t *event)
{
    (void)event;
    kit_visible(ui.about_page, false);
}

static void open_about(lv_event_t *event)
{
    (void)event;
    if (ui.active_app != BUDDY_APP_HOME || ui.menu_open || ui.startup) return;
    if (!ui.about_page) {
        ui.about_page = kit_box(ui.screen, 0, 0, BOARD_DISPLAY_WIDTH, BOARD_DISPLAY_HEIGHT);
        lv_obj_add_flag(ui.about_page, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(ui.about_page, kit_color(C_BG), 0);
        lv_obj_set_style_bg_opa(ui.about_page, LV_OPA_COVER, 0);
        kit_text(ui.about_page, BT(BT_ABOUT_CLAWPAL), 32, 30, 610, &buddy_language_font_32, C_TEXT);
        kit_text(ui.about_page, BT(BT_CREATED_BY_MINIMALPULSE), 32, 86, 710, &buddy_language_font_24, C_ACCENT);
        kit_text(ui.about_page, "minimalpulse.com", 32, 123, 710, &buddy_language_font_20, C_TEXT);
        ui.about_version = kit_text(ui.about_page, "", 32, 161, 710, &buddy_language_font_16, C_MUTED);
        lv_obj_t *credit = kit_text(ui.about_page, BT(BT_ABOUT_LEGAL), 32, 210, 725, &buddy_language_font_16, C_MUTED);
        lv_label_set_long_mode(credit, LV_LABEL_LONG_WRAP);
        lv_obj_set_height(credit, 174);
        lv_obj_t *source_link=kit_text(ui.about_page, "github.com/Kaayoos/clawpal", 32, 402, 580, &buddy_language_font_16, C_ACCENT);
        lv_obj_t *close = kit_box(ui.about_page, 628, 414, 142, 50);
        lv_obj_add_flag(close, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(close, kit_color(C_PRESSED), 0);
        lv_obj_set_style_bg_opa(close, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(close, buddy_theme_round(8), 0);
        kit_text(close, BT(BT_ABOUT_CLOSE), 16, 14, 112, &buddy_language_font_16, C_ACCENT);
        lv_obj_add_event_cb(close, close_about, LV_EVENT_CLICKED, NULL);
        if(CLAWPAL_EXPERIMENTAL)kit_text(ui.about_page,BT(BT_EXPERIMENTAL_HARDWARE),32,190,BOARD_DISPLAY_WIDTH-64,&buddy_language_font_14,C_WARNING);
        if(BOARD_DISPLAY_WIDTH<800){
            lv_obj_add_flag(ui.about_page,LV_OBJ_FLAG_SCROLLABLE);lv_obj_set_scroll_dir(ui.about_page,LV_DIR_VER);
            for(uint32_t i=0;i<lv_obj_get_child_cnt(ui.about_page);++i){lv_obj_t *o=lv_obj_get_child(ui.about_page,i);if(lv_obj_check_type(o,&lv_label_class)){lv_obj_set_x(o,12);lv_obj_set_width(o,BOARD_DISPLAY_WIDTH-24);lv_obj_set_style_text_font(o,&buddy_language_font_16,0);}}
            lv_obj_set_height(credit,LV_SIZE_CONTENT);lv_obj_set_y(credit,228);lv_obj_update_layout(ui.about_page);
            int end=lv_obj_get_y(credit)+lv_obj_get_height(credit)+20;lv_obj_set_y(source_link,end);lv_obj_set_pos(close,BOARD_DISPLAY_WIDTH-154,end+40);
        }
        buddy_theme_type(ui.about_page);
    }
    char version[80];
    snprintf(version, sizeof(version), "ClawPal %s", esp_app_get_description()->version);
    lv_label_set_text(ui.about_version, version);
    kit_visible(ui.about_page, true);
    lv_obj_move_foreground(ui.about_page);
    // The case frames every surface; the wake/dim overlay stays above it all.
    if (ui.case_frame) lv_obj_move_foreground(ui.case_frame);
    lv_obj_move_foreground(ui.dim_overlay);
}

static void refresh_display_power(void)
{
    if (!ui.dim_overlay) return;
    /* LVGL 8.4 records pressed input before hit-testing, including empty space.
     * Read the timestamp directly so tick interrupts cannot look like touches. */
    lv_disp_t *display = lv_obj_get_disp(ui.screen);
    uint32_t touched = display->last_activity_time;
    uint32_t now = lv_tick_get();
    uint32_t elapsed = now - ui.power_tick;
    ui.power_tick = now;
    bool connected = pc_live();
    if ((connected && view_settings.dim_behavior != 2) || touched != ui.last_touch_tick || ui.wake_touch_active ||
        ui.confirm_action != BUDDY_CONFIRM_NONE || ui.alert_count || ui.install_stage != BUDDY_INSTALL_NONE) {
        ui.idle_ms = 0;
    } else {
        /* Saturation prevents a long unattended run from waking at tick wrap. */
        uint32_t remaining = 3600000U - ui.idle_ms;
        ui.idle_ms += elapsed < remaining ? elapsed : remaining;
    }
    ui.last_touch_tick = touched;
    buddy_display_mode_t mode = BUDDY_POWER_MODE(connected, ui.night_hours, ui.idle_ms, view_settings.dim_behavior, (uint32_t)view_settings.dim_after_seconds * 1000U);
    bool off = mode == BUDDY_DISPLAY_OFF;
    if (off != ui.screen_off && (!ui.backlight_attempted || off != ui.backlight_target_off ||
        lv_tick_elaps(ui.backlight_attempt_tick) >= BACKLIGHT_RETRY_MS)) {
        ui.backlight_attempted = true;
        ui.backlight_target_off = off;
        ui.backlight_attempt_tick = now;
        esp_err_t error = board_set_backlight(!off);
        if (error == ESP_OK) ui.screen_off = off;
        else ESP_LOGW("display_power", "Backlight update failed: %s", esp_err_to_name(error));
    }
    ui.screen_dimmed = mode == BUDDY_DISPLAY_DIM;
    lv_opa_t shade = off ? LV_OPA_COVER : ui.screen_dimmed ? (lv_opa_t)((100U - view_settings.dim_brightness) * 255U / 100U) : LV_OPA_TRANSP;
    if (lv_obj_get_style_bg_opa(ui.dim_overlay, 0) != shade)
        lv_obj_set_style_bg_opa(ui.dim_overlay, shade, 0);

    /* A dark screen's first press only wakes it. Retain a transparent shield
     * through release so that press cannot trigger an unseen control. */
    bool shield = off || ui.screen_off || ui.wake_touch_active;
    if (shield != lv_obj_has_flag(ui.dim_overlay, LV_OBJ_FLAG_CLICKABLE)) {
        if (shield) lv_obj_add_flag(ui.dim_overlay, LV_OBJ_FLAG_CLICKABLE);
        else lv_obj_clear_flag(ui.dim_overlay, LV_OBJ_FLAG_CLICKABLE);
    }
    bool show = shade != LV_OPA_TRANSP || shield;
    if (show == lv_obj_has_flag(ui.dim_overlay, LV_OBJ_FLAG_HIDDEN))
        kit_visible(ui.dim_overlay, show);
    /* Pages that do work only while someone looks at them hear when that changes (Pins decodes). */
    EACH_APP(def) if (def->seen) def->seen(def->id == ui.active_app && !ui.menu_open && !ui.screen_off);
}

static void wake_screen(lv_event_t *event)
{
    lv_event_code_t code = lv_event_get_code(event);
    if (code == LV_EVENT_PRESSED) {
        ui.wake_touch_active = true;
        ui.idle_ms = 0;
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        ui.wake_touch_active = false;
        ui.idle_ms = 0;
        ui.power_tick = lv_tick_get();
    } else return;
    refresh_display_power();
}

static void touch_wake_tick(lv_timer_t *timer)
{
    (void)timer;
    refresh_display_power();
}

static void set_string(char *dest, size_t size, const char *src)
{
    snprintf(dest, size, "%s", src ? src : "");
}

/* A button on the case's rail: dark ink on the orange or, while its view is open, a black tab
 * joined to the screen above it, the way the PC app marks the page you are on. */
static void rail_button(lv_obj_t *button, lv_obj_t *caption, bool tab)
{
    lv_obj_set_style_bg_color(button, kit_color(C_BG), 0);
    lv_obj_set_style_bg_opa(button, tab ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    for (uint32_t i = 0; i < lv_obj_get_child_cnt(button); ++i) {
        lv_obj_t *child = lv_obj_get_child(button, i);
        if (child == caption) lv_obj_set_style_text_color(child, kit_color(tab ? C_TEXT : BUDDY_COLOR_FRAME_INK), 0);
        else lv_obj_set_style_bg_color(child, kit_color(tab ? C_ACCENT : BUDDY_COLOR_FRAME_INK), 0);
    }
}

/* The Apps menu is a launcher grid: five tiles across on the wide screen and four on the
 * others, so all ten fit without scrolling. The smallest screen drops the heading. */
typedef struct { int columns, margin, gap, top, width, height, icon, pad; } chooser_grid_t;

static chooser_grid_t chooser_grid(void)
{
    chooser_grid_t grid = BOARD_DISPLAY_WIDTH >= 800 ? (chooser_grid_t){ 5, 28, 8, 76, 0, 166, 48, 11 } :
        BOARD_DISPLAY_HEIGHT < 400 ? (chooser_grid_t){ 4, 6, 4, 6, 0, 58, 28, 6 } : (chooser_grid_t){ 4, 10, 6, 52, 0, 120, 32, 8 };
    grid.width = (BOARD_DISPLAY_WIDTH - 2 * grid.margin - (grid.columns - 1) * grid.gap) / grid.columns;
    return grid;
}

static void refresh_app_cards(void)
{
    if (!ui.tiles_made || !ui.menu_open) return;
    char value[96];
    EACH_APP(def)
        if (ui.app_description[def->id] && def->status) kit_set_label(ui.app_description[def->id], def->status(value, sizeof(value), false));
}

static buddy_mascot_state_t mascot_state(void)
{
    if (ui.startup) return BUDDY_MASCOT_HAPPY;
    /* The crab carries updates in, celebrates the restart and frowns at a failure. */
    if (ui.install_stage == BUDDY_INSTALL_FAILED) return BUDDY_MASCOT_ERROR;
    if (ui.install_stage == BUDDY_INSTALL_RESTARTING) return BUDDY_MASCOT_HAPPY;
    if (ui.install_stage != BUDDY_INSTALL_NONE) return BUDDY_MASCOT_CARRYING;
    if (ui.confirm_action != BUDDY_CONFIRM_NONE)
        return ui.confirm_action == BUDDY_CONFIRM_FIRMWARE ? BUDDY_MASCOT_CARRYING : BUDDY_MASCOT_THINKING;
    /* The most urgent app alert on screen sets the mood. */
    if (ui.alert_count) {
        unsigned top = 0;
        for (unsigned i = 1; i < ui.alert_count; ++i) if (ui.alerts[i].urgency > ui.alerts[top].urgency) top = i;
        return ui.alerts[top].mascot;
    }
    if (ui.transition_active) return ui.transition_mascot;
    /* The open app picks its crab's mood; the crab naps with the PC unless the app says otherwise. */
    const buddy_app_def_t *def = active_def();
    if (def && def->mascot) {
        buddy_mascot_state_t state = def->mascot();
        if (state != BUDDY_MASCOT_STATE_COUNT) return state;
    }
    if (ui.pc_away) return BUDDY_MASCOT_SLEEPING;
    if (ui.connection == BUDDY_PC_CONNECTED) {
        if (!ui.have_stats) return BUDDY_MASCOT_WORKING;
        if (ui.celebrating && lv_tick_elaps(ui.happy_started) < 1200)
            return BUDDY_MASCOT_HAPPY;
        ui.celebrating = false;
        return BUDDY_MASCOT_IDLE;
    }
    if (ui.connection == BUDDY_PROVISIONING) return BUDDY_MASCOT_ERROR;
    return ui.connection == BUDDY_WIFI_CONNECTING ? BUDDY_MASCOT_WORKING : BUDDY_MASCOT_THINKING;
}

/* The large crab of whichever overlay is on top, if it has one. */
static lv_obj_t *overlay_mascot(void)
{
    if (ui.install_stage != BUDDY_INSTALL_NONE) return ui.install_crab == 96 ? ui.install_mascot : NULL;
    /* Prompts show a pixel picture instead of a crab. */
    return NULL;
}

/* LVGL's indexed decoder reads by line, so avoid transformed indexed images.
 * An exact 2x nibble expansion preserves pixels and alpha without extra flash. */
static void update_large_frame(const lv_img_dsc_t *source)
{
    uint8_t *target = ui.startup_pixels;
    if (!target) return;
    memcpy(target, source->data, 64); /* Original BGRA palette. */
    for (unsigned y = 0; y < 48; ++y) {
        uint8_t *row = target + 64 + y * 2 * 48;
        for (unsigned x = 0; x < 24; ++x) {
            uint8_t pair = source->data[64 + y * 24 + x];
            row[x * 2] = (pair & 0xf0) | (pair >> 4);
            row[x * 2 + 1] = (pair & 0x0f) | (pair << 4);
        }
        memcpy(row + 48, row, 48);
    }
    lv_img_cache_invalidate_src(&ui.startup_frame);
    const buddy_app_def_t *def = active_def();
    lv_obj_t *crab = def && def->crab ? def->crab() : NULL;
    lv_obj_t *target_image = ui.startup_mascot ? ui.startup_mascot : overlay_mascot() ? overlay_mascot() :
        crab ? crab : ui.transition_image;
    lv_img_set_src(target_image, &ui.startup_frame);
    lv_obj_invalidate(target_image);
}

static void feed_mascot(void);

/* The UI heartbeat: timers, pending commands, live indicators and, when the theme has one, the crab. */
static void mascot_tick(lv_timer_t *timer)
{
    (void)timer;
    EACH_APP(def) if (def->tick) def->tick();
    if (ui.startup && lv_tick_elaps(ui.startup_started) >= 2000) {
        dismiss_startup();
    }
    if (ui.transition_active && lv_tick_elaps(ui.transition_started) >= APP_TRANSITION_MS) {
        ui.transition_active = false;
        refresh_visibility();
    }
    maybe_auto_app();
    EACH_APP(def) if (def->animate) def->animate();
    refresh_app_cards();
    /* The approval's time runs out visibly. */
    if (ui.confirm_action != BUDDY_CONFIRM_NONE && ui.confirm.countdown) {
        uint32_t elapsed = lv_tick_elaps(ui.confirm_started), left = elapsed >= CONFIRM_TIMEOUT_MS ? 0 : CONFIRM_TIMEOUT_MS - elapsed;
        lv_obj_set_width(ui.confirm.countdown, (lv_coord_t)((int64_t)lv_obj_get_width(ui.confirm.track) * left / CONFIRM_TIMEOUT_MS));
    }
    if (buddy_theme_has_mascot()) feed_mascot();
}

/* Hands the current crab frame to whichever crab is on screen. */
static void feed_mascot(void)
{
    buddy_mascot_state_t state = mascot_state();
    if (state != ui.mascot_state) {
        ui.mascot_state = state;
        ui.mascot_started = lv_tick_get();
    }
    unsigned frame = (lv_tick_elaps(ui.mascot_started) / BUDDY_MASCOT_FRAME_MS) % BUDDY_MASCOT_FRAME_COUNT;
    const buddy_app_def_t *def = active_def();
    if (def && def->crab_still && def->crab_still()) frame = 0;
    const lv_img_dsc_t *source = &buddy_mascot_frames[state][frame];
    if (def && def->small_crab && !ui.menu_open) def->small_crab(source);
    if (ui.install_stage != BUDDY_INSTALL_NONE && ui.install_crab == 48) lv_img_set_src(ui.install_mascot, source);
    if (ui.startup_mascot || overlay_mascot() || (!ui.menu_open && ((def && def->crab) || ui.transition_active)))
        update_large_frame(source);
}

/* Whether the open app's crab hops in at the foot of its page (the shell's own crab). */
static bool shell_hop(const buddy_app_def_t *def)
{
    lv_obj_t *actor = NULL; int rest = 0; buddy_mascot_state_t mood;
    return def && def->hop && def->hop(&actor, &rest, &mood) && !actor;
}

static void refresh_visibility(void)
{
    const bool need_setup = ui.connection == BUDDY_PROVISIONING;
    const buddy_app_def_t *active = active_def(), *partner = from_home_app();
    EACH_APP(def) if (def->show) def->show(def->id == ui.active_app && !ui.menu_open);
    kit_visible(ui.chooser, ui.menu_open);
    kit_visible(ui.nav_button, !ui.menu_open && !need_setup && (ui.active_app != BUDDY_APP_HOME || (partner && app_enabled((buddy_app_t)partner->id))));
    bool on = false;
    const char *button = active && active->footer_button ? active->footer_button(&on) : NULL;
    kit_visible(ui.details_button, button && !ui.menu_open && !need_setup);
    kit_visible(ui.app_transition, shell_hop(active) && !ui.menu_open && ui.transition_active && !need_setup && !ui.startup);
    lv_label_set_text(ui.nav_text, ui.active_app == BUDDY_APP_HOME && partner ? buddy_app_title(partner, false) : BT(BT_HOME));
    if (button) lv_label_set_text(ui.details_text, button);
    lv_label_set_text(ui.apps_text, ui.menu_open ? BT(BT_CLOSE) : BT(BT_APPS));
    if (buddy_theme_case()) {
        rail_button(ui.apps_button, ui.apps_text, ui.menu_open);
        rail_button(ui.details_button, ui.details_text, on);
    } else lv_obj_set_style_text_color(ui.apps_text, kit_color(need_setup ? C_MUTED : C_ACCENT), 0);
    lv_obj_set_style_opa(ui.apps_button, need_setup ? LV_OPA_50 : LV_OPA_COVER, 0);
    if (!ui.menu_open) for (unsigned i = 0; i < BUDDY_APPS_MAX; ++i) if (ui.app_rows[i]) buddy_ui_motion_cancel(ui.app_rows[i]);
    chooser_layout();
    refresh_app_cards();
    refresh_display_power();
}

/* Home leads, the enabled apps follow in the list's order; the open app wears an accent outline. */
static void chooser_layout(void)
{
    const chooser_grid_t grid = chooser_grid();
    unsigned position = 0;
    EACH_APP(def) {
        lv_obj_t *tile = ui.app_rows[def->id];
        bool shown = (def->flags & BUDDY_APP_ALWAYS) || (app_enabled((buddy_app_t)def->id) && (!def->offered || def->offered())),
            selected = def->id == ui.active_app;
        kit_visible(tile, shown);
        lv_obj_set_style_border_color(tile, kit_color(selected ? C_ACCENT : C_RULE), 0);
        lv_obj_set_style_border_width(tile, selected ? buddy_theme.border_w : buddy_theme.outlined_cards ? 1 : 0, 0);
        /* Square looks raise the open app's tile and underline it in orange, like a chosen swatch. */
        if (buddy_theme.square) lv_obj_set_style_bg_color(tile, kit_color(selected ? C_PRESSED : BUDDY_COLOR_SURFACE), 0);
        if (!shown) continue;
        lv_obj_set_pos(tile, grid.margin + (int)(position % grid.columns) * (grid.width + grid.gap),
                       grid.top + (int)(position / grid.columns) * (grid.height + grid.gap));
        ++position;
    }
    /* Ten tiles fill the wide screen; an eleventh peeks in below and the grid scrolls to it. */
    if (BOARD_DISPLAY_WIDTH >= 800) {
        bool scroll = position > 10;
        if (scroll != lv_obj_has_flag(ui.chooser, LV_OBJ_FLAG_SCROLLABLE)) {
            if (scroll) { lv_obj_add_flag(ui.chooser, LV_OBJ_FLAG_SCROLLABLE); lv_obj_set_scroll_dir(ui.chooser, LV_DIR_VER); }
            else { lv_obj_scroll_to_y(ui.chooser, 0, LV_ANIM_OFF); lv_obj_clear_flag(ui.chooser, LV_OBJ_FLAG_SCROLLABLE); }
        }
    }
}

static void refresh_footer(void)
{
    if (!ui.footer) return;
    char buf[128];
    const buddy_app_def_t *def = active_def();
    bool shortcut = ui.chip && ui.chip_app->chip(!ui.menu_open && !ui.startup && ui.active_app != ui.chip_app->id &&
        ui.connection != BUDDY_PROVISIONING);
    /* An app's own footer button (PC Monitor's Details) sits beside Apps and narrows the middle. */
    bool button = !ui.menu_open && def && def->footer_button;
    lv_obj_set_x(ui.footer, button ? 274 : 142);
    lv_obj_set_width(ui.footer, button ? (shortcut ? 132 : 344) : (shortcut ? 262 : 481));
    /* The footer's middle stays quiet. It speaks only when the open app has something to say:
     * the weather's source, limits waiting for an update, a PC reconnecting, or why the Clock
     * opened by itself. Home names the version only when asked to in the PC app. */
    buf[0] = '\0';
    unsigned flags = !ui.menu_open && def && def->footer ? def->footer(buf, sizeof(buf), shortcut) : 0;
    kit_set_label(ui.footer, buf);
    if(BOARD_DISPLAY_WIDTH<800){
        lv_obj_set_pos(ui.footer,104,BOARD_DISPLAY_HEIGHT-30);lv_obj_set_width(ui.footer,BOARD_DISPLAY_WIDTH-208);
        /* The smallest footer has room only for short hints: the menu's, Home's version, the lyrics' credit. */
        bool hint=BOARD_DISPLAY_HEIGHT>=400||ui.menu_open||(flags&BUDDY_FOOTER_SHORT);
        kit_visible(ui.footer,!button&&!shortcut&&hint);if(ui.chip)kit_visible(ui.chip,shortcut&&!button);
    }
    /* On the case's rail the footer speaks in the case's own dark ink. */
    lv_obj_set_style_text_color(ui.footer, kit_color(buddy_theme_case() ? BUDDY_COLOR_FRAME_INK :
        flags & BUDDY_FOOTER_WARNING ? C_WARNING : C_MUTED), 0);
}

static void mascot_set_y(void *obj, int32_t value)
{
    lv_obj_set_y(obj, (lv_coord_t)value);
}

static void animate_destination(void)
{
    EACH_APP(def) {
        if (!def->enter && ui.pages[def->id]) buddy_ui_motion_cancel(ui.pages[def->id]);
        if (def->settle) def->settle();
    }
    for (unsigned i = 0; i < BUDDY_APPS_MAX; ++i) if (ui.app_rows[i]) buddy_ui_motion_cancel(ui.app_rows[i]);
    if (ui.menu_open) {
        for (unsigned i = 0; i < BUDDY_APPS_MAX; ++i)
            if (ui.app_rows[i]) buddy_ui_motion_enter(ui.app_rows[i], 12, 180, (uint16_t)(i * 20U));
    } else {
        const buddy_app_def_t *def = active_def();
        if (def && def->enter) def->enter();
        else if (def && ui.pages[def->id]) buddy_ui_motion_enter(ui.pages[def->id], 8, 200, 0);
    }
}

/* Stops every crab still hopping in. */
static void stop_hops(void)
{
    EACH_APP(def) {
        lv_obj_t *actor = NULL; int rest = 0; buddy_mascot_state_t mood;
        if (def->hop && def->hop(&actor, &rest, &mood) && actor) lv_anim_del(actor, mascot_set_y);
    }
    lv_anim_del(ui.app_transition, mascot_set_y);
}

static void begin_app_transition(void)
{
    if (!buddy_theme.app_flourish) { ui.transition_active = false; return; }
    const buddy_app_def_t *def = active_def();
    lv_obj_t *actor = NULL;
    int end_y = BOARD_DISPLAY_WIDTH < 800 ? BOARD_DISPLAY_HEIGHT - 148 : 336;
    buddy_mascot_state_t mood = BUDDY_MASCOT_HAPPY;
    if (!def || !def->hop || !def->hop(&actor, &end_y, &mood)) {
        /* Apps with their own large crab show its first frame at once. */
        ui.transition_active = false;
        if (def && def->crab && !ui.startup) update_large_frame(&buddy_mascot_frames[mascot_state()][0]);
        return;
    }
    ui.transition_active = true;
    ui.transition_started = lv_tick_get();
    ui.transition_mascot = mood;
    ui.mascot_state = BUDDY_MASCOT_STATE_COUNT;
    if (!ui.startup) update_large_frame(&buddy_mascot_frames[ui.transition_mascot][0]);
    if (!actor) actor = ui.app_transition;
    stop_hops();
    lv_anim_t anim;
    lv_anim_init(&anim);
    lv_anim_set_var(&anim, actor);
    lv_anim_set_exec_cb(&anim, mascot_set_y);
    lv_anim_set_values(&anim, end_y + 12, end_y);
    lv_anim_set_time(&anim, 240);
    lv_anim_set_path_cb(&anim, lv_anim_path_ease_out);
    lv_anim_start(&anim);
}

static void activate_app(buddy_app_t app, bool automatic)
{
    if (!app_enabled(app) && ui.connection != BUDDY_PROVISIONING) app = BUDDY_APP_HOME;
    bool changed = app != ui.active_app;
    ui.active_app = app;
    ui.offline_automatic = automatic && !pc_live();
    ui.active_automatic = automatic;
    const buddy_app_def_t *def = active_def();
    if (def && def->opened) def->opened();
    if (changed) begin_app_transition();
    refresh_footer();
    refresh_visibility();
    animate_destination();
}

void buddy_ui_show_app(unsigned id) { activate_app((buddy_app_t)id, false); }
void buddy_ui_leave_app(unsigned id) { if (ui.active_app == id) activate_app(BUDDY_APP_HOME, false); }

static void maybe_auto_app(void)
{
    if (ui.connection == BUDDY_PROVISIONING || ui.menu_open || ui.startup) return;
    uint32_t age = lv_tick_elaps(ui.last_stats_tick);
    bool fresh_pc = ui.have_stats && pc_live() && age < CLOCK_DELAY_MS;
    /* A locked PC keeps reporting; it counts as away from the moment it locked. */
    if (ui.pc_away && ui.connection == BUDDY_PC_CONNECTED) age = lv_tick_elaps(ui.away_tick);
    if (fresh_pc) ui.offline_handled = false;
    /* Each connection chooses from a fresh frame, so an old track or task cannot send a newly
     * connected PC to the wrong app. Timers keep running. */
    if (ui.pc_launch_pending && fresh_pc && ui.stats.sequence != ui.pc_launch_sequence) {
        ui.pc_launch_pending = false;
        clear_pending(0);
        activate_app(preferred_connected_app(), true);
        return;
    }
    if (fresh_pc) {
        for (unsigned k = 0; k < ui.auto_count; ++k)
            if (!ui.auto_order[k]->auto_open(&ui.stats)) ui.auto_pending[ui.auto_order[k]->id] = false;
        /* Switching an app's option off releases its automatic selection only.
         * An app opened by hand remains selected. */
        const buddy_app_def_t *open = active_def();
        if (ui.active_automatic && open && open->auto_rank && !open->auto_open(&ui.stats)) {
            activate_app(BUDDY_APP_HOME, false);
            return;
        }
    }
    if (buddy_ui_screen_held()) return;
    if (ui.offline_automatic && ui.have_stats &&
        fresh_pc) {
        clear_pending(0);
        activate_app(preferred_connected_app(), true);
    } else if (!fresh_pc && !ui.offline_handled && age >= CLOCK_DELAY_MS) {
        ui.offline_handled = true;
        buddy_app_t destination = offline_app(&view_settings);
        activate_app(destination, true);
    } else if (fresh_pc) {
        for (unsigned k = 0; k < ui.auto_count; ++k) {
            const buddy_app_def_t *def = ui.auto_order[k];
            if (app_enabled((buddy_app_t)def->id) && ui.auto_pending[def->id] && def->wants_screen() && may_open_over(def)) {
                clear_pending(def->auto_rank);
                activate_app((buddy_app_t)def->id, true);
                return;
            }
            /* An app that opened by itself leaves once it has nothing to show: a yielding one
             * for Home, any other for the next app that wants the screen. */
            if (ui.active_app == def->id && ui.active_automatic && !def->wants_screen()) {
                if (def->flags & BUDDY_APP_YIELDS) activate_app(BUDDY_APP_HOME, false);
                else {
                    for (unsigned j = 0; j < ui.auto_count; ++j)
                        if (ui.auto_order[j]->flags & BUDDY_APP_YIELDS) ui.auto_pending[ui.auto_order[j]->id] = false;
                    activate_app(preferred_connected_app(), true);
                }
                return;
            }
        }
    }
}

static void apps_clicked(lv_event_t *event)
{
    (void)event;
    if (ui.connection == BUDDY_PROVISIONING) return;
    ui.menu_open = !ui.menu_open;
    ui.transition_active = false;
    if (!ui.menu_open) maybe_auto_app();
    refresh_footer();
    refresh_visibility();
    animate_destination();
}

static void app_clicked(lv_event_t *event)
{
    buddy_app_t app = (buddy_app_t)(uintptr_t)lv_event_get_user_data(event);
    /* The release that ends a long press is not a tap. */
    if (ui.tile_held) { ui.tile_held = false; return; }
    buddy_ui_select_app(app);
}

static void app_held(lv_event_t *event)
{
    const buddy_app_def_t *def = made((unsigned)(uintptr_t)lv_event_get_user_data(event));
    if (!def || !def->held) return;
    ui.tile_held = true;
    def->held();
}

void buddy_ui_refresh_apps(void)
{
    if (!ui.tiles_made) return;
    const bool wide = BOARD_DISPLAY_WIDTH >= 800, tiny = BOARD_DISPLAY_HEIGHT < 400;
    const chooser_grid_t grid = chooser_grid();
    const int name_w = tiny ? grid.width : wide ? grid.width - grid.pad - 4 : grid.width - 2 * grid.pad;
    EACH_APP(def) {
        if (!def->title || !ui.app_names[def->id]) continue;
        lv_point_t full;
        lv_txt_get_size(&full, def->title(false), lv_obj_get_style_text_font(ui.app_names[def->id], 0), 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        kit_set_label(ui.app_names[def->id], def->title(full.x > name_w));
        lv_obj_invalidate(ui.app_rows[def->id]);
    }
    refresh_app_cards();
    chooser_layout();
    refresh_visibility();
}

/* Every app redraws from the latest state: the connection or the settings changed. */
static void refresh_connection(void)
{
    EACH_APP(def) if (def->refresh) def->refresh();
    refresh_footer();
    refresh_visibility();
}

static void nav_clicked(lv_event_t *event)
{
    (void)event;
    if (ui.connection == BUDDY_PROVISIONING) return;
    const buddy_app_def_t *partner = from_home_app();
    buddy_ui_select_app(ui.active_app == BUDDY_APP_HOME && partner ? (buddy_app_t)partner->id : BUDDY_APP_HOME);
}

static void footer_button_clicked(lv_event_t *event)
{
    (void)event;
    const buddy_app_def_t *def = active_def();
    if (ui.connection == BUDDY_PROVISIONING || ui.menu_open || !def || !def->footer_clicked) return;
    def->footer_clicked();
    refresh_visibility();
    animate_destination();
}

/* Once a second: countdowns and the history chart. */
static void history_tick(lv_timer_t *timer)
{
    (void)timer;
    EACH_APP(def) if (def->second) def->second();
    refresh_footer();
}

static bool music_connected(void)
{
    return ui.have_stats && ui.connection == BUDDY_PC_CONNECTED &&
           lv_tick_elaps(ui.last_stats_tick) < CLOCK_DELAY_MS;
}

static void create_app_surfaces(void)
{
    EACH_APP(def) if (def->create) ui.pages[def->id] = def->create(ui.screen);

    ui.chooser = kit_box(ui.screen, 0, 0, 800, 440);
    lv_obj_set_style_bg_color(ui.chooser, kit_color(C_BG), 0);
    lv_obj_set_style_bg_opa(ui.chooser, LV_OPA_COVER, 0);
    ui.chooser_title = kit_text(ui.chooser, BT(BT_APPS), 28, 20, 744, &buddy_language_font_32, C_TEXT);
    /* Each tile: the app's icon, its name, then a line or two of what it shows now. The smallest
     * screen keeps the icon and name, centred. Tiles are made in the order of the apps' numbers. */
    const chooser_grid_t grid = chooser_grid();
    const bool wide = BOARD_DISPLAY_WIDTH >= 800, tiny = BOARD_DISPLAY_HEIGHT < 400;
    const int inner = grid.width - 2 * grid.pad, name_y = grid.pad + grid.icon + (wide ? 12 : tiny ? 4 : 6);
    for (unsigned i = 0; i < BUDDY_APPS_MAX; ++i) {
        const buddy_app_def_t *def = made(i);
        if (!def) continue;
        lv_obj_t *tile = kit_surface_card(ui.chooser, wide ? 14 : 12);
        if (buddy_theme.square) lv_obj_set_style_border_side(tile, LV_BORDER_SIDE_BOTTOM, 0);
        ui.app_rows[i] = tile;
        lv_obj_set_size(tile, grid.width, grid.height);
        /* A finger that slides off a tile is scrolling or changing its mind, not choosing it. */
        lv_obj_add_flag(tile, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(tile, LV_OBJ_FLAG_PRESS_LOCK);
        lv_obj_set_style_bg_color(tile, kit_color(C_PRESSED), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(tile, LV_OPA_COVER, LV_STATE_PRESSED);
        lv_obj_add_event_cb(tile, app_clicked, LV_EVENT_CLICKED, (void *)(uintptr_t)def->id);
        if (def->held) lv_obj_add_event_cb(tile, app_held, LV_EVENT_LONG_PRESSED, (void *)(uintptr_t)def->id);
        buddy_app_icon_create(tile, (buddy_app_t)i, tiny ? (grid.width - grid.icon) / 2 : grid.pad, grid.pad, grid.icon);
        const int name_w = tiny ? grid.width : wide ? grid.width - grid.pad - 4 : inner;
        const lv_font_t *name_font = wide ? &buddy_language_font_20 : tiny ? &buddy_language_font_14 : &buddy_language_font_16;
        /* A name too long for its tile takes its short form, such as Claude for Claude Code. */
        lv_point_t full;
        lv_txt_get_size(&full, buddy_app_title(def, false), name_font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        const char *name = buddy_app_title(def, full.x > name_w);
        ui.app_names[i] = kit_text(tile, name, tiny ? 0 : grid.pad, name_y, name_w, name_font, C_TEXT);
        if (tiny) lv_obj_set_style_text_align(ui.app_names[i], LV_TEXT_ALIGN_CENTER, 0);
        /* One line: a name too long for the tile ends in dots rather than running into its status. */
        lv_obj_set_height(ui.app_names[i], lv_font_get_line_height(lv_obj_get_style_text_font(ui.app_names[i], 0)));
        ui.app_description[i] = kit_text(tile, "", grid.pad, name_y + (wide ? 28 : 22), inner,
                                     wide ? &buddy_language_font_16 : &buddy_language_font_14, C_MUTED);
        lv_obj_set_style_text_line_space(ui.app_description[i], 2, 0);
        lv_obj_set_height(ui.app_description[i], wide ? 46 : 40);
        if (tiny) kit_visible(ui.app_description[i], false);
    }
    ui.tiles_made = true;

    /* Short reconnect flourish lives over the trace, away from readings and Apps. */
    ui.app_transition = kit_box(ui.screen, 336, 336, 128, 104);
    lv_obj_set_style_bg_color(ui.app_transition, kit_color(C_BG), 0);
    lv_obj_set_style_bg_opa(ui.app_transition, LV_OPA_COVER, 0);
    ui.transition_image = lv_img_create(ui.app_transition);
    lv_obj_set_pos(ui.transition_image, 16, 0);
    lv_img_set_antialias(ui.transition_image, false);
    lv_obj_clear_flag(ui.transition_image, LV_OBJ_FLAG_CLICKABLE);
}

/* Compact compositions of the shell's own parts: the Apps menu and the footer. Content scrolls
 * vertically; the Apps/Home footer stays fixed. Each app fits its own page (its layout hook). */
static void compact_layout(void)
{
#if BOARD_DISPLAY_WIDTH < 800
    int w=BOARD_DISPLAY_WIDTH,h=BOARD_DISPLAY_HEIGHT,body=h-44;bool tiny=h<400;
    kit_place(ui.chooser,0,0,w,body);kit_scrollable(ui.chooser);kit_fit_labels(ui.chooser,w);
    // The app chooser's grid places itself; the smallest screen fits it without a heading.
    kit_small_text(ui.chooser_title,12,10,w-24,34,&buddy_language_font_24);if(tiny)kit_visible(ui.chooser_title,false);
    kit_place(ui.app_transition,(w-128)/2,body-104,128,104);
    kit_place(ui.apps_button,0,body,100,44);kit_place(ui.details_button,100,body,w-204,44);kit_small_text(ui.details_text,0,13,w-204,24,&buddy_language_font_14);
    kit_place(ui.nav_button,w-100,body,100,44);kit_small_text(ui.nav_text,0,13,88,24,&buddy_language_font_16);
#endif
}

/* Cased looks: the rail's buttons wear the case's dark ink and press a shade darker. */
static void cased_footer(void)
{
    if (!buddy_theme_case()) return;
    lv_obj_t *buttons[] = { ui.apps_button, ui.details_button, ui.nav_button };
    for (unsigned i = 0; i < sizeof(buttons) / sizeof(buttons[0]); ++i)
        lv_obj_set_style_bg_color(buttons[i], lv_color_darken(kit_color(BUDDY_COLOR_FRAME), LV_OPA_20), LV_STATE_PRESSED);
    lv_obj_set_style_text_color(ui.nav_text, kit_color(BUDDY_COLOR_FRAME_INK), 0);
    rail_button(ui.apps_button, ui.apps_text, false);
    rail_button(ui.details_button, ui.details_text, false);
}

static void create_startup(void)
{
    ui.startup_started = lv_tick_get();
    ui.mascot_state = BUDDY_MASCOT_STATE_COUNT;
    ui.startup = kit_box(ui.screen, 0, 0, BOARD_DISPLAY_WIDTH, BOARD_DISPLAY_HEIGHT);
    lv_obj_add_flag(ui.startup, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(ui.startup, kit_color(C_BG), 0);
    lv_obj_set_style_bg_opa(ui.startup, LV_OPA_COVER, 0);
    /* Internal RAM stays free for Wi-Fi and TLS; the frame falls back there only without PSRAM. */
    if (buddy_theme_has_mascot() && !ui.startup_pixels) {
        ui.startup_pixels = heap_caps_malloc(BUDDY_MASCOT_DOUBLE_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!ui.startup_pixels) ui.startup_pixels = heap_caps_malloc(BUDDY_MASCOT_DOUBLE_BYTES, MALLOC_CAP_8BIT);
    }
    ui.startup_frame = (lv_img_dsc_t) {
        .header = { .cf = LV_IMG_CF_INDEXED_4BIT, .always_zero = 0, .w = 96, .h = 96 },
        .data_size = BUDDY_MASCOT_DOUBLE_BYTES, .data = ui.startup_pixels,
    };
    const bool crab = buddy_theme_has_mascot();
    if (crab) {
        ui.startup_mascot = lv_img_create(ui.startup);
        lv_img_set_antialias(ui.startup_mascot, false);
        lv_obj_set_pos(ui.startup_mascot, (BOARD_DISPLAY_WIDTH-96)/2, (BOARD_DISPLAY_HEIGHT-230)/2+20);
    }
    const lv_font_t *wordmark = !crab && BOARD_DISPLAY_HEIGHT >= 400 ? &buddy_language_font_48 : &buddy_language_font_32;
    const int title_y = crab ? (BOARD_DISPLAY_HEIGHT-230)/2+140 : BOARD_DISPLAY_HEIGHT/2 - lv_font_get_line_height(wordmark) + 4;
    lv_obj_t *title = kit_text(ui.startup, BT(BT_CLAWPAL), 12, title_y, BOARD_DISPLAY_WIDTH-24, wordmark, C_TEXT);
    lv_obj_set_style_text_align(title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_t *subtitle = kit_text(ui.startup, BT(BT_YOUR_LITTLE_DESK_COMPANION), 12, crab ? (BOARD_DISPLAY_HEIGHT-230)/2+186 : BOARD_DISPLAY_HEIGHT/2 + 18, BOARD_DISPLAY_WIDTH-24, &buddy_language_font_16, C_MUTED);
    lv_obj_set_style_text_align(subtitle, LV_TEXT_ALIGN_CENTER, 0);
    if (!crab) {
        lv_obj_t *line = kit_box(ui.startup, (BOARD_DISPLAY_WIDTH - 48) / 2, BOARD_DISPLAY_HEIGHT/2 + 6, 48, buddy_theme.square ? 4 : 1);
        lv_obj_set_style_bg_color(line, kit_color(C_ACCENT), 0);
        lv_obj_set_style_bg_opa(line, LV_OPA_COVER, 0);
        buddy_ui_motion_enter(title, 10, 600, 0);
        buddy_ui_motion_enter(subtitle, 10, 600, 120);
    }
    mascot_tick(NULL);
    ui.mascot_timer = lv_timer_create(mascot_tick, BUDDY_MASCOT_FRAME_MS, NULL);
}

void buddy_ui_init(void)
{
    if (ui.screen) return;
    buddy_settings_t look = buddy_settings_get();
    buddy_theme_select(look.theme, look.accent, look.hide_frame);
    ui.connection = BUDDY_WIFI_CONNECTING;
    ui.active_app = BUDDY_APP_HOME;
    snprintf(ui.time_text, sizeof(ui.time_text), "--:--");
    ui.last_stats_tick = lv_tick_get();
    /* The apps this screen has a layout for, and the order they open by themselves in. */
    for (unsigned i = 0; i < buddy_apps_count() && ui.app_count < BUDDY_APPS_MAX; ++i) {
        const buddy_app_def_t *def = buddy_apps_at(i);
        if (def->id < BUDDY_APPS_MAX && buddy_apps_fits(def)) ui.apps[ui.app_count++] = def;
    }
    for (unsigned rank = 1; rank < 256; ++rank)
        EACH_APP(def) if (def->auto_rank == rank && def->wants_screen && def->auto_open) ui.auto_order[ui.auto_count++] = def;
    ui.screen = lv_obj_create(NULL);
    lv_obj_remove_style_all(ui.screen);
    lv_obj_set_size(ui.screen, BOARD_DISPLAY_WIDTH, BOARD_DISPLAY_HEIGHT);
    lv_obj_set_style_bg_color(ui.screen, kit_color(C_BG), 0);
    lv_obj_set_style_bg_opa(ui.screen, LV_OPA_COVER, 0);
    lv_obj_set_style_text_font(ui.screen, &buddy_language_font_16, 0);
    lv_obj_clear_flag(ui.screen, LV_OBJ_FLAG_SCROLLABLE);

    create_app_surfaces();

    /* Cased looks: the case runs along the bottom as a rail that carries Apps, the footer and Home. */
    if (buddy_theme_case()) {
        ui.rail = kit_box(ui.screen, 0, BOARD_DISPLAY_HEIGHT - 44, BOARD_DISPLAY_WIDTH, 44);
        lv_obj_set_style_bg_color(ui.rail, kit_color(BUDDY_COLOR_FRAME), 0);
        lv_obj_set_style_bg_opa(ui.rail, LV_OPA_COVER, 0);
    }
    kit_rule(ui.screen, 28, 440, 744, 1);
    ui.footer = kit_text(ui.screen, BT(BT_CLAWPAL_PC_MONITOR), 142, 454, 481, &buddy_language_font_14, C_MUTED);
    lv_obj_set_height(ui.footer, 22);
    lv_obj_add_flag(ui.footer, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(ui.footer, open_about, LV_EVENT_LONG_PRESSED, NULL);
    /* One app may keep a pill in the footer while another is open. */
    EACH_APP(def) if (def->chip_create && def->chip && !ui.chip) { ui.chip = def->chip_create(ui.screen); ui.chip_app = def; }
    ui.apps_button = kit_box(ui.screen, 16, 436, 108, 44);
    lv_obj_add_flag(ui.apps_button, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(ui.apps_button, kit_color(C_PRESSED), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(ui.apps_button, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_set_style_radius(ui.apps_button, buddy_theme_round(8), 0);
    lv_obj_add_event_cb(ui.apps_button, apps_clicked, LV_EVENT_CLICKED, NULL);
    for (unsigned i = 0; i < 4; ++i) {
        lv_obj_t *cell = kit_box(ui.apps_button, 12 + (i % 2) * 7, 19 + (i / 2) * 7, 4, 4);
        lv_obj_set_style_bg_color(cell, kit_color(C_ACCENT), 0);
        lv_obj_set_style_bg_opa(cell, LV_OPA_COVER, 0);
    }
    ui.apps_text = kit_text(ui.apps_button, BT(BT_APPS), 32, 13, 68, &buddy_language_font_16, C_ACCENT);
    /* The open app's own footer button, such as PC Monitor's Details. */
    ui.details_button = kit_box(ui.screen, 136, 436, 120, 44);
    lv_obj_add_flag(ui.details_button, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(ui.details_button, kit_color(C_PRESSED), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(ui.details_button, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_set_style_radius(ui.details_button, buddy_theme_round(8), 0);
    lv_obj_add_event_cb(ui.details_button, footer_button_clicked, LV_EVENT_CLICKED, NULL);
    ui.details_text = kit_text(ui.details_button, BT(BT_DETAILS), 12, 13, 96, &buddy_language_font_16, C_ACCENT);
    lv_obj_t *nav = kit_box(ui.screen, 641, 436, 147, 44);
    ui.nav_button = nav;
    lv_obj_add_flag(nav, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(nav, 5);
    lv_obj_set_style_bg_color(nav, kit_color(C_PRESSED), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(nav, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_add_event_cb(nav, nav_clicked, LV_EVENT_CLICKED, NULL);
    ui.nav_text = kit_text(nav, BT(BT_DETAILS), 8, 13, 125, &buddy_language_font_16, C_ACCENT);
    lv_obj_set_style_text_align(ui.nav_text, LV_TEXT_ALIGN_RIGHT, 0);
    compact_layout();
    EACH_APP(def) if (def->layout) def->layout();
    /* Looks without a mascot hide the shell's crab too. */
    if (!buddy_theme_has_mascot()) kit_visible(ui.transition_image, false);
    EACH_APP(def) if (def->theme) def->theme();
    cased_footer();
    refresh_connection();
    ui.history_timer = lv_timer_create(history_tick, 1000, NULL);
    create_startup();
    buddy_theme_type(ui.screen);
    /* The case frames every surface, overlays included; only the dim shade sits above it. */
    if (buddy_theme_frame()) {
        ui.case_frame = kit_box(ui.screen, 0, 0, BOARD_DISPLAY_WIDTH, BOARD_DISPLAY_HEIGHT);
        lv_obj_set_style_border_color(ui.case_frame, kit_color(BUDDY_COLOR_FRAME), 0);
        lv_obj_set_style_border_width(ui.case_frame, buddy_theme_frame(), 0);
        lv_obj_set_style_border_opa(ui.case_frame, LV_OPA_COVER, 0);
    }
    lv_scr_load(ui.screen);
    /* Global shade; it captures only the first wake gesture when fully off. */
    ui.dim_overlay = kit_box(ui.screen, 0, 0, BOARD_DISPLAY_WIDTH, BOARD_DISPLAY_HEIGHT);
    lv_obj_set_style_bg_color(ui.dim_overlay, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(ui.dim_overlay, LV_OPA_TRANSP, 0);
    lv_obj_add_event_cb(ui.dim_overlay, wake_screen, LV_EVENT_ALL, NULL);
    lv_obj_add_flag(ui.dim_overlay, LV_OBJ_FLAG_HIDDEN);
    ui.last_touch_tick = lv_obj_get_disp(ui.screen)->last_activity_time;
    ui.power_tick = lv_tick_get();
    lv_timer_create(touch_wake_tick, TOUCH_WAKE_POLL_MS, NULL);
}

void buddy_ui_set_connection(buddy_connection_state_t state, const char *ssid,
                             const char *ip, const char *detail)
{
    if (!ui.screen) return;
    if (state == BUDDY_PC_CONNECTED || ui.connection == BUDDY_PC_CONNECTED) {
        ui.idle_ms = 0;
        ui.power_tick = lv_tick_get();
    }
    if (state == BUDDY_PC_CONNECTED && ui.connection != BUDDY_PC_CONNECTED) {
        ui.celebrating = true;
        ui.happy_started = lv_tick_get();
        ui.pc_launch_pending = true;
        ui.pc_launch_sequence = ui.stats.sequence;
    }
    if (state != BUDDY_PC_CONNECTED) ui.pc_launch_pending = false;
    ui.connection = state;
    /* Away only explains a quiet PC; it ends when Wi-Fi itself is gone. */
    if (state != BUDDY_PC_CONNECTED && state != BUDDY_PC_OFFLINE) ui.pc_away = false;
    if (state == BUDDY_PROVISIONING) {
        /* Setup instructions always remain accessible, including after Clock. */
        dismiss_startup();
        ui.active_app = setup_app();
        ui.active_automatic = false;
        clear_pending(0);
        ui.menu_open = false;
        ui.transition_active = false;
        stop_hops();
    }
    set_string(ui.ssid, sizeof(ui.ssid), ssid);
    set_string(ui.ip, sizeof(ui.ip), ip);
    set_string(ui.message, sizeof(ui.message), detail);
    EACH_APP(def) if (def->connection) def->connection(state);
    refresh_connection();
}

void buddy_ui_update_stats(const buddy_stats_t *stats)
{
    if (!ui.screen || !stats) return;
    /* The protocol has already authenticated, ordered, and validated this frame. */
    if (!ui.have_stats) {
        ui.celebrating = true;
        ui.happy_started = lv_tick_get();
    }
    bool away_changed = stats->away != ui.pc_away;
    if (stats->away && !ui.pc_away) ui.away_tick = lv_tick_get();
    if (away_changed) ui.offline_handled = false;
    ui.pc_away = stats->away;
    ui.stats = *stats;
    ui.have_stats = true;
    ui.last_stats_tick = lv_tick_get();
    /* Consume each launch edge once: an app that starts wanting the screen may open by itself
     * at the next chance, unless a running timer or an app opened by hand keeps priority. */
    for (unsigned k = 0; k < ui.auto_count; ++k) {
        const buddy_app_def_t *def = ui.auto_order[k];
        bool wants = def->wants_screen(), on = def->auto_open(&ui.stats);
        if (wants && !ui.auto_seen[def->id])
            ui.auto_pending[def->id] = on && !buddy_ui_screen_held() && may_open_over(def);
        if (!wants || !on) ui.auto_pending[def->id] = false;
        ui.auto_seen[def->id] = wants;
    }
    EACH_APP(def) if (def->update) def->update(&ui.stats);
    if (away_changed) refresh_connection();
    maybe_auto_app();
    EACH_APP(def) if (def->update_late) def->update_late();
    refresh_footer();
    refresh_visibility();
}

void buddy_ui_set_clock(const char *time_text, const char *date_text, bool night_hours)
{
    if (!ui.screen) return;
    ui.night_hours = night_hours;
    snprintf(ui.time_text, sizeof(ui.time_text), "%s", time_text && time_text[0] ? time_text : "--:--");
    snprintf(ui.date_text, sizeof(ui.date_text), "%s", date_text ? date_text : "");
    EACH_APP(def) if (def->time_changed) def->time_changed();
    refresh_app_cards();
    refresh_display_power();
}

void buddy_ui_set_weather(const buddy_weather_t *weather)
{
    if (!ui.screen || !weather) return;
    ui.weather = *weather;
    EACH_APP(def) if (def->weather_changed) def->weather_changed(weather);
}

bool buddy_ui_select_app(buddy_app_t app)
{
    if (!ui.screen || !app_enabled(app)) return false;
    if (!(made(app)->flags & BUDDY_APP_SETUP) && ui.connection == BUDDY_PROVISIONING) return false;
    ui.menu_open = false;
    ui.offline_handled = ui.connection != BUDDY_PC_CONNECTED;
    ui.pc_launch_pending = false;
    clear_pending(0);
    activate_app(app, false);
    return true;
}

void buddy_ui_apply_settings(const buddy_settings_t *settings)
{
    bool changed_offline = strcmp(view_settings.offline_app, settings->offline_app) != 0;
    view_settings = *settings;
    buddy_language_set(settings->language);
    if (!ui.screen) return;
    if (changed_offline && ui.offline_automatic) activate_app(offline_app(settings), true);
    EACH_APP(def) if (def->settings) def->settings(settings, app_enabled((buddy_app_t)def->id));
    if (!app_enabled(ui.active_app)) activate_app(BUDDY_APP_HOME, false);
    buddy_ui_set_weather(&ui.weather); refresh_app_cards();
    refresh_visibility(); refresh_connection(); refresh_footer();
}

bool buddy_ui_restart_safe(void)
{
    return ui.confirm_action == BUDDY_CONFIRM_NONE && ui.install_stage == BUDDY_INSTALL_NONE;
}

static void set_opacity(void *object, int32_t value) { lv_obj_set_style_opa(object, (lv_opa_t)value, 0); }

void buddy_ui_begin_restart(void)
{
    lv_obj_t *shade = kit_box(lv_layer_top(), 0, 0, BOARD_DISPLAY_WIDTH, BOARD_DISPLAY_HEIGHT);
    lv_obj_add_flag(shade, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(shade, kit_color(C_BG), 0);
    lv_obj_set_style_bg_opa(shade, LV_OPA_COVER, 0);
    lv_obj_t *note = kit_text(shade, BT(BT_APPLYING_YOUR_NEW_LOOK), 12, BOARD_DISPLAY_HEIGHT / 2 - 14, BOARD_DISPLAY_WIDTH - 24,
                          BOARD_DISPLAY_HEIGHT < 400 ? &buddy_language_font_16 : &buddy_language_font_20, C_MUTED);
    lv_obj_set_style_text_align(note, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_opa(shade, LV_OPA_TRANSP, 0);
    lv_anim_t fade; lv_anim_init(&fade); lv_anim_set_var(&fade, shade);
    lv_anim_set_exec_cb(&fade, set_opacity); lv_anim_set_values(&fade, LV_OPA_TRANSP, LV_OPA_COVER);
    lv_anim_set_time(&fade, BUDDY_UI_RESTART_FADE_MS); lv_anim_set_path_cb(&fade, lv_anim_path_ease_out);
    lv_anim_start(&fade);
}


/* ---- Full-screen overlays: the approval prompt, app alerts and the install screen ---- */

/* Overlays stack by urgency: an install above an approval above an alert, the dim shield above all. */
static void raise_overlays(void)
{
    for (unsigned urgency = 0; urgency < 4; ++urgency)
        for (unsigned i = 0; i < ui.alert_count; ++i)
            if (ui.alerts[i].urgency == urgency) lv_obj_move_foreground(ui.alerts[i].page);
    if (ui.confirm.page && ui.confirm_action != BUDDY_CONFIRM_NONE) lv_obj_move_foreground(ui.confirm.page);
    if (ui.install_page && ui.install_stage != BUDDY_INSTALL_NONE) lv_obj_move_foreground(ui.install_page);
    if (ui.case_frame) lv_obj_move_foreground(ui.case_frame);
    lv_obj_move_foreground(ui.dim_overlay);
}

static void show_overlay(lv_obj_t *page)
{
    kit_visible(page, true);
    raise_overlays();
    ui.mascot_state = BUDDY_MASCOT_STATE_COUNT;
    lv_disp_trig_activity(NULL);
    refresh_display_power();
}

static void confirm_answer(bool approved)
{
    buddy_confirm_action_t action = ui.confirm_action;
    if (action == BUDDY_CONFIRM_NONE) return;
    ui.confirm_action = BUDDY_CONFIRM_NONE;
    kit_visible(ui.confirm.page, false);
    /* The install screen names the version that was approved. */
    if (approved && action == BUDDY_CONFIRM_FIRMWARE) snprintf(ui.install_detail, sizeof(ui.install_detail), "%s", ui.confirm_detail);
    if (ui.confirm_callback) ui.confirm_callback(action, approved);
    refresh_display_power();
}

static void confirm_clicked(lv_event_t *event)
{
    confirm_answer(lv_event_get_user_data(event) != NULL);
}

static void confirm_tick(lv_timer_t *timer)
{
    (void)timer;
    if (ui.confirm_action != BUDDY_CONFIRM_NONE && lv_tick_elaps(ui.confirm_started) >= CONFIRM_TIMEOUT_MS) confirm_answer(false);
    /* A failed install explains itself, then steps aside; the old firmware keeps running. */
    if (ui.install_stage == BUDDY_INSTALL_FAILED && lv_tick_elaps(ui.install_tick) >= INSTALL_FAILURE_MS) buddy_ui_set_install(BUDDY_INSTALL_NONE, 0, 0);
}

void buddy_ui_set_confirm_callback(buddy_confirm_callback_t callback)
{
    ui.confirm_callback = callback;
}

void buddy_ui_request_confirmation(buddy_confirm_action_t action, const char *detail)
{
    if (action != BUDDY_CONFIRM_FIRMWARE && action != BUDDY_CONFIRM_WIFI) return;
    if (!ui.confirm.page) kit_prompt_create(&ui.confirm, ui.screen, confirm_clicked);
    if (!ui.overlay_timer) ui.overlay_timer = lv_timer_create(confirm_tick, 1000, NULL);
    if (!detail) detail = "";
    if (ui.confirm_action == action && strcmp(detail, ui.confirm_detail) == 0) return;
    if (ui.confirm_action != action) ui.confirm_started = lv_tick_get();
    ui.confirm_action = action;
    snprintf(ui.confirm_detail, sizeof(ui.confirm_detail), "%s", detail);
    bool firmware = action == BUDDY_CONFIRM_FIRMWARE;
    lv_label_set_text(ui.confirm.eyebrow, BT(firmware ? BT_FIRMWARE_UPDATE : BT_WI_FI_CHANGE));
    lv_label_set_text(ui.confirm.title, BT(firmware ? BT_CONFIRM_FIRMWARE_TITLE : BT_CONFIRM_WIFI_TITLE));
    lv_label_set_text(ui.confirm.body, BT(firmware ? BT_CONFIRM_FIRMWARE_BODY : BT_CONFIRM_WIFI_BODY));
    ui.confirm.rows = 0;
    if (firmware) {
        kit_prompt_row(&ui.confirm, BT(BT_INSTALLED_LABEL), esp_app_get_description()->version);
        kit_prompt_row(&ui.confirm, BT(BT_NEW_LABEL), detail);
    } else kit_prompt_row(&ui.confirm, BT(BT_NETWORK_LABEL), detail);
    /* The request carries no PC name; the paired PC's own telemetry does. */
    if (ui.have_stats) kit_prompt_row(&ui.confirm, BT(BT_FROM_LABEL), ui.stats.hostname);
    lv_label_set_text(ui.confirm.secondary_label, BT(BT_CONFIRM_DENY));
    lv_label_set_text(ui.confirm.primary_label, BT(BT_CONFIRM_ALLOW));
    kit_prompt_primary(ui.confirm.primary, ui.confirm.primary_label, C_ACCENT);
    buddy_alert_scene_set(ui.confirm.scene, firmware ? BUDDY_ALERT_SCENE_FIRMWARE : BUDDY_ALERT_SCENE_WIFI, BUDDY_COLOR_ACCENT, NULL);
    lv_obj_set_width(ui.confirm.countdown, lv_obj_get_width(ui.confirm.track));
    kit_prompt_layout(&ui.confirm, true);
    show_overlay(ui.confirm.page);
}

/* The carrying crab walks along the track as the image arrives; the percentage and the
 * stage sit under it. The 320 x 240 screen drops the eyebrow and uses the original-size crab. */
static void create_install_page(void)
{
    const int width = BOARD_DISPLAY_WIDTH, height = BOARD_DISPLAY_HEIGHT;
    const bool wide = width >= 800, compact = height < 300;
    const int margin = wide ? 32 : compact ? 12 : 24;
    ui.install_page = kit_box(ui.screen, 0, 0, width, height);
    lv_obj_add_flag(ui.install_page, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(ui.install_page, kit_color(C_BG), 0);
    lv_obj_set_style_bg_opa(ui.install_page, LV_OPA_COVER, 0);
    const lv_font_t *small = compact ? &buddy_language_font_14 : &buddy_language_font_16;
    const lv_font_t *title_font = wide ? &buddy_language_font_32 : compact ? &buddy_language_font_20 : &buddy_language_font_24;
    if (!compact) kit_text(ui.install_page, BT(BT_FIRMWARE_UPDATE), margin, margin, width / 2, small, C_ACCENT);
    const int title_y = compact ? margin : margin + lv_font_get_line_height(small) + 6;
    ui.install_version = kit_text(ui.install_page, "", width / 2, compact ? title_y + (lv_font_get_line_height(title_font) - lv_font_get_line_height(small)) / 2 : margin,
                              width / 2 - margin, small, C_MUTED);
    lv_obj_set_style_text_align(ui.install_version, LV_TEXT_ALIGN_RIGHT, 0);
    ui.install_title = kit_text(ui.install_page, "", margin, title_y, width - margin * 2 - (compact ? 64 : 0), title_font, C_TEXT);
    const int track_w = width - margin * 2 - (wide ? 96 : 0), track_h = buddy_theme.track_h * (compact ? 2 : 3);
    const int track_x = (width - track_w) / 2, track_y = wide ? 250 : compact ? 112 : 244;
    ui.install_crab = !buddy_theme_has_mascot() ? 0 : compact ? 48 : 96;
    ui.install_track = kit_box(ui.install_page, track_x, track_y, track_w, track_h);
    lv_obj_set_style_bg_color(ui.install_track, kit_color(C_RULE), 0);
    lv_obj_set_style_bg_opa(ui.install_track, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(ui.install_track, buddy_theme_round(LV_RADIUS_CIRCLE), 0);
    ui.install_fill = kit_box(ui.install_track, 0, 0, 0, track_h);
    lv_obj_set_style_bg_opa(ui.install_fill, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(ui.install_fill, buddy_theme_round(LV_RADIUS_CIRCLE), 0);
    if (ui.install_crab) {
        ui.install_mascot = lv_img_create(ui.install_page);
        lv_img_set_antialias(ui.install_mascot, false);
        lv_obj_set_size(ui.install_mascot, ui.install_crab, ui.install_crab);
        lv_obj_clear_flag(ui.install_mascot, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_y(ui.install_mascot, track_y - ui.install_crab + ui.install_crab / 16);
    }
    const lv_font_t *percent_font = compact ? &buddy_language_font_24 : &buddy_language_font_48;
    const int percent_y = track_y + track_h + (compact ? 6 : 18);
    ui.install_percent = kit_text(ui.install_page, "", margin, percent_y, width - margin * 2, percent_font, C_TEXT);
    buddy_theme_numerals(ui.install_percent);
    lv_obj_set_style_text_align(ui.install_percent, LV_TEXT_ALIGN_CENTER, 0);
    const lv_font_t *stage_font = compact ? &buddy_language_font_14 : &buddy_language_font_20;
    ui.install_stage_label = kit_text(ui.install_page, "", margin, percent_y + lv_font_get_line_height(percent_font) + 2,
                                  width - margin * 2, stage_font, C_MUTED);
    lv_obj_set_style_text_align(ui.install_stage_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(ui.install_stage_label, LV_LABEL_LONG_WRAP);
    /* Positions read back only after a layout pass; before it every label reports y = 0. */
    lv_obj_update_layout(ui.install_page);
    ui.install_stage_y = lv_obj_get_y(ui.install_stage_label);
    /* The small screen wraps the note onto two lines right under the stage. */
    const int stage_bottom = percent_y + lv_font_get_line_height(percent_font) + 2 + lv_font_get_line_height(stage_font);
    ui.install_note = kit_text(ui.install_page, BT(BT_KEEP_CLAWPAL_POWERED), margin,
                           compact ? stage_bottom + 6 : height - margin - lv_font_get_line_height(small), width - margin * 2, small, C_MUTED);
    lv_label_set_long_mode(ui.install_note, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(ui.install_note, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_add_flag(ui.install_page, LV_OBJ_FLAG_HIDDEN);
    if (!ui.overlay_timer) ui.overlay_timer = lv_timer_create(confirm_tick, 1000, NULL);
    buddy_theme_type(ui.install_page);
    buddy_theme_heading(ui.install_title);
}

void buddy_ui_set_install(buddy_install_stage_t stage, uint32_t received, uint32_t total)
{
    if (!ui.screen) return;
    if (stage == BUDDY_INSTALL_NONE) {
        ui.install_stage = BUDDY_INSTALL_NONE;
        if (ui.install_page) kit_visible(ui.install_page, false);
        refresh_display_power();
        return;
    }
    if (!ui.install_page) create_install_page();
    bool shown = ui.install_stage != BUDDY_INSTALL_NONE;
    ui.install_stage = stage;
    ui.install_tick = lv_tick_get();
    bool failed = stage == BUDDY_INSTALL_FAILED;
    uint32_t percent = stage == BUDDY_INSTALL_CHECKING || stage == BUDDY_INSTALL_RESTARTING ? 100 :
                       total ? (uint32_t)((uint64_t)received * 100 / total) : 0;
    if (percent > 100) percent = 100;
    const int track_w = lv_obj_get_width(ui.install_track);
    lv_obj_set_width(ui.install_fill, LV_MAX(lv_obj_get_height(ui.install_track), track_w * (int)percent / 100));
    lv_obj_set_style_bg_color(ui.install_fill, kit_color(failed ? C_WARNING : C_ACCENT), 0);
    if (ui.install_mascot) lv_obj_set_x(ui.install_mascot, lv_obj_get_x(ui.install_track) + (track_w - ui.install_crab) * (int)percent / 100);
    char buffer[16];
    snprintf(buffer, sizeof(buffer), "%lu%%", (unsigned long)percent);
    kit_set_label(ui.install_percent, buffer);
    kit_set_label(ui.install_title, BT(failed ? BT_UPDATE_STOPPED : BT_INSTALLING_UPDATE));
    kit_set_label(ui.install_stage_label, BT(failed ? BT_UPDATE_FAILED_CURRENT_KEPT : stage == BUDDY_INSTALL_CHECKING ? BT_CHECKING_THE_SIGNATURE :
        stage == BUDDY_INSTALL_RESTARTING ? BT_RESTARTING_INTO_THE_NEW_VERSION : BT_RECEIVING_THE_UPDATE));
    lv_obj_set_style_text_color(ui.install_stage_label, kit_color(failed ? C_WARNING : C_MUTED), 0);
    kit_set_label(ui.install_version, ui.install_detail);
    kit_visible(ui.install_note, !failed);
    kit_visible(ui.install_percent, !failed);
    /* A failure has no percentage; its explanation takes that space and may wrap. */
    lv_obj_set_y(ui.install_stage_label, failed ? lv_obj_get_y(ui.install_percent) : ui.install_stage_y);
    if (!shown) show_overlay(ui.install_page);
    else refresh_display_power();
}

void buddy_ui_set_music_control_callback(buddy_music_control_callback_t callback)
{
    ui.music_control_callback = callback;
    EACH_APP(def) if (def->sender) def->sender(callback);
}

/* The open app, and whether it opened by itself, for the health report and the simulator. */
void buddy_ui_shell_state(buddy_ui_shell_state_t *state)
{
    *state = (buddy_ui_shell_state_t){
        .active_app = (uint32_t)ui.active_app,
        .automatic = ui.active_automatic,
        .offline_automatic = ui.offline_automatic,
        .screen_dimmed = ui.screen_dimmed,
        .screen_off = ui.screen_off,
        .night_hours = ui.night_hours,
        .display_idle_ms = ui.idle_ms,
        .menu_open = ui.menu_open,
        .transition_active = ui.transition_active || ui.startup != NULL,
        .has_stats = ui.have_stats,
        .auto_open_apps = ui.have_stats && ui.stats.auto_open_apps,
        .last_stats_age_ms = ui.screen ? lv_tick_elaps(ui.last_stats_tick) : 0,
        .pc_away = ui.pc_away,
        .install_stage = ui.install_stage,
    };
}

void buddy_ui_refresh_status(void) { refresh_app_cards(); }

void buddy_ui_refresh_footer(void) { refresh_footer(); }

/* App alerts: the newest showing at each urgency, stacked by urgency under approvals and installs. */
void buddy_ui_alert_shown(lv_obj_t *page, unsigned urgency, buddy_mascot_state_t mascot)
{
    unsigned i = 0;
    while (i < ui.alert_count && ui.alerts[i].page != page) ++i;
    if (i == ui.alert_count) {
        if (ui.alert_count >= sizeof(ui.alerts) / sizeof(ui.alerts[0])) return;
        ++ui.alert_count;
    }
    ui.alerts[i].page = page; ui.alerts[i].urgency = urgency > 3 ? 3 : urgency; ui.alerts[i].mascot = mascot;
    raise_overlays();
    ui.mascot_state = BUDDY_MASCOT_STATE_COUNT;
    lv_disp_trig_activity(NULL);
    refresh_display_power();
}

void buddy_ui_alert_hidden(lv_obj_t *page)
{
    for (unsigned i = 0; i < ui.alert_count; ++i)
        if (ui.alerts[i].page == page) { ui.alerts[i] = ui.alerts[--ui.alert_count]; break; }
    refresh_display_power();
}

void buddy_ui_refresh_power(void) { refresh_display_power(); }
