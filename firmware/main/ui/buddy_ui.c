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
#include "buddy_clock_font.h"
#include "buddy_music_font.h"
#include "buddy_ui_motion.h"
#include "buddy_home.h"
#include "buddy_app_icons.h"
#include "buddy_home_logos.h"
#include "buddy_weather_page.h"
#include "buddy_shortcuts_page.h"
#include "buddy_audio_page.h"
#include "buddy_printer_page.h"
#include "buddy_printer_watch.h"
#include "buddy_pins_page.h"
#include "buddy_monitor_scene.h"
#include "buddy_lyrics_view.h"
#include "buddy_alert_scene.h"
#include "buddy_weather_icon.h"
#include "buddy_ui_kit.h"
#include "buddy_app.h"
#include "buddy_timer_app.h"
#include "buddy_music_app.h"
#include "buddy_agents_app.h"

/* Broadcast meter bridge: real channels, shared time, restrained state ink. */
#define C_BG       BUDDY_COLOR_BG
#define C_PRESSED  BUDDY_COLOR_PRESSED
#define C_TEXT     BUDDY_COLOR_TEXT
#define C_MUTED    BUDDY_COLOR_MUTED
#define C_RULE     BUDDY_COLOR_RULE
#define C_ACCENT   BUDDY_COLOR_ACCENT
#define C_WARNING  BUDDY_COLOR_WARNING
#define HISTORY_POINTS 60
#define CLOCK_DELAY_MS 30000U
#define TOUCH_WAKE_POLL_MS 40U
#define BACKLIGHT_RETRY_MS 1000U
#define CONFIRM_TIMEOUT_MS 60000U
#define INSTALL_FAILURE_MS 12000U
#define APP_TRANSITION_MS 1000U
#define C_CLOCK_BG   BUDDY_COLOR_CLOCK_BG
#define C_CLOCK_TEXT BUDDY_COLOR_CLOCK_TEXT
#define C_CLOCK_DATE BUDDY_COLOR_MUTED

/* A tappable CPU or GPU card: load, temperature and model name. The pixel PC beside the cards
 * shows them at work; a compact card writes the load as a percentage and leaves out the rest. */
typedef struct {
    lv_obj_t *button;
    lv_obj_t *name;
    bool compact;
    lv_obj_t *usage;
    lv_obj_t *usage_caption;
    lv_obj_t *temperature;
    lv_obj_t *temperature_caption;
    lv_obj_t *model;
} channel_t;


static struct {
    lv_obj_t *screen, *overview, *details, *empty;
    lv_obj_t *dim_overlay, *about_page, *about_version;
    /* Cased looks: the frame around every surface and the rail along the bottom. */
    lv_obj_t *case_frame, *rail;
    lv_obj_t *monitor_header, *monitor_title, *chooser, *weather_page, *shortcuts_page, *audio_page, *printer_page, *pins_page;
    lv_obj_t *home_page, *game_panel, *game_title, *game_fps, *game_status;
    /* The time and date as the header shows them; apps read them through buddy_ui_env(). */
    char time_text[32], date_text[128];
    buddy_weather_t weather;
    lv_obj_t *music_page;
    lv_obj_t *timer_page;
    lv_obj_t *codex_page, *claude_page;
    lv_obj_t *apps_button, *apps_text, *nav_button;
    lv_obj_t *chooser_title, *app_rows[BUDDY_APP_COUNT], *app_names[BUDDY_APP_COUNT], *app_description[BUDDY_APP_COUNT];
    lv_obj_t *music_link, *music_link_title, *music_link_bars[3];
    /* An app's pill in the footer while another app is open (the running Timer). */
    lv_obj_t *chip;
    lv_obj_t *app_transition, *transition_image;
    lv_obj_t *host, *clock, *date, *status, *dot;
    lv_obj_t *footer, *nav_text, *details_button, *details_text;
    lv_obj_t *memory, *memory_percent, *vram, *vram_note;
    lv_obj_t *tiles[3], *tile_names[3], *memory_bar, *vram_bar, *net_captions[2], *chart_card, *chart_range, *game_fps_unit;
    lv_obj_t *rx, *tx;
    lv_obj_t *chart, *chart_title, *chart_time;
    lv_chart_series_t *cpu_series, *gpu_series;
    lv_obj_t *empty_title, *empty_body, *empty_network;
    lv_obj_t *detail_cpu, *detail_gpu, *detail_uptime;
    lv_obj_t *detail_ssid, *detail_ip, *detail_state, *detail_message;
    lv_obj_t *mascot, *startup, *startup_mascot;
    lv_img_dsc_t startup_frame;
    uint8_t *startup_pixels; /* The doubled crab, in PSRAM; NULL when the theme has none. */
    buddy_mascot_state_t mascot_state;
    uint32_t mascot_started, startup_started, happy_started;
    buddy_app_t active_app;
    buddy_mascot_state_t transition_mascot;
    uint32_t transition_started, manual_monitor_started;
    bool offline_automatic, offline_handled, clock_automatic, menu_open, transition_active, manual_monitor_hold;
    bool pc_launch_pending;
    uint64_t pc_launch_sequence;
    bool screen_dimmed, screen_off, night_hours, wake_touch_active;
    bool backlight_attempted, backlight_target_off;
    uint32_t last_touch_tick, power_tick, idle_ms, backlight_attempt_tick;
    bool music_automatic, music_seen_running, music_launch_pending;
    bool codex_automatic, codex_seen_running, codex_launch_pending;
    bool claude_automatic, claude_seen_running, claude_launch_pending;
    /* The Printer app opens by itself while a print runs, like Media and the agents. */
    bool printer_automatic, printer_seen_active, printer_launch_pending;
    /* Pins seen on this connection, by id; a later new one may open the Pins app. */
    uint32_t pins_ids[8];
    bool pins_seen;
    buddy_music_control_callback_t music_control_callback;
    buddy_confirm_callback_t confirm_callback;
    buddy_confirm_action_t confirm_action;
    uint32_t confirm_started;
    char confirm_detail[BUDDY_CONFIRM_DETAIL_SIZE], install_detail[BUDDY_CONFIRM_DETAIL_SIZE];
    /* The approval prompt, and the alert while a Codex or Claude task waits for the user. */
    kit_prompt_t confirm;
    /* Alerts the apps raise over everything, by urgency (buddy_ui_alert_shown). */
    struct { lv_obj_t *page; unsigned urgency; buddy_mascot_state_t mascot; } alerts[4];
    unsigned alert_count;
    /* A print that finished, failed or paused: the printer's id while it shows, 0 otherwise. */
    kit_prompt_t printer_alert;
    buddy_print_watch_t print_watch;
    buddy_print_alert_t printer_alert_kind;
    uint8_t printer_alert_id, printer_alert_state;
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
    bool music_link_shown;
    bool celebrating;
    channel_t cpu, gpu;
    buddy_stats_t stats;
    buddy_connection_state_t connection;
    char ssid[96], ip[48], message[192];
    bool have_stats, details_visible, gpu_selected, fresh_sample;
    uint32_t last_stats_tick;
    lv_timer_t *history_timer, *mascot_timer;
} ui;

static void refresh_visibility(void);
static void refresh_display_power(void);
static void refresh_footer(void);
static void chooser_layout(void);
static void maybe_auto_app(void);
static lv_obj_t *usage_gauge(lv_obj_t *parent);
static bool music_connected(void);
static void refresh_activity(void);
static void refresh_app_cards(void);
static void animate_destination(void);
static const char *connection_name(void);
static void refresh_home(void);
static void refresh_game(void);
static void hide_printer_alert(void);
static bool printer_offered(void);
static bool pins_offered(void);
static bool printer_printing(void);
static void refresh_printer_alert(buddy_print_alert_t alert, unsigned index);
static void refresh_pins(const buddy_stats_t *stats);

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

static buddy_settings_t view_settings = {.enabled_apps = 1023, .weather_enabled = true, .dim_behavior = 1, .dim_after_seconds = 60, .dim_brightness = 40, .night_enabled = true, .night_start = 1, .night_end = 10, .offline_app = 1};
extern const buddy_app_def_t buddy_clock_app, buddy_timer_app, buddy_music_app, buddy_codex_app, buddy_claude_app;
void buddy_ui_refresh_status(void);
static bool music_connected(void);

const buddy_app_env_t *buddy_ui_env(void)
{
    static buddy_app_env_t env;
    env = (buddy_app_env_t){ .connection = ui.connection, .have_stats = ui.have_stats, .pc_away = ui.pc_away,
        .menu_open = ui.menu_open, .active_app = ui.active_app, .opened_offline = ui.offline_automatic,
        .last_stats_tick = ui.last_stats_tick, .stats = &ui.stats, .settings = &view_settings, .weather = &ui.weather,
        .time_text = ui.time_text, .date_text = ui.date_text, .send = ui.music_control_callback };
    return &env;
}
bool buddy_ui_pc_fresh(void) { return music_connected(); }

static bool app_enabled(buddy_app_t app) { return (unsigned)app < BUDDY_APP_COUNT && (view_settings.enabled_apps & (1U << app)); }

/* App identities and menu content live together; add future apps here. */
static const struct {
    buddy_app_t id;
    buddy_text_key_t title;
    buddy_text_key_t description;
    buddy_mascot_state_t mascot;
} app_catalog[] = {
    { BUDDY_APP_MONITOR, BT_PC_MONITOR, BT_YOUR_PC_S_ACTIVITY_AT_A_GLANCE, BUDDY_MASCOT_WORKING },
    { BUDDY_APP_CLOCK, BT_CLOCK, BT_A_QUIETER_VIEW_OF_THE_TIME, BUDDY_MASCOT_SLEEPING },
    { BUDDY_APP_MUSIC, BT_MUSIC, BT_SPOTIFY_PLAYBACK, BUDDY_MASCOT_MUSIC },
    { BUDDY_APP_TIMER, BT_TIMER, BT_A_COUNTDOWN_FOR_ANYTHING, BUDDY_MASCOT_TYPING },
    { BUDDY_APP_CODEX, BT_CODEX, BT_YOUR_ACCOUNT_LIMITS, BUDDY_MASCOT_TYPING },
    { BUDDY_APP_HOME, BT_HOME, BT_YOUR_BUDDY_AT_A_GLANCE, BUDDY_MASCOT_HAPPY },
    { BUDDY_APP_WEATHER, BT_WEATHER, BT_OUTSIDE_AT_A_GLANCE, BUDDY_MASCOT_CLOUDY },
    { BUDDY_APP_CLAUDE, BT_CLAUDE, BT_YOUR_ACCOUNT_LIMITS, BUDDY_MASCOT_TYPING },
    { BUDDY_APP_SHORTCUTS, BT_SHORTCUTS, BT_YOUR_PC_AT_A_TAP, BUDDY_MASCOT_HAPPY },
    { BUDDY_APP_AUDIO, BT_AUDIO, BT_EVERY_APP_S_VOLUME, BUDDY_MASCOT_MUSIC },
    { BUDDY_APP_PRINTER, BT_PRINTER, BT_YOUR_PRINTS_AT_A_GLANCE, BUDDY_MASCOT_WORKING },
    { BUDDY_APP_PINS, BT_PINS, BT_PINS_DESCRIPTION, BUDDY_MASCOT_HAPPY },
};

static buddy_text_key_t app_short_title(buddy_app_t app, buddy_text_key_t title)
{
    return app == BUDDY_APP_MONITOR ? BT_PC_MONITOR_SHORT : app == BUDDY_APP_CLAUDE ? BT_CLAUDE_SHORT :
        app == BUDDY_APP_MUSIC ? BT_MUSIC_SHORT : title;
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
        ui.confirm_action != BUDDY_CONFIRM_NONE || ui.alert_count || ui.printer_alert_id || ui.install_stage != BUDDY_INSTALL_NONE) {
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
    /* A hidden Pins page decodes nothing; it decodes the pin on screen once it shows. */
    buddy_pins_page_set_visible(ui.active_app == BUDDY_APP_PINS && !ui.menu_open && !ui.screen_off);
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

static void refresh_app_cards(void)
{
    if (!ui.app_description[0] || !ui.menu_open) return;
    char value[96], time[24];
    kit_set_label(ui.app_description[BUDDY_APP_HOME], BT(BT_YOUR_APPS_AND_YOUR_CRAB));
    if (music_connected() && isfinite(ui.stats.cpu_usage) && isfinite(ui.stats.gpu_usage))
        snprintf(value, sizeof(value), BT(BT_CPU_0F_GPU_0F_LINES), ui.stats.cpu_usage, ui.stats.gpu_usage);
    else snprintf(value, sizeof(value), "%s", connection_name());
    kit_set_label(ui.app_description[BUDDY_APP_MONITOR], value);
    kit_set_label(ui.app_description[BUDDY_APP_CLOCK], ui.time_text);
    if (ui.weather.available) {
        char temperature[24];buddy_weather_format_temperature(temperature,sizeof(temperature),ui.weather.temperature_c,view_settings.weather_fahrenheit);
        snprintf(value,sizeof(value),"%s\n%s",temperature,buddy_weather_description(ui.weather.code,ui.weather.is_day));
    }
    else snprintf(value,sizeof(value),"%s",ui.weather.failed ? BT(BT_WEATHER_UNAVAILABLE) : BT(BT_WEATHER_LOADING));
    kit_set_label(ui.app_description[BUDDY_APP_WEATHER],value);
    kit_set_label(ui.app_description[BUDDY_APP_SHORTCUTS], buddy_shortcuts_page_status());
    kit_set_label(ui.app_description[BUDDY_APP_AUDIO], buddy_audio_page_status());
    kit_set_label(ui.app_description[BUDDY_APP_PRINTER], buddy_printer_page_status());
    kit_set_label(ui.app_description[BUDDY_APP_PINS], buddy_pins_page_status());
    kit_set_label(ui.app_description[BUDDY_APP_MUSIC], buddy_music_app.status(value, sizeof(value), false));
    kit_set_label(ui.app_description[BUDDY_APP_TIMER], buddy_timer_app.status(value, sizeof(value), false));
    kit_set_label(ui.app_description[BUDDY_APP_CODEX], buddy_codex_app.status(value, sizeof(value), false));
    kit_set_label(ui.app_description[BUDDY_APP_CLAUDE], buddy_claude_app.status(value, sizeof(value), false));
}

static void refresh_game(void)
{
    if (!ui.game_panel) return;
    bool active = music_connected() && ui.stats.game.active;
    kit_visible(ui.game_panel, active);
    if (!active) return;
    kit_set_label(ui.game_title, ui.stats.game.name);
    char fps[24];
    if (isfinite(ui.stats.game.fps)) snprintf(fps, sizeof(fps), "%.0f", ui.stats.game.fps);
    else snprintf(fps, sizeof(fps), "--");
    kit_set_label(ui.game_fps, fps);
    kit_set_label(ui.game_status, isfinite(ui.stats.game.fps) ? BT(BT_GAME_ACTIVITY_LIVE_FRAME_RATE) :
        strcmp(ui.stats.game.status, "measuring") == 0 ? BT(BT_GAME_ACTIVITY_MEASURING_FPS) : BT(BT_GAME_ACTIVITY_FPS_UNAVAILABLE));
}

static void refresh_home(void)
{
    if (!ui.home_page) return;
    bool wifi = ui.connection == BUDDY_WIFI_READY || ui.connection == BUDDY_PC_CONNECTED ||
        (ui.connection == BUDDY_PC_OFFLINE && ui.ip[0]);
    buddy_home_update(ui.have_stats ? &ui.stats : NULL, music_connected(), wifi, buddy_agent_app_state(BUDDY_APP_CODEX).stale,
                      ui.time_text, ui.date_text, &ui.weather);
}

static void refresh_activity(void)
{
    if (!ui.music_link) return;
    refresh_game();
    /* The smallest monitor header has no room for the now-playing link; Media is in Apps. */
    bool show = BOARD_DISPLAY_HEIGHT >= 400 && ui.active_app == BUDDY_APP_MONITOR && !ui.menu_open && !ui.startup && music_connected() &&
        app_enabled(BUDDY_APP_MUSIC) && ui.stats.music.running && ui.stats.music.available && ui.stats.music.playing;
    if (show != ui.music_link_shown) {
        ui.music_link_shown = show;
        kit_visible(ui.music_link, show);
        lv_obj_set_width(ui.monitor_title, BOARD_DISPLAY_HEIGHT<400 ? BOARD_DISPLAY_WIDTH-160 :
            BOARD_DISPLAY_WIDTH<800 ? (show?BOARD_DISPLAY_WIDTH-218:BOARD_DISPLAY_WIDTH-24) : (show ? 176 : 380));
        lv_obj_set_width(ui.host, BOARD_DISPLAY_WIDTH<800?BOARD_DISPLAY_WIDTH-72:(show ? 176 : 400));
        if (show) buddy_ui_motion_enter(ui.music_link, 6, 180, 0);
        else buddy_ui_motion_cancel(ui.music_link);
    }
    if (show) kit_set_label(ui.music_link_title,
        ui.stats.music.title[0] ? ui.stats.music.title : BT(BT_MUSIC));
    refresh_app_cards();
}

static const char *connection_name(void)
{
    switch (ui.connection) {
    case BUDDY_WIFI_CONNECTING: return BT(BT_JOINING_WI_FI);
    case BUDDY_WIFI_READY: return BT(BT_WAITING_FOR_PC);
    case BUDDY_PC_CONNECTED: return ui.pc_away ? BT(BT_PC_AWAY) : BT(BT_CONNECTED);
    case BUDDY_PC_OFFLINE: return ui.pc_away ? BT(BT_PC_AWAY) : BT(BT_PC_OFFLINE);
    case BUDDY_PROVISIONING: return BT(BT_SETUP_NEEDED);
    default: return BT(BT_CONNECTING);
    }
}

/* The large crab of whichever overlay is on top, if it has one. */
static lv_obj_t *overlay_mascot(void)
{
    if (ui.install_stage != BUDDY_INSTALL_NONE) return ui.install_crab == 96 ? ui.install_mascot : NULL;
    /* Prompts show a pixel picture instead of a crab. */
    return NULL;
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
    if (ui.alert_count) {
        unsigned top = 0;
        for (unsigned i = 1; i < ui.alert_count; ++i) if (ui.alerts[i].urgency > ui.alerts[top].urgency) top = i;
        return ui.alerts[top].mascot;
    }
    if (ui.printer_alert_id) return ui.printer_alert_kind == BUDDY_PRINT_ALERT_FINISHED ? BUDDY_MASCOT_HAPPY :
        ui.printer_alert_kind == BUDDY_PRINT_ALERT_FAILED ? BUDDY_MASCOT_ERROR : BUDDY_MASCOT_THINKING;
    if (ui.transition_active) return ui.transition_mascot;
    if (ui.active_app == BUDDY_APP_HOME) return BUDDY_MASCOT_IDLE;
    /* The crab naps with the PC; the timer keeps its own animation. */
    if (ui.pc_away && ui.active_app != BUDDY_APP_TIMER) return BUDDY_MASCOT_SLEEPING;
    if (ui.active_app == BUDDY_APP_TIMER) return buddy_timer_app.mascot();
    if (ui.active_app == BUDDY_APP_MUSIC)
        return buddy_music_app.mascot();
    if (ui.active_app == BUDDY_APP_CODEX) return buddy_codex_app.mascot();
    if (ui.active_app == BUDDY_APP_CLAUDE) return buddy_claude_app.mascot();
    if (ui.active_app == BUDDY_APP_CLOCK) return buddy_clock_app.mascot();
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
    lv_obj_t *target_image = ui.startup_mascot ? ui.startup_mascot : overlay_mascot() ? overlay_mascot() :
        ui.active_app == BUDDY_APP_CLOCK ? buddy_clock_app.crab() :
        ui.active_app == BUDDY_APP_TIMER ? buddy_timer_app.crab() :
        ui.active_app == BUDDY_APP_CODEX ? buddy_codex_app.crab() :
        ui.active_app == BUDDY_APP_CLAUDE ? buddy_claude_app.crab() :
        ui.active_app == BUDDY_APP_MUSIC ? buddy_music_app.crab() : ui.transition_image;
    lv_img_set_src(target_image, &ui.startup_frame);
    lv_obj_invalidate(target_image);
}

static void feed_mascot(void);

/* The UI heartbeat: timers, pending commands, live indicators and, when the theme has one, the crab. */
static void mascot_tick(lv_timer_t *timer)
{
    (void)timer;
    buddy_timer_app.tick();
    buddy_shortcuts_page_tick();
    buddy_music_app.tick();
    if (ui.startup && lv_tick_elaps(ui.startup_started) >= 2000) {
        dismiss_startup();
    }
    if (ui.transition_active && lv_tick_elaps(ui.transition_started) >= APP_TRANSITION_MS) {
        ui.transition_active = false;
        refresh_visibility();
    }
    maybe_auto_app();
    buddy_home_tick();
    refresh_activity();
    if (ui.active_app == BUDDY_APP_WEATHER && !ui.menu_open) buddy_weather_page_tick();
    /* Playback indicators, not measured audio levels. Stop when hidden. */
    static const uint8_t heights[] = { 4, 7, 10, 13, 10, 7 };
    unsigned beat = (lv_tick_get() / 160U) % 6U;
    if (ui.music_link_shown) {
        for (unsigned i = 0; i < 3; ++i) {
            unsigned height = heights[(beat + i * 2) % 6];
            lv_obj_set_height(ui.music_link_bars[i], height);
            lv_obj_set_y(ui.music_link_bars[i], 22 - (int)height);
        }
    }
    buddy_music_app.animate();
    buddy_codex_app.animate();
    buddy_claude_app.animate();
    /* The approval's time runs out visibly; a waiting task's tile pulses. */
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
    if (ui.active_app == BUDDY_APP_MUSIC && buddy_music_app.crab_still())
        frame = 0;
    const lv_img_dsc_t *source = &buddy_mascot_frames[state][frame];
    if (ui.active_app == BUDDY_APP_MONITOR && !ui.menu_open) lv_img_set_src(ui.mascot, source);
    if (ui.install_stage != BUDDY_INSTALL_NONE && ui.install_crab == 48) lv_img_set_src(ui.install_mascot, source);
    if (ui.startup_mascot || overlay_mascot() || (!ui.menu_open &&
        (ui.active_app == BUDDY_APP_CLOCK || ui.active_app == BUDDY_APP_TIMER ||
         ui.active_app == BUDDY_APP_MUSIC || ui.active_app == BUDDY_APP_CODEX || ui.active_app == BUDDY_APP_CLAUDE || ui.transition_active)))
        update_large_frame(source);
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

static void refresh_visibility(void)
{
    const bool need_setup = ui.connection == BUDDY_PROVISIONING;
    const bool monitor = ui.active_app == BUDDY_APP_MONITOR && !ui.menu_open;
    kit_visible(ui.monitor_header, monitor);
    kit_visible(ui.home_page, ui.active_app == BUDDY_APP_HOME && !ui.menu_open);
    kit_visible(ui.overview, monitor && !ui.details_visible && ui.have_stats && !need_setup);
    kit_visible(ui.empty, monitor && !ui.details_visible && (!ui.have_stats || need_setup));
    kit_visible(ui.details, monitor && ui.details_visible);
    kit_visible(ui.weather_page, ui.active_app == BUDDY_APP_WEATHER && !ui.menu_open);
    kit_visible(ui.shortcuts_page, ui.active_app == BUDDY_APP_SHORTCUTS && !ui.menu_open);
    kit_visible(ui.audio_page, ui.active_app == BUDDY_APP_AUDIO && !ui.menu_open);
    kit_visible(ui.printer_page, ui.active_app == BUDDY_APP_PRINTER && !ui.menu_open);
    kit_visible(ui.pins_page, ui.active_app == BUDDY_APP_PINS && !ui.menu_open);
    buddy_clock_app.show(ui.active_app == BUDDY_APP_CLOCK && !ui.menu_open);
    buddy_music_app.show(ui.active_app == BUDDY_APP_MUSIC && !ui.menu_open);
    buddy_timer_app.show(ui.active_app == BUDDY_APP_TIMER && !ui.menu_open);
    buddy_codex_app.show(ui.active_app == BUDDY_APP_CODEX && !ui.menu_open);
    buddy_claude_app.show(ui.active_app == BUDDY_APP_CLAUDE && !ui.menu_open);
    kit_visible(ui.chooser, ui.menu_open);
    kit_visible(ui.nav_button, !ui.menu_open && !need_setup && (ui.active_app != BUDDY_APP_HOME || app_enabled(BUDDY_APP_CLOCK)));
    kit_visible(ui.details_button, monitor && !need_setup);
    kit_visible(ui.app_transition, monitor && ui.transition_active && !need_setup && !ui.startup);
    lv_label_set_text(ui.nav_text, ui.active_app == BUDDY_APP_HOME ? BT(BT_CLOCK) : BT(BT_HOME));
    lv_label_set_text(ui.details_text, ui.details_visible ? BT(BT_OVERVIEW) : BT(BT_DETAILS));
    lv_label_set_text(ui.apps_text, ui.menu_open ? BT(BT_CLOSE) : BT(BT_APPS));
    if (buddy_theme_case()) {
        rail_button(ui.apps_button, ui.apps_text, ui.menu_open);
        rail_button(ui.details_button, ui.details_text, ui.details_visible);
    } else lv_obj_set_style_text_color(ui.apps_text, kit_color(need_setup ? C_MUTED : C_ACCENT), 0);
    lv_obj_set_style_opa(ui.apps_button, need_setup ? LV_OPA_50 : LV_OPA_COVER, 0);
    if (!ui.menu_open) for (unsigned i = 0; i < BUDDY_APP_COUNT; ++i) buddy_ui_motion_cancel(ui.app_rows[i]);
    chooser_layout();
    refresh_activity();
    refresh_display_power();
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

/* Home leads, the enabled apps follow in their usual order; the open app wears an accent outline. */
static void chooser_layout(void)
{
    static const buddy_app_t order[] = { BUDDY_APP_HOME, BUDDY_APP_MONITOR, BUDDY_APP_CLOCK, BUDDY_APP_MUSIC,
        BUDDY_APP_TIMER, BUDDY_APP_CODEX, BUDDY_APP_WEATHER, BUDDY_APP_CLAUDE, BUDDY_APP_SHORTCUTS, BUDDY_APP_AUDIO, BUDDY_APP_PRINTER, BUDDY_APP_PINS };
    const chooser_grid_t grid = chooser_grid();
    unsigned position = 0;
    for (unsigned i = 0; i < sizeof(order) / sizeof(order[0]); ++i) {
        lv_obj_t *tile = ui.app_rows[order[i]];
        bool shown = order[i] == BUDDY_APP_HOME || (app_enabled(order[i]) && (order[i] != BUDDY_APP_PRINTER || printer_offered()) && (order[i] != BUDDY_APP_PINS || pins_offered())),
            selected = order[i] == ui.active_app;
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
    bool shortcut = ui.chip && buddy_timer_app.chip(!ui.menu_open && !ui.startup && ui.active_app != BUDDY_APP_TIMER &&
        ui.connection != BUDDY_PROVISIONING);
    bool monitor = ui.active_app == BUDDY_APP_MONITOR && !ui.menu_open;
    lv_obj_set_x(ui.footer, monitor ? 274 : 142);
    lv_obj_set_width(ui.footer, monitor ? (shortcut ? 132 : 344) : (shortcut ? 262 : 481));
    /* The footer's middle stays quiet. It speaks only when something needs saying: the
     * weather's source, limits waiting for an update, a PC reconnecting, or why the Clock
     * opened by itself. Home names the version only when asked to in the PC app. */
    buf[0] = '\0';
    if (ui.menu_open) {
    } else if (ui.active_app == BUDDY_APP_HOME) {
        if (view_settings.show_version) snprintf(buf, sizeof(buf), BT(BT_CLAWPAL_VERSION), esp_app_get_description()->version);
    } else if (ui.active_app == BUDDY_APP_WEATHER) {
        snprintf(buf, sizeof(buf), "%s", BT(BT_WEATHER_BY_OPEN_METEO));
    } else if (ui.active_app == BUDDY_APP_MUSIC && buddy_music_app.footer(buf, sizeof(buf), shortcut)) {
    } else if (shortcut) {
    } else if (ui.active_app == BUDDY_APP_CODEX) {
        buddy_codex_app.footer(buf, sizeof(buf), false);
    } else if (ui.active_app == BUDDY_APP_CLAUDE) {
        buddy_claude_app.footer(buf, sizeof(buf), false);
    } else if (ui.active_app == BUDDY_APP_CLOCK) {
        buddy_clock_app.footer(buf, sizeof(buf), false);
    } else if (ui.active_app == BUDDY_APP_MONITOR && ui.have_stats && ui.connection != BUDDY_PC_CONNECTED && ui.connection != BUDDY_PROVISIONING) {
        const unsigned age = lv_tick_elaps(ui.last_stats_tick) / 1000;
        if (age < 60) snprintf(buf, sizeof(buf), BT(BT_LAST_READING_U_S_AGO_RECONNECTING), age);
        else snprintf(buf, sizeof(buf), BT(BT_LAST_READING_U_MIN_AGO_RECONNECTING), age / 60);
    }
    kit_set_label(ui.footer, buf);
    if(BOARD_DISPLAY_WIDTH<800){
        lv_obj_set_pos(ui.footer,104,BOARD_DISPLAY_HEIGHT-30);lv_obj_set_width(ui.footer,BOARD_DISPLAY_WIDTH-208);
        /* The smallest footer has room only for the short hints: the menu's and Home's version. */
        bool hint=BOARD_DISPLAY_HEIGHT>=400||ui.menu_open||ui.active_app==BUDDY_APP_HOME||
            (ui.active_app==BUDDY_APP_MUSIC&&(buddy_music_app.footer(NULL,0,false)&BUDDY_FOOTER_SHORT));
        kit_visible(ui.footer,!monitor&&!shortcut&&hint);kit_visible(ui.chip,shortcut&&!monitor);
    }
    /* On the case's rail the footer speaks in the case's own dark ink. */
    lv_obj_set_style_text_color(ui.footer, kit_color(buddy_theme_case() ? BUDDY_COLOR_FRAME_INK :
        ui.active_app == BUDDY_APP_MONITOR && !ui.menu_open && ui.have_stats &&
        ui.connection != BUDDY_PC_CONNECTED ? C_WARNING : C_MUTED), 0);
}

static void mascot_set_y(void *obj, int32_t value)
{
    lv_obj_set_y(obj, (lv_coord_t)value);
}

static void animate_destination(void)
{
    lv_obj_t *objects[] = { ui.overview, ui.details, ui.empty, ui.music_page, ui.timer_page, ui.codex_page, ui.claude_page, ui.home_page, ui.weather_page, ui.shortcuts_page, ui.audio_page, ui.printer_page, ui.pins_page,
 };
    for (unsigned i = 0; i < sizeof(objects) / sizeof(objects[0]); ++i)
        buddy_ui_motion_cancel(objects[i]);
    buddy_clock_app.settle();
    buddy_codex_app.settle();
    buddy_claude_app.settle();
    for (unsigned i = 0; i < BUDDY_APP_COUNT; ++i) buddy_ui_motion_cancel(ui.app_rows[i]);
    if (ui.menu_open) {
        for (unsigned i = 0; i < BUDDY_APP_COUNT; ++i)
            buddy_ui_motion_enter(ui.app_rows[i], 12, 180, (uint16_t)(i * 20U));
    } else if (ui.active_app == BUDDY_APP_CLOCK) {
        buddy_clock_app.enter();
    } else {
        lv_obj_t *destination = ui.active_app == BUDDY_APP_WEATHER ? ui.weather_page : ui.active_app == BUDDY_APP_SHORTCUTS ? ui.shortcuts_page : ui.active_app == BUDDY_APP_AUDIO ? ui.audio_page : ui.active_app == BUDDY_APP_PRINTER ? ui.printer_page : ui.active_app == BUDDY_APP_PINS ? ui.pins_page : ui.active_app == BUDDY_APP_HOME ? ui.home_page : ui.active_app == BUDDY_APP_MUSIC ? ui.music_page :
            ui.active_app == BUDDY_APP_CODEX ? ui.codex_page :
            ui.active_app == BUDDY_APP_CLAUDE ? ui.claude_page :
            ui.active_app == BUDDY_APP_TIMER ? ui.timer_page : ui.details_visible ? ui.details :
            ui.have_stats && ui.connection != BUDDY_PROVISIONING ? ui.overview : ui.empty;
        buddy_ui_motion_enter(destination, 8, 200, 0);
    }
}

static void begin_app_transition(void)
{
    if (!buddy_theme.app_flourish) { ui.transition_active = false; return; }
    if (ui.active_app == BUDDY_APP_HOME || ui.active_app == BUDDY_APP_WEATHER || ui.active_app == BUDDY_APP_SHORTCUTS || ui.active_app == BUDDY_APP_AUDIO || ui.active_app == BUDDY_APP_PRINTER || ui.active_app == BUDDY_APP_PINS) { ui.transition_active = false; return; }
    if (ui.active_app == BUDDY_APP_MUSIC || ui.active_app == BUDDY_APP_TIMER || ui.active_app == BUDDY_APP_CODEX || ui.active_app == BUDDY_APP_CLAUDE) {
        ui.transition_active = false;
        if (!ui.startup) update_large_frame(&buddy_mascot_frames[mascot_state()][0]);
        return;
    }
    ui.transition_active = true;
    ui.transition_started = lv_tick_get();
    lv_obj_t *actor = NULL; int end_y = BOARD_DISPLAY_WIDTH<800 ? BOARD_DISPLAY_HEIGHT-148 : 336;
    ui.transition_mascot = BUDDY_MASCOT_HAPPY;
    if (ui.active_app == BUDDY_APP_CLOCK) buddy_clock_app.hop(&actor, &end_y, &ui.transition_mascot);
    if (!actor) actor = ui.app_transition;
    ui.mascot_state = BUDDY_MASCOT_STATE_COUNT;
    if (!ui.startup) update_large_frame(&buddy_mascot_frames[ui.transition_mascot][0]);
    lv_anim_del(buddy_clock_app.crab(), mascot_set_y);
    lv_anim_del(ui.app_transition, mascot_set_y);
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
    ui.clock_automatic = app == BUDDY_APP_CLOCK && ui.offline_automatic;
    ui.music_automatic = app == BUDDY_APP_MUSIC && automatic;
    ui.codex_automatic = app == BUDDY_APP_CODEX && automatic;
    ui.claude_automatic = app == BUDDY_APP_CLAUDE && automatic;
    ui.printer_automatic = app == BUDDY_APP_PRINTER && automatic;
    ui.details_visible = false;
    if (changed) begin_app_transition();
    refresh_footer();
    refresh_visibility();
    animate_destination();
}

/* The PC reports at least one printer, so the Printer app has something to show. */
static bool printer_offered(void)
{
    return ui.have_stats && ui.stats.printers.present && ui.stats.printers.count > 0;
}

/* The PC has the Pins app: its tile shows even with nothing pinned, to explain the shortcut. */
static bool pins_offered(void)
{
    return ui.have_stats && ui.stats.pins.present;
}

/* A print is being prepared, printed or is paused on some printer. */
static bool printer_printing(void)
{
    if (!ui.have_stats || !ui.stats.printers.present) return false;
    for (unsigned i = 0; i < ui.stats.printers.count; ++i) if (buddy_print_active(ui.stats.printers.items[i].state)) return true;
    return false;
}

static buddy_app_t preferred_connected_app(void)
{
    return ui.stats.auto_open_codex && ui.stats.codex.running && app_enabled(BUDDY_APP_CODEX) ? BUDDY_APP_CODEX :
        ui.stats.auto_open_claude && ui.stats.claude.running && app_enabled(BUDDY_APP_CLAUDE) ? BUDDY_APP_CLAUDE :
        ui.stats.auto_open_printer && printer_printing() && app_enabled(BUDDY_APP_PRINTER) ? BUDDY_APP_PRINTER :
        ui.stats.auto_open_music && ui.stats.music.running && app_enabled(BUDDY_APP_MUSIC) ? BUDDY_APP_MUSIC : BUDDY_APP_HOME;
}

static void maybe_auto_app(void)
{
    if (ui.connection == BUDDY_PROVISIONING || ui.menu_open || ui.startup) return;
    uint32_t age = lv_tick_elaps(ui.last_stats_tick);
    bool fresh_pc = ui.have_stats && pc_live() && age < CLOCK_DELAY_MS;
    /* A locked PC keeps reporting; it counts as away from the moment it locked. */
    if (ui.pc_away && ui.connection == BUDDY_PC_CONNECTED) age = lv_tick_elaps(ui.away_tick);
    if (fresh_pc) ui.offline_handled = false;
    /* Each connection chooses from a fresh frame, so old Spotify/Codex state
     * cannot send a newly connected PC to the wrong app. Timers keep running. */
    if (ui.pc_launch_pending && fresh_pc && ui.stats.sequence != ui.pc_launch_sequence) {
        ui.pc_launch_pending = ui.music_launch_pending = ui.codex_launch_pending = ui.claude_launch_pending = ui.printer_launch_pending = false;
        activate_app(preferred_connected_app(), true);
        return;
    }
    if (fresh_pc) {
        if (!ui.stats.auto_open_music) ui.music_launch_pending = false;
        if (!ui.stats.auto_open_codex) ui.codex_launch_pending = false;
        if (!ui.stats.auto_open_claude) ui.claude_launch_pending = false;
        if (!ui.stats.auto_open_printer) ui.printer_launch_pending = false;
        /* Switching an app's option off releases its automatic selection only.
         * A manually opened Music/Codex/Claude/Printer view remains selected. */
        if ((ui.music_automatic && !ui.stats.auto_open_music) || (ui.codex_automatic && !ui.stats.auto_open_codex) ||
            (ui.claude_automatic && !ui.stats.auto_open_claude) || (ui.printer_automatic && !ui.stats.auto_open_printer)) {
            activate_app(BUDDY_APP_HOME, false);
            return;
        }
    }
    if (buddy_timer_app.holds_screen()) return;
    if (ui.offline_automatic && ui.have_stats &&
        fresh_pc) {
        ui.music_launch_pending = false;
        ui.codex_launch_pending = false; ui.claude_launch_pending = false; ui.printer_launch_pending = false;
        activate_app(preferred_connected_app(), true);
    } else if (!fresh_pc && !ui.offline_handled && age >= CLOCK_DELAY_MS) {
        ui.offline_handled = true;
        buddy_app_t destination = (buddy_app_t)view_settings.offline_app;
        if (!app_enabled(destination)) destination = BUDDY_APP_HOME;
        activate_app(destination, true);
    } else if (app_enabled(BUDDY_APP_CODEX) && ui.codex_launch_pending && fresh_pc && ui.stats.codex.running &&
               (ui.active_app == BUDDY_APP_HOME || ui.active_app == BUDDY_APP_MONITOR || ui.active_app == BUDDY_APP_MUSIC ||
                (ui.offline_automatic))) {
        ui.codex_launch_pending = false; ui.claude_launch_pending = false;
        ui.music_launch_pending = false;
        activate_app(BUDDY_APP_CODEX, true);
    } else if (ui.active_app == BUDDY_APP_CODEX && ui.codex_automatic && fresh_pc && !ui.stats.codex.running) {
        ui.music_launch_pending = false;
        activate_app(preferred_connected_app(), true);
    } else if (app_enabled(BUDDY_APP_CLAUDE) && ui.claude_launch_pending && fresh_pc && ui.stats.claude.running &&
               (ui.active_app == BUDDY_APP_HOME || ui.active_app == BUDDY_APP_MONITOR || ui.active_app == BUDDY_APP_MUSIC ||
                (ui.offline_automatic))) {
        ui.claude_launch_pending = false;
        ui.music_launch_pending = false;
        activate_app(BUDDY_APP_CLAUDE, true);
    } else if (ui.active_app == BUDDY_APP_CLAUDE && ui.claude_automatic && fresh_pc && !ui.stats.claude.running) {
        ui.music_launch_pending = false;
        activate_app(preferred_connected_app(), true);
    } else if (app_enabled(BUDDY_APP_PRINTER) && ui.printer_launch_pending && fresh_pc && printer_printing() &&
               (ui.active_app == BUDDY_APP_HOME || ui.active_app == BUDDY_APP_MONITOR || ui.active_app == BUDDY_APP_MUSIC ||
                (ui.offline_automatic))) {
        ui.printer_launch_pending = false;
        ui.music_launch_pending = false;
        activate_app(BUDDY_APP_PRINTER, true);
    } else if (ui.active_app == BUDDY_APP_PRINTER && ui.printer_automatic && fresh_pc && !printer_printing()) {
        ui.music_launch_pending = false;
        activate_app(preferred_connected_app(), true);
    } else if (ui.active_app == BUDDY_APP_MUSIC && ui.music_automatic && fresh_pc && !ui.stats.music.running) {
        activate_app(BUDDY_APP_HOME, false);
    } else if (app_enabled(BUDDY_APP_MUSIC) && ui.music_launch_pending && fresh_pc && ui.stats.music.running &&
               (ui.active_app == BUDDY_APP_HOME || ui.active_app == BUDDY_APP_MONITOR || (ui.offline_automatic))) {
        ui.music_launch_pending = false;
        activate_app(BUDDY_APP_MUSIC, true);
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
    buddy_ui_select_app(app);
}

static void activity_clicked(lv_event_t *event)
{
    buddy_ui_select_app((buddy_app_t)(uintptr_t)lv_event_get_user_data(event));
}

static void refresh_connection(void)
{
    const bool connected = ui.connection == BUDDY_PC_CONNECTED;
    const uint32_t ink = connected ? C_ACCENT : C_WARNING;
    lv_label_set_text(ui.status, connection_name());
    lv_obj_set_style_text_color(ui.status, kit_color(ink), 0);
    lv_obj_set_style_bg_color(ui.dot, kit_color(ink), 0);
    lv_label_set_text(ui.detail_ssid, ui.ssid[0] ? ui.ssid : BT(BT_NOT_CONFIGURED));
    lv_label_set_text(ui.detail_ip, ui.ip[0] ? ui.ip : BT(BT_NOT_ASSIGNED));
    lv_label_set_text(ui.detail_state, connection_name());
    lv_obj_set_style_text_color(ui.detail_state, kit_color(ink), 0);
    lv_label_set_text(ui.detail_message, buddy_retranslate_copy(ui.message));

    switch (ui.connection) {
    case BUDDY_PROVISIONING:
        lv_label_set_text(ui.empty_title, BT(BT_LET_S_CONNECT_YOUR_BUDDY));
        lv_label_set_text(ui.empty_body, ui.message[0] ? buddy_retranslate_copy(ui.message) :
            BT(BT_FINISH_WI_FI_SETUP_USING_CLAWPAL_ON_YOUR_PC));
        break;
    case BUDDY_WIFI_CONNECTING:
        lv_label_set_text(ui.empty_title, BT(BT_JOINING_YOUR_WI_FI));
        lv_label_set_text(ui.empty_body, ui.message[0] ? buddy_retranslate_copy(ui.message) :
            BT(BT_BUDDY_IS_RECONNECTING_TO_YOUR_SAVED_NETWORK_YOUR_PC));
        break;
    case BUDDY_PC_CONNECTED:
        lv_label_set_text(ui.empty_title, BT(BT_CONNECTED_TO_YOUR_PC));
        lv_label_set_text(ui.empty_body, BT(BT_WAITING_FOR_THE_FIRST_SENSOR_READING));
        break;
    default:
        if (ui.pc_away) {
            lv_label_set_text(ui.empty_title, BT(BT_YOUR_PC_IS_LOCKED_OR_ASLEEP));
            lv_label_set_text(ui.empty_body, BT(BT_CLAWPAL_PICKS_UP_AGAIN_WHEN_YOU_RE_BACK));
            break;
        }
        lv_label_set_text(ui.empty_title, BT(BT_READY_WHEN_YOUR_PC_IS));
        lv_label_set_text(ui.empty_body, ui.message[0] ? buddy_retranslate_copy(ui.message) :
            BT(BT_KEEP_CLAWPAL_RUNNING_IN_YOUR_PC_S_TRAY_BOTH));
        break;
    }
    char network[152];
    if (ui.ssid[0] && ui.ip[0]) snprintf(network, sizeof(network), "%s  /  %s", ui.ssid, ui.ip);
    else snprintf(network, sizeof(network), "%s", ui.ssid[0] ? ui.ssid : BT(BT_WI_FI_NOT_CONFIGURED));
    lv_label_set_text(ui.empty_network, network);

    const uint32_t value_ink = connected ? C_TEXT : C_MUTED;
    lv_obj_t *values[] = {ui.cpu.usage, ui.gpu.usage, ui.cpu.temperature,
        ui.gpu.temperature, ui.memory, ui.vram, ui.rx, ui.tx};
    for (unsigned i = 0; i < sizeof(values) / sizeof(values[0]); ++i)
        lv_obj_set_style_text_color(values[i], kit_color(value_ink), 0);
    buddy_monitor_scene_update(NULL, connected);
    buddy_music_app_refresh();
    buddy_codex_app.refresh(); buddy_claude_app.refresh();
    refresh_footer();
    refresh_visibility();
}

static void select_channel(bool gpu)
{
    ui.gpu_selected = gpu;
    /* The selected card wears an accent outline and drives the history chart. */
    lv_obj_set_style_border_opa(ui.cpu.button, gpu ? LV_OPA_TRANSP : LV_OPA_COVER, 0);
    lv_obj_set_style_border_opa(ui.gpu.button, gpu ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    lv_obj_set_style_text_color(ui.cpu.name, kit_color(gpu ? C_TEXT : C_ACCENT), 0);
    lv_obj_set_style_text_color(ui.gpu.name, kit_color(gpu ? C_ACCENT : C_TEXT), 0);
    lv_chart_hide_series(ui.chart, ui.cpu_series, gpu);
    lv_chart_hide_series(ui.chart, ui.gpu_series, !gpu);
    lv_label_set_text(ui.chart_title, gpu ? BT(BT_GPU_LOAD_60_SECONDS) : BT(BT_CPU_LOAD_60_SECONDS));
}

static void channel_clicked(lv_event_t *event)
{
    select_channel(lv_event_get_user_data(event) != NULL);
}

static void nav_clicked(lv_event_t *event)
{
    (void)event;
    if (ui.connection == BUDDY_PROVISIONING) return;
    buddy_ui_select_app(ui.active_app == BUDDY_APP_HOME ? BUDDY_APP_CLOCK : BUDDY_APP_HOME);
}

static void details_clicked(lv_event_t *event)
{
    (void)event;
    if (ui.connection == BUDDY_PROVISIONING || ui.active_app != BUDDY_APP_MONITOR) return;
    ui.details_visible = !ui.details_visible;
    refresh_visibility();
    animate_destination();
}

static void create_channel(channel_t *channel, const char *name, bool gpu)
{
    channel->button = kit_surface_card(ui.overview, 16);
    lv_obj_add_flag(channel->button, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(channel->button, kit_color(C_PRESSED), LV_STATE_PRESSED);
    lv_obj_set_style_border_color(channel->button, kit_color(C_ACCENT), 0);
    lv_obj_set_style_border_width(channel->button, buddy_theme.border_w, 0);
    lv_obj_set_style_border_opa(channel->button, LV_OPA_TRANSP, 0);
    /* Square looks mark the chosen card with an orange bar along its foot instead of an outline. */
    if (buddy_theme.square) lv_obj_set_style_border_side(channel->button, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_add_event_cb(channel->button, channel_clicked, LV_EVENT_CLICKED, gpu ? (void *)1 : NULL);
    channel->name = kit_text(channel->button, name, 0, 0, 100, &buddy_language_font_20, C_TEXT);
    channel->usage = kit_text(channel->button, "--", 0, 0, 100, &buddy_language_font_32, C_TEXT);
    channel->usage_caption = kit_text(channel->button, BT(BT_LOAD), 0, 0, 100, &buddy_language_font_14, C_MUTED);
    channel->temperature = kit_text(channel->button, "--", 0, 0, 100, &buddy_language_font_32, C_TEXT);
    channel->temperature_caption = kit_text(channel->button, BT(BT_TEMPERATURE), 0, 0, 100, &buddy_language_font_14, C_MUTED);
    channel->model = kit_text(channel->button, BT(BT_WAITING_FOR_SENSORS), 0, 0, 100, &buddy_language_font_14, C_MUTED);
}

/* Card interior: the name, then load and temperature side by side with their captions, and the
 * model along the foot when the card is tall enough (Details always names it). A card under
 * 110 pixels keeps the name and the two numbers only. */
static void channel_layout(channel_t *channel, int x, int y, int width, int height, const lv_font_t *font)
{
    lv_obj_set_pos(channel->button, x, y);
    lv_obj_set_size(channel->button, width, height);
    channel->compact = height < 110;
    int pad = channel->compact ? 12 : 16, column = (width - 2 * pad) / 2, number_h = lv_font_get_line_height(font);
    int number_y = channel->compact ? 32 : 44;
    lv_obj_set_pos(channel->name, pad, channel->compact ? 6 : 12);
    lv_obj_set_size(channel->name, width - 2 * pad, 26);
    lv_obj_t *numbers[] = { channel->usage, channel->temperature }, *captions[] = { channel->usage_caption, channel->temperature_caption };
    for (unsigned i = 0; i < 2; ++i) {
        lv_obj_set_style_text_font(numbers[i], font, 0);
        lv_obj_set_pos(numbers[i], pad + (int)i * column, number_y);
        lv_obj_set_size(numbers[i], column - 8, number_h);
        lv_obj_set_pos(captions[i], pad + (int)i * column, number_y + number_h);
        lv_obj_set_size(captions[i], column - 8, 20);
        kit_visible(captions[i], !channel->compact);
    }
    kit_visible(channel->model, height >= 140);
    lv_obj_set_pos(channel->model, pad, height - pad - 20);
    lv_obj_set_size(channel->model, width - 2 * pad, 20);
}

static lv_obj_t *meter_bar(lv_obj_t *parent)
{
    lv_obj_t *bar = kit_progress_bar(parent, 0, 0, 10);
    lv_obj_set_style_radius(bar, buddy_theme_round(LV_RADIUS_CIRCLE), LV_PART_MAIN);
    lv_obj_set_style_radius(bar, buddy_theme_round(LV_RADIUS_CIRCLE), LV_PART_INDICATOR);
    lv_bar_set_range(bar, 0, 100);
    return bar;
}

/* Memory, GPU memory and network tiles: name, reading, and a usage bar or rates. */
static void tile_layout(unsigned i, int x, int y, int width, int height)
{
    lv_obj_set_pos(ui.tiles[i], x, y);
    lv_obj_set_size(ui.tiles[i], width, height);
    lv_obj_set_pos(ui.tile_names[i], 14, 12);
    lv_obj_set_size(ui.tile_names[i], i == 2 ? width - 28 : width - 28 - 92, 20);
    if (i == 2) {
        int row = (height - 34 - 8) / 2;
        for (unsigned k = 0; k < 2; ++k) {
            lv_obj_t *value = k ? ui.tx : ui.rx;
            lv_obj_set_pos(ui.net_captions[k], 14, 38 + (int)k * row + 4);
            lv_obj_set_size(ui.net_captions[k], 80, 20);
            lv_obj_set_pos(value, 94, 38 + (int)k * row);
            lv_obj_set_size(value, width - 108, 26);
        }
        return;
    }
    lv_obj_t *note = i ? ui.vram_note : ui.memory_percent, *value = i ? ui.vram : ui.memory, *bar = i ? ui.vram_bar : ui.memory_bar;
    lv_obj_set_pos(note, width - 14 - 88, 12);
    lv_obj_set_size(note, 88, 20);
    lv_obj_set_pos(value, 14, 34);
    lv_obj_set_size(value, width - 28, 32);
    lv_obj_set_pos(bar, 14, height - 20);
    lv_obj_set_size(bar, width - 28, 6);
}

/* The history chart and the game panel share one card. */
static void chart_layout(int x, int y, int width, int height)
{
    lv_obj_t *cards[] = { ui.chart_card, ui.game_panel };
    for (unsigned i = 0; i < 2; ++i) {
        lv_obj_set_pos(cards[i], x, y);
        lv_obj_set_size(cards[i], width, height);
    }
    lv_obj_set_pos(ui.chart_title, 14, 10);
    lv_obj_set_size(ui.chart_title, width - 28 - 110, 20);
    lv_obj_set_pos(ui.chart_range, width - 14 - 110, 10);
    lv_obj_set_pos(ui.chart, 14, 34);
    lv_obj_set_size(ui.chart, width - 28, height - 44);
    lv_obj_set_pos(ui.game_title, 14, 10);
    lv_obj_set_size(ui.game_title, width - 28 - 150, 27);
    lv_obj_set_pos(ui.game_status, 14, height - 30);
    lv_obj_set_size(ui.game_status, width - 28 - 150, 20);
    lv_obj_set_pos(ui.game_fps, width - 14 - 150, (height - 70) / 2);
    lv_obj_set_pos(ui.game_fps_unit, width - 14 - 150, (height - 70) / 2 + 52);
}

static lv_coord_t history_value(float value)
{
    if (!isfinite(value) || value < 0) return LV_CHART_POINT_NONE;
    return (lv_coord_t)lroundf(fminf(value, 100));
}

static void history_tick(lv_timer_t *timer)
{
    (void)timer;
    const bool fresh = ui.have_stats && ui.fresh_sample && ui.connection == BUDDY_PC_CONNECTED;
    lv_chart_set_next_value(ui.chart, ui.cpu_series,
                           fresh ? history_value(ui.stats.cpu_usage) : LV_CHART_POINT_NONE);
    lv_chart_set_next_value(ui.chart, ui.gpu_series,
                           fresh ? history_value(ui.stats.gpu_usage) : LV_CHART_POINT_NONE);
    ui.fresh_sample = false;
    buddy_codex_app.second(); buddy_claude_app.second();
    refresh_footer();
}

static void create_details(void)
{
    ui.details = kit_box(ui.screen, 28, 105, 744, 314);
    kit_text(ui.details, BT(BT_YOUR_PC), 0, 0, 435, &buddy_language_font_24, C_TEXT);
    kit_text(ui.details, BT(BT_CPU), 0, 47, 430, &buddy_language_font_14, C_MUTED);
    ui.detail_cpu = kit_text(ui.details, BT(BT_WAITING_FOR_READINGS), 0, 69, 424, &buddy_language_font_16, C_TEXT);
    lv_obj_set_height(ui.detail_cpu, 43);
    kit_text(ui.details, BT(BT_GPU), 0, 126, 430, &buddy_language_font_14, C_MUTED);
    ui.detail_gpu = kit_text(ui.details, BT(BT_WAITING_FOR_READINGS), 0, 148, 424, &buddy_language_font_16, C_TEXT);
    lv_obj_set_height(ui.detail_gpu, 43);
    kit_text(ui.details, BT(BT_PC_UPTIME), 0, 207, 210, &buddy_language_font_14, C_MUTED);
    ui.detail_uptime = kit_text(ui.details, "--", 0, 232, 420, &buddy_language_font_24, C_TEXT);
    kit_rule(ui.details, 461, 0, 1, 295);
    kit_text(ui.details, BT(BT_CONNECTION), 490, 0, 254, &buddy_language_font_24, C_TEXT);
    kit_text(ui.details, BT(BT_WI_FI_NETWORK), 490, 47, 254, &buddy_language_font_14, C_MUTED);
    ui.detail_ssid = kit_text(ui.details, BT(BT_NOT_CONFIGURED), 490, 69, 254, &buddy_language_font_16, C_TEXT);
    lv_obj_set_height(ui.detail_ssid, 43);
    kit_text(ui.details, BT(BT_BUDDY_S_ADDRESS), 490, 126, 254, &buddy_language_font_14, C_MUTED);
    ui.detail_ip = kit_text(ui.details, BT(BT_NOT_ASSIGNED), 490, 148, 254, &buddy_language_font_16, C_TEXT);
    ui.detail_state = kit_text(ui.details, BT(BT_JOINING_WI_FI), 490, 204, 254, &buddy_language_font_20, C_WARNING);
    ui.detail_message = kit_text(ui.details, "", 490, 238, 254, &buddy_language_font_14, C_MUTED);
    lv_obj_set_height(ui.detail_message, 65);
}

static bool music_connected(void)
{
    return ui.have_stats && ui.connection == BUDDY_PC_CONNECTED &&
           lv_tick_elaps(ui.last_stats_tick) < CLOCK_DELAY_MS;
}

/* Quick durations, including a Pomodoro-length focus block. */

static void create_app_surfaces(void)
{
    ui.home_page = buddy_home_create(ui.screen, activity_clicked, buddy_weather_page_draw_mark);
    buddy_clock_app.create(ui.screen);

    ui.weather_page = buddy_weather_page_create(ui.screen);
    ui.shortcuts_page = buddy_shortcuts_page_create(ui.screen);
    ui.audio_page = buddy_audio_page_create(ui.screen);
    ui.printer_page = buddy_printer_page_create(ui.screen);
    ui.pins_page = buddy_pins_page_create(ui.screen);
    ui.music_page = buddy_music_app.create(ui.screen);
    ui.timer_page = buddy_timer_app.create(ui.screen);
    ui.codex_page = buddy_codex_app.create(ui.screen);
    ui.claude_page = buddy_claude_app.create(ui.screen);

    ui.chooser = kit_box(ui.screen, 0, 0, 800, 440);
    lv_obj_set_style_bg_color(ui.chooser, kit_color(C_BG), 0);
    lv_obj_set_style_bg_opa(ui.chooser, LV_OPA_COVER, 0);
    ui.chooser_title = kit_text(ui.chooser, BT(BT_APPS), 28, 20, 744, &buddy_language_font_32, C_TEXT);
    /* Each tile: the app's icon, its name, then a line or two of what it shows now. The smallest
     * screen keeps the icon and name, centred. */
    const chooser_grid_t grid = chooser_grid();
    const bool wide = BOARD_DISPLAY_WIDTH >= 800, tiny = BOARD_DISPLAY_HEIGHT < 400;
    const int inner = grid.width - 2 * grid.pad, name_y = grid.pad + grid.icon + (wide ? 12 : tiny ? 4 : 6);
    for (unsigned i = 0; i < sizeof(app_catalog) / sizeof(app_catalog[0]); ++i) {
        lv_obj_t *tile = kit_surface_card(ui.chooser, wide ? 14 : 12);
        if (buddy_theme.square) lv_obj_set_style_border_side(tile, LV_BORDER_SIDE_BOTTOM, 0);
        ui.app_rows[i] = tile;
        lv_obj_set_size(tile, grid.width, grid.height);
        /* A finger that slides off a tile is scrolling or changing its mind, not choosing it. */
        lv_obj_add_flag(tile, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(tile, LV_OBJ_FLAG_PRESS_LOCK);
        lv_obj_set_style_bg_color(tile, kit_color(C_PRESSED), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(tile, LV_OPA_COVER, LV_STATE_PRESSED);
        lv_obj_add_event_cb(tile, app_clicked, LV_EVENT_CLICKED, (void *)(uintptr_t)app_catalog[i].id);
        buddy_app_icon_create(tile, (buddy_app_t)i, tiny ? (grid.width - grid.icon) / 2 : grid.pad, grid.pad, grid.icon);
        const int name_w = tiny ? grid.width : wide ? grid.width - grid.pad - 4 : inner;
        const lv_font_t *name_font = wide ? &buddy_language_font_20 : tiny ? &buddy_language_font_14 : &buddy_language_font_16;
        /* A name too long for its tile takes its short form, such as Claude for Claude Code. */
        lv_point_t full;
        lv_txt_get_size(&full, BT(app_catalog[i].title), name_font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        const char *name = full.x > name_w ? BT(app_short_title(app_catalog[i].id, app_catalog[i].title)) : BT(app_catalog[i].title);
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

    /* Short reconnect flourish lives over the trace, away from readings and Apps. */
    ui.app_transition = kit_box(ui.screen, 336, 336, 128, 104);
    lv_obj_set_style_bg_color(ui.app_transition, kit_color(C_BG), 0);
    lv_obj_set_style_bg_opa(ui.app_transition, LV_OPA_COVER, 0);
    ui.transition_image = lv_img_create(ui.app_transition);
    lv_obj_set_pos(ui.transition_image, 16, 0);
    lv_img_set_antialias(ui.transition_image, false);
    lv_obj_clear_flag(ui.transition_image, LV_OBJ_FLAG_CLICKABLE);
}

#include "buddy_compact_layout.inc"

/* Themes without a mascot hide each crab and let the neighbouring content take its place.
 * Objects stay in their creation order, which the compact layout relies on. */
static void theme_layout(void)
{
    lv_obj_t *numbers[] = { ui.cpu.usage, ui.gpu.usage };
    for (unsigned i = 0; i < sizeof(numbers) / sizeof(numbers[0]); ++i) buddy_theme_numerals(numbers[i]);
    if (buddy_theme_has_mascot()) return;
    const bool compact = BOARD_DISPLAY_WIDTH < 800, tiny = BOARD_DISPLAY_HEIGHT < 400;
    lv_obj_t *crabs[] = { ui.mascot, ui.transition_image };
    for (unsigned i = 0; i < sizeof(crabs) / sizeof(crabs[0]); ++i) kit_visible(crabs[i], false);
    lv_obj_set_x(ui.monitor_title, compact ? 12 : 28);
    lv_obj_set_x(ui.host, compact ? 12 : 29);
    if (compact && !tiny) lv_obj_set_x(ui.status, 12);
}

/* Cased looks: the rail's buttons wear the case's dark ink and press a shade darker; the timer
 * pill is a dark block on the orange, clear of the frame below it. */
static void cased_footer(void)
{
    if (!buddy_theme_case()) return;
    lv_obj_t *buttons[] = { ui.apps_button, ui.details_button, ui.nav_button };
    for (unsigned i = 0; i < sizeof(buttons) / sizeof(buttons[0]); ++i)
        lv_obj_set_style_bg_color(buttons[i], lv_color_darken(kit_color(BUDDY_COLOR_FRAME), LV_OPA_20), LV_STATE_PRESSED);
    lv_obj_set_style_text_color(ui.nav_text, kit_color(BUDDY_COLOR_FRAME_INK), 0);
    rail_button(ui.apps_button, ui.apps_text, false);
    rail_button(ui.details_button, ui.details_text, false);
    /* The square screen's now-playing chip sits in the header's corner; keep it inside the frame. */
    if (BOARD_DISPLAY_WIDTH < 800 && BOARD_DISPLAY_HEIGHT >= 400)
        lv_obj_set_pos(ui.music_link, BOARD_DISPLAY_WIDTH - 150 - buddy_theme_frame(), buddy_theme_frame());
}

/* Heavy-type looks set page names and big readings below display size in the heavy weight too. */
static void theme_headings(void)
{
    lv_obj_t *headings[] = { ui.monitor_title, ui.clock, ui.memory, ui.vram };
    for (unsigned i = 0; i < sizeof(headings) / sizeof(headings[0]); ++i) buddy_theme_heading(headings[i]);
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
    ui.screen = lv_obj_create(NULL);
    lv_obj_remove_style_all(ui.screen);
    lv_obj_set_size(ui.screen, BOARD_DISPLAY_WIDTH, BOARD_DISPLAY_HEIGHT);
    lv_obj_set_style_bg_color(ui.screen, kit_color(C_BG), 0);
    lv_obj_set_style_bg_opa(ui.screen, LV_OPA_COVER, 0);
    lv_obj_set_style_text_font(ui.screen, &buddy_language_font_16, 0);
    lv_obj_clear_flag(ui.screen, LV_OBJ_FLAG_SCROLLABLE);

    ui.monitor_header = kit_box(ui.screen, 0, 0, 800, 85);
    ui.mascot = lv_img_create(ui.monitor_header);
    lv_img_set_antialias(ui.mascot, false);
    lv_obj_set_pos(ui.mascot, 28, 17);
    lv_obj_clear_flag(ui.mascot, LV_OBJ_FLAG_CLICKABLE);
    ui.monitor_title = kit_text(ui.monitor_header, BT(BT_PC_MONITOR), 88, 20, 380, &buddy_language_font_24, C_TEXT);
    ui.host = kit_text(ui.monitor_header, BT(BT_CLAWPAL), 89, 53, 400, &buddy_language_font_14, C_MUTED);
    ui.music_link = kit_box(ui.monitor_header, 282, 13, 234, 58);
    lv_obj_add_flag(ui.music_link, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_bg_color(ui.music_link, kit_color(C_PRESSED), 0);
    lv_obj_set_style_bg_opa(ui.music_link, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(ui.music_link, kit_color(C_RULE), LV_STATE_PRESSED);
    lv_obj_set_style_radius(ui.music_link, buddy_theme_round(8), 0);
    lv_obj_add_event_cb(ui.music_link, activity_clicked, LV_EVENT_CLICKED, (void *)(uintptr_t)BUDDY_APP_MUSIC);
    kit_text(ui.music_link, BT(BT_NOW_PLAYING), 39, 6, 180, &buddy_language_font_14, C_ACCENT);
    ui.music_link_title = kit_text(ui.music_link, BT(BT_MUSIC), 12, 29, 210, &buddy_language_font_20, C_TEXT);
    lv_obj_set_height(ui.music_link_title, 26);
    for (unsigned i = 0; i < 3; ++i) {
        ui.music_link_bars[i] = kit_box(ui.music_link, 13 + (int)i * 7, 14, 3, 8);
        lv_obj_set_style_bg_color(ui.music_link_bars[i], kit_color(C_ACCENT), 0);
        lv_obj_set_style_bg_opa(ui.music_link_bars[i], LV_OPA_COVER, 0);
    }
    ui.clock = kit_text(ui.monitor_header, "--:--", 530, 18, 110, &buddy_language_font_24, C_TEXT);
    lv_obj_set_style_text_align(ui.clock, LV_TEXT_ALIGN_RIGHT, 0);
    ui.date = kit_text(ui.monitor_header, "", 654, 24, 118, &buddy_language_font_14, C_MUTED);
    lv_obj_set_style_text_align(ui.date, LV_TEXT_ALIGN_RIGHT, 0);
    ui.dot = kit_box(ui.monitor_header, 581, 58, 6, 6);
    lv_obj_set_style_radius(ui.dot, buddy_theme_round(LV_RADIUS_CIRCLE), 0);
    lv_obj_set_style_bg_opa(ui.dot, LV_OPA_COVER, 0);
    ui.status = kit_text(ui.monitor_header, BT(BT_JOINING_WI_FI), 598, 52, 174, &buddy_language_font_14, C_WARNING);
    lv_obj_set_style_text_align(ui.status, LV_TEXT_ALIGN_RIGHT, 0);
    kit_rule(ui.monitor_header, 28, 84, 744, 1);

    ui.overview = kit_box(ui.screen, 28, 96, 744, 340);
    /* The pixel PC stands on the page in the top row's first slot, the CPU and GPU cards after it. */
    buddy_monitor_scene_create(ui.overview);
    buddy_monitor_scene_place(2, 2, 4);
    create_channel(&ui.cpu, BT(BT_CPU), false);
    create_channel(&ui.gpu, BT(BT_GPU), true);
    channel_layout(&ui.cpu, 160, 0, 286, 148, &buddy_language_font_32);
    channel_layout(&ui.gpu, 458, 0, 286, 148, &buddy_language_font_32);
    const char *tile_names[] = { BT(BT_MEMORY), BT(BT_GPU_MEMORY), BT(BT_NETWORK) };
    for (unsigned i = 0; i < 3; ++i) {
        ui.tiles[i] = kit_surface_card(ui.overview, 14);
        ui.tile_names[i] = kit_text(ui.tiles[i], tile_names[i], 0, 0, 100, &buddy_language_font_14, C_MUTED);
    }
    ui.memory = kit_text(ui.tiles[0], "--", 0, 0, 100, &buddy_language_font_24, C_TEXT);
    ui.memory_percent = kit_text(ui.tiles[0], BT(BT_WAITING_FOR_READINGS), 0, 0, 100, &buddy_language_font_14, C_MUTED);
    lv_obj_set_style_text_align(ui.memory_percent, LV_TEXT_ALIGN_RIGHT, 0);
    ui.memory_bar = meter_bar(ui.tiles[0]);
    ui.vram = kit_text(ui.tiles[1], "--", 0, 0, 100, &buddy_language_font_24, C_TEXT);
    ui.vram_note = kit_text(ui.tiles[1], BT(BT_WAITING_FOR_READINGS), 0, 0, 100, &buddy_language_font_14, C_MUTED);
    lv_obj_set_style_text_align(ui.vram_note, LV_TEXT_ALIGN_RIGHT, 0);
    ui.vram_bar = meter_bar(ui.tiles[1]);
    ui.net_captions[0] = kit_text(ui.tiles[2], BT(BT_DOWN), 0, 0, 80, &buddy_language_font_14, C_MUTED);
    ui.net_captions[1] = kit_text(ui.tiles[2], BT(BT_UP), 0, 0, 80, &buddy_language_font_14, C_MUTED);
    ui.rx = kit_text(ui.tiles[2], "--", 0, 0, 100, &buddy_language_font_20, C_TEXT);
    ui.tx = kit_text(ui.tiles[2], "--", 0, 0, 100, &buddy_language_font_20, C_TEXT);
    lv_obj_set_style_text_align(ui.rx, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_style_text_align(ui.tx, LV_TEXT_ALIGN_RIGHT, 0);
    for (unsigned i = 0; i < 3; ++i) tile_layout(i, (int)i * 252, 160, 240, 96);

    ui.chart_card = kit_surface_card(ui.overview, 14);
    ui.chart_title = kit_text(ui.chart_card, BT(BT_CPU_LOAD_60_SECONDS), 0, 0, 100, &buddy_language_font_14, C_MUTED);
    ui.chart_range = kit_text(ui.chart_card, "0 - 100%", 0, 0, 110, &buddy_language_font_14, C_MUTED);
    lv_obj_set_style_text_align(ui.chart_range, LV_TEXT_ALIGN_RIGHT, 0);
    ui.chart = lv_chart_create(ui.chart_card);
    lv_obj_remove_style_all(ui.chart);
    lv_chart_set_type(ui.chart, LV_CHART_TYPE_LINE);
    lv_chart_set_range(ui.chart, LV_CHART_AXIS_PRIMARY_Y, 0, 100);
    lv_chart_set_point_count(ui.chart, HISTORY_POINTS);
    lv_chart_set_div_line_count(ui.chart, 2, 0);
    lv_obj_set_style_line_color(ui.chart, kit_color(C_RULE), LV_PART_MAIN);
    lv_obj_set_style_line_width(ui.chart, 1, LV_PART_MAIN);
    lv_obj_set_style_line_width(ui.chart, buddy_theme.chart_w, LV_PART_ITEMS);
    lv_obj_set_style_size(ui.chart, 0, LV_PART_INDICATOR);
    lv_obj_clear_flag(ui.chart, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    ui.cpu_series = lv_chart_add_series(ui.chart, kit_color(C_ACCENT), LV_CHART_AXIS_PRIMARY_Y);
    ui.gpu_series = lv_chart_add_series(ui.chart, kit_color(C_ACCENT), LV_CHART_AXIS_PRIMARY_Y);
    lv_chart_set_all_value(ui.chart, ui.cpu_series, LV_CHART_POINT_NONE);
    lv_chart_set_all_value(ui.chart, ui.gpu_series, LV_CHART_POINT_NONE);

    ui.game_panel = kit_surface_card(ui.overview, 14);
    ui.game_title = kit_text(ui.game_panel, "", 0, 0, 100, &buddy_language_font_20, C_TEXT);
    ui.game_status = kit_text(ui.game_panel, "", 0, 0, 100, &buddy_language_font_14, C_MUTED);
    ui.game_fps = kit_text(ui.game_panel, "--", 0, 0, 150, &buddy_language_font_48, C_ACCENT);
    lv_obj_set_style_text_align(ui.game_fps, LV_TEXT_ALIGN_RIGHT, 0);
    ui.game_fps_unit = kit_text(ui.game_panel, BT(BT_FPS), 0, 0, 150, &buddy_language_font_14, C_MUTED);
    lv_obj_set_style_text_align(ui.game_fps_unit, LV_TEXT_ALIGN_RIGHT, 0);
    chart_layout(0, 268, 744, 72);
    kit_visible(ui.game_panel, false);

    create_details();
    ui.empty = kit_box(ui.screen, 28, 111, 744, 306);
    ui.empty_title = kit_text(ui.empty, BT(BT_JOINING_YOUR_WI_FI), 0, 42, 736, &buddy_language_font_32, C_TEXT);
    ui.empty_body = kit_text(ui.empty, "", 0, 100, 710, &buddy_language_font_20, C_MUTED);
    lv_label_set_long_mode(ui.empty_body, LV_LABEL_LONG_WRAP);
    lv_obj_set_height(ui.empty_body, 123);
    ui.empty_network = kit_text(ui.empty, "", 0, 248, 736, &buddy_language_font_16, C_ACCENT);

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
    ui.chip = buddy_timer_app.chip_create(ui.screen);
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
    ui.details_button = kit_box(ui.screen, 136, 436, 120, 44);
    lv_obj_add_flag(ui.details_button, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(ui.details_button, kit_color(C_PRESSED), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(ui.details_button, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_set_style_radius(ui.details_button, buddy_theme_round(8), 0);
    lv_obj_add_event_cb(ui.details_button, details_clicked, LV_EVENT_CLICKED, NULL);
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
    buddy_clock_app.layout();
    buddy_music_app.layout();
    buddy_timer_app.layout();
    buddy_codex_app.layout();
    buddy_claude_app.layout();
    theme_layout();
    buddy_clock_app.theme();
    buddy_music_app.theme();
    buddy_timer_app.theme();
    buddy_codex_app.theme();
    buddy_claude_app.theme();
    cased_footer();
    theme_headings();
    select_channel(false);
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
    buddy_codex_app.connection(state);
    if (state == BUDDY_PROVISIONING) {
        /* Setup instructions always remain accessible, including after Clock. */
        dismiss_startup();
        ui.active_app = BUDDY_APP_MONITOR;
        ui.clock_automatic = false;
        ui.music_automatic = false;
        ui.music_launch_pending = false;
        ui.codex_automatic = false; ui.claude_automatic = false;
        ui.codex_launch_pending = false; ui.claude_launch_pending = false;
        ui.menu_open = false;
        ui.details_visible = false;
        ui.transition_active = false;
        ui.manual_monitor_hold = false;
        lv_anim_del(buddy_clock_app.crab(), mascot_set_y);
        lv_anim_del(ui.app_transition, mascot_set_y);
    }
    set_string(ui.ssid, sizeof(ui.ssid), ssid);
    set_string(ui.ip, sizeof(ui.ip), ip);
    set_string(ui.message, sizeof(ui.message), detail);
    if (state != BUDDY_PC_CONNECTED) ui.fresh_sample = false;
    buddy_music_app.connection(state);
    buddy_shortcuts_page_set_connected(state == BUDDY_PC_CONNECTED);
    buddy_audio_page_set_connected(state == BUDDY_PC_CONNECTED);
    buddy_printer_page_update(NULL, state == BUDDY_PC_CONNECTED && ui.have_stats);
    if (state != BUDDY_PC_CONNECTED) { buddy_pins_page_update(NULL, false); memset(ui.pins_ids, 0, sizeof(ui.pins_ids)); ui.pins_seen = false; }
    if (state == BUDDY_PROVISIONING) hide_printer_alert();
    refresh_connection();
}

static void channel_reading(channel_t *channel, float usage, float temperature, const char *name)
{
    char buf[32];
    if (isfinite(usage) && usage >= 0) snprintf(buf, sizeof(buf), channel->compact ? "%.0f%%" : "%.0f", fminf(usage, 100));
    else snprintf(buf, sizeof(buf), "--");
    lv_label_set_text(channel->usage, buf);
    lv_obj_set_style_text_color(channel->usage,
        kit_color(ui.connection != BUDDY_PC_CONNECTED ? C_MUTED : isfinite(usage) && usage >= 90 ? C_WARNING : C_TEXT), 0);
    if (isfinite(temperature)) snprintf(buf, sizeof(buf), "%.0f\xC2\xB0" "C", temperature);
    else snprintf(buf, sizeof(buf), "--");
    lv_label_set_text(channel->temperature, buf);
    lv_obj_set_style_text_color(channel->temperature,
        kit_color(ui.connection != BUDDY_PC_CONNECTED ? C_MUTED :
              isfinite(temperature) && temperature >= 85 ? C_WARNING : C_TEXT), 0);
    lv_label_set_text(channel->model, name && name[0] ? name : BT(BT_SENSOR_UNAVAILABLE));
}

static void memory_reading(lv_obj_t *label, float used, float total)
{
    char buf[64];
    if (isfinite(used) && used >= 0 && isfinite(total) && total > 0)
        snprintf(buf, sizeof(buf), BT(BT_1F_0F_GB), used / 1024.f, total / 1024.f);
    else snprintf(buf, sizeof(buf), "--");
    lv_label_set_text(label, buf);
}

static void network_reading(lv_obj_t *label, double bytes_per_second)
{
    char buf[40];
    if (!isfinite(bytes_per_second) || bytes_per_second < 0) snprintf(buf, sizeof(buf), "--");
    else if (bytes_per_second >= 1e9) snprintf(buf, sizeof(buf), BT(BT_1F_GB_S), bytes_per_second / 1e9);
    else if (bytes_per_second >= 1e6) snprintf(buf, sizeof(buf), BT(BT_1F_MB_S), bytes_per_second / 1e6);
    else if (bytes_per_second >= 1e3) snprintf(buf, sizeof(buf), BT(BT_0F_KB_S), bytes_per_second / 1e3);
    else snprintf(buf, sizeof(buf), "%.0f B/s", bytes_per_second);
    lv_label_set_text(label, buf);
}

void buddy_ui_update_stats(const buddy_stats_t *stats)
{
    if (!ui.screen || !stats) return;
    /* The protocol has already authenticated, ordered, and validated this frame. */
    if (!ui.have_stats) {
        ui.celebrating = true;
        ui.happy_started = lv_tick_get();
    }
    if (stats->codex.running && !ui.codex_seen_running) {
        ui.codex_launch_pending = stats->auto_open_codex && !buddy_timer_app.holds_screen() &&
            (ui.active_app == BUDDY_APP_HOME || ui.active_app == BUDDY_APP_MONITOR || ui.active_app == BUDDY_APP_MUSIC ||
             (ui.offline_automatic));
    }
    if (!stats->codex.running || !stats->auto_open_codex) ui.codex_launch_pending = false;
    ui.codex_seen_running = stats->codex.running;
    if (stats->claude.running && !ui.claude_seen_running) {
        ui.claude_launch_pending = stats->auto_open_claude && !buddy_timer_app.holds_screen() &&
            (ui.active_app == BUDDY_APP_HOME || ui.active_app == BUDDY_APP_MONITOR || ui.active_app == BUDDY_APP_MUSIC ||
             (ui.offline_automatic));
    }
    if (!stats->claude.running || !stats->auto_open_claude) ui.claude_launch_pending = false;
    ui.claude_seen_running = stats->claude.running;
    bool printing = false;
    for (unsigned i = 0; stats->printers.present && i < stats->printers.count; ++i) printing |= buddy_print_active(stats->printers.items[i].state);
    if (printing && !ui.printer_seen_active) {
        ui.printer_launch_pending = stats->auto_open_printer && !buddy_timer_app.holds_screen() &&
            (ui.active_app == BUDDY_APP_HOME || ui.active_app == BUDDY_APP_MONITOR || ui.active_app == BUDDY_APP_MUSIC ||
             (ui.offline_automatic));
    }
    if (!printing || !stats->auto_open_printer) ui.printer_launch_pending = false;
    ui.printer_seen_active = printing;
    /* Consume each launch edge once; manual Clock and active timer keep priority. */
    if (stats->music.running && !ui.music_seen_running) {
        ui.music_launch_pending = stats->auto_open_music && !buddy_timer_app.holds_screen() &&
            (ui.active_app == BUDDY_APP_HOME || ui.active_app == BUDDY_APP_MONITOR ||
             (ui.offline_automatic));
    }
    if (!stats->music.running || !stats->auto_open_music) ui.music_launch_pending = false;
    ui.music_seen_running = stats->music.running;
    bool away_changed = stats->away != ui.pc_away;
    if (stats->away && !ui.pc_away) ui.away_tick = lv_tick_get();
    if (away_changed) ui.offline_handled = false;
    ui.pc_away = stats->away;
    buddy_shortcuts_page_update(stats);
    buddy_audio_page_update(stats);
    ui.stats = *stats;
    unsigned alert_index = 0;
    buddy_print_alert_t print_alert = buddy_print_watch_update(&ui.print_watch, &stats->printers, &alert_index);
    ui.have_stats = true;
    ui.fresh_sample = true;
    ui.last_stats_tick = lv_tick_get();
    ui.manual_monitor_hold = false;
    lv_label_set_text(ui.host, stats->hostname[0] ? stats->hostname : BT(BT_PAIRED_PC));
    channel_reading(&ui.cpu, stats->cpu_usage, stats->cpu_temperature, stats->cpu_name);
    channel_reading(&ui.gpu, stats->gpu_usage, stats->gpu_temperature, stats->gpu_name);
    buddy_monitor_scene_update(stats, ui.connection == BUDDY_PC_CONNECTED);
    memory_reading(ui.memory, stats->memory_used_mb, stats->memory_total_mb);
    memory_reading(ui.vram, stats->vram_used_mb, stats->vram_total_mb);
    char buf[64];
    if (isfinite(stats->memory_usage) && stats->memory_usage >= 0)
        snprintf(buf, sizeof(buf), BT(BT_0F_IN_USE), fminf(stats->memory_usage, 100));
    else snprintf(buf, sizeof(buf), BT(BT_SENSOR_UNAVAILABLE));
    lv_label_set_text(ui.memory_percent, buf);
    lv_bar_set_value(ui.memory_bar, isfinite(stats->memory_usage) ? (int)fminf(fmaxf(stats->memory_usage, 0), 100) : 0, LV_ANIM_OFF);
    lv_bar_set_value(ui.vram_bar, isfinite(stats->vram_used_mb) && isfinite(stats->vram_total_mb) && stats->vram_total_mb > 0 ?
        (int)fminf(100.f, stats->vram_used_mb / stats->vram_total_mb * 100) : 0, LV_ANIM_OFF);
    if (isfinite(stats->vram_used_mb) && isfinite(stats->vram_total_mb) && stats->vram_total_mb > 0)
        snprintf(buf, sizeof(buf), BT(BT_0F_IN_USE), fminf(100.f, stats->vram_used_mb / stats->vram_total_mb * 100));
    else snprintf(buf, sizeof(buf), BT(BT_SENSOR_UNAVAILABLE));
    lv_label_set_text(ui.vram_note, buf);
    network_reading(ui.rx, stats->network_rx_bps);
    network_reading(ui.tx, stats->network_tx_bps);
    lv_label_set_text(ui.detail_cpu, stats->cpu_name[0] ? stats->cpu_name : BT(BT_SENSOR_UNAVAILABLE));
    lv_label_set_text(ui.detail_gpu, stats->gpu_name[0] ? stats->gpu_name : BT(BT_SENSOR_UNAVAILABLE));
    const unsigned days = (unsigned)(stats->uptime_s / 86400);
    const unsigned hours = (unsigned)(stats->uptime_s / 3600 % 24);
    const unsigned minutes = (unsigned)(stats->uptime_s / 60 % 60);
    if (days) snprintf(buf, sizeof(buf), BT(BT_U_D_U_H_U_MIN), days, hours, minutes);
    else snprintf(buf, sizeof(buf), BT(BT_U_H_U_MIN), hours, minutes);
    lv_label_set_text(ui.detail_uptime, buf);
    buddy_music_app.update(stats);
    buddy_codex_app.update(stats); buddy_claude_app.update(stats);
    buddy_printer_page_update(&stats->printers, true);
    refresh_pins(stats);
    if (away_changed) refresh_connection();
    maybe_auto_app();
    buddy_codex_app.update_late();
    refresh_printer_alert(app_enabled(BUDDY_APP_PRINTER) ? print_alert : BUDDY_PRINT_ALERT_NONE, alert_index);
    refresh_footer();
    refresh_visibility();
}

void buddy_ui_set_clock(const char *time_text, const char *date_text, bool night_hours)
{
    if (!ui.screen) return;
    ui.night_hours = night_hours;
    lv_label_set_text(ui.clock, time_text && time_text[0] ? time_text : "--:--");
    lv_label_set_text(ui.date, date_text ? date_text : "");
    snprintf(ui.time_text, sizeof(ui.time_text), "%s", time_text && time_text[0] ? time_text : "--:--");
    snprintf(ui.date_text, sizeof(ui.date_text), "%s", date_text ? date_text : "");
    buddy_clock_app.time_changed();
    refresh_home();
    refresh_app_cards();
    refresh_display_power();
}

void buddy_ui_set_weather(const buddy_weather_t *weather)
{
    if (!ui.screen || !weather) return;
    ui.weather = *weather;
    buddy_weather_page_update(weather);
    refresh_home();
    buddy_clock_app.weather_changed(weather);
}

bool buddy_ui_select_app(buddy_app_t app)
{
    if (!ui.screen || !app_enabled(app)) return false;
    if (app != BUDDY_APP_MONITOR && ui.connection == BUDDY_PROVISIONING) return false;
    ui.menu_open = false;
    ui.offline_handled = ui.connection != BUDDY_PC_CONNECTED;
    ui.pc_launch_pending = false;
    ui.music_launch_pending = false;
    ui.codex_launch_pending = false; ui.claude_launch_pending = false; ui.printer_launch_pending = false;
    ui.manual_monitor_hold = app == BUDDY_APP_HOME || app == BUDDY_APP_MONITOR || app == BUDDY_APP_MUSIC || app == BUDDY_APP_CODEX || app == BUDDY_APP_CLAUDE;
    ui.manual_monitor_started = lv_tick_get();
    activate_app(app, false);
    return true;
}

void buddy_ui_apply_settings(const buddy_settings_t *settings)
{
    bool changed_offline = view_settings.offline_app != settings->offline_app;
    view_settings = *settings;
    buddy_language_set(settings->language);
    if (!ui.screen) return;
    if (changed_offline && ui.offline_automatic) activate_app((buddy_app_t)settings->offline_app, true);
    buddy_timer_app.settings(settings, app_enabled(BUDDY_APP_TIMER));
    buddy_home_apply_settings(settings);
    buddy_clock_app.settings(settings, app_enabled(BUDDY_APP_CLOCK));
    if (!app_enabled(ui.active_app)) activate_app(BUDDY_APP_HOME, false);
    if (!app_enabled(BUDDY_APP_PRINTER)) hide_printer_alert();
    buddy_ui_set_weather(&ui.weather); refresh_app_cards();
    refresh_visibility(); refresh_connection(); buddy_music_app_refresh(); buddy_codex_app.refresh(); buddy_claude_app.refresh(); refresh_home(); refresh_footer();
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

/* ---- Full-screen overlays: the approval prompt, the needs-you alert and the install screen ---- */

/* Overlays stack by urgency: an install above an approval above an alert, the dim shield above all. */
static void raise_overlays(void)
{
    if (ui.printer_alert.page && ui.printer_alert_id) lv_obj_move_foreground(ui.printer_alert.page);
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

/* ---- The print alert: a print the display watched finished, failed or paused ---- */

static void hide_printer_alert(void)
{
    if (!ui.printer_alert_id) return;
    ui.printer_alert_id = 0;
    ui.printer_alert_kind = BUDDY_PRINT_ALERT_NONE;
    kit_visible(ui.printer_alert.page, false);
    refresh_display_power();
}

static void printer_alert_clicked(lv_event_t *event)
{
    bool show = lv_event_get_user_data(event) != NULL;
    uint8_t id = ui.printer_alert_id;
    hide_printer_alert();
    if (!show || !app_enabled(BUDDY_APP_PRINTER)) return;
    buddy_printer_page_show(id);
    buddy_ui_select_app(BUDDY_APP_PRINTER);
}

/* A new alert replaces the one on screen; it leaves by a tap, or once its printer starts
 * another print or drops off the PC's list. Nothing here reaches the PC or the printer. */
/* The Pins page follows telemetry. With auto-open on in the PC app, a pin the user has just made
 * opens the app on it; pins already there when the PC connects never do. */
static void refresh_pins(const buddy_stats_t *stats)
{
    buddy_pins_page_update(stats->pins.present ? &stats->pins : NULL, stats->pins.present && ui.connection == BUDDY_PC_CONNECTED);
    if (!stats->pins.present) {
        memset(ui.pins_ids, 0, sizeof(ui.pins_ids));
        ui.pins_seen = false;
        if (ui.active_app == BUDDY_APP_PINS) activate_app(BUDDY_APP_HOME, false);
        return;
    }
    uint8_t fresh = 0;
    for (unsigned i = 0; i < stats->pins.count; ++i) {
        uint8_t id = stats->pins.items[i].id;
        if (ui.pins_ids[id / 32] & (1U << (id % 32))) continue;
        ui.pins_ids[id / 32] |= 1U << (id % 32);
        fresh = id;
    }
    bool first = !ui.pins_seen;
    ui.pins_seen = true;
    if (first || !fresh || !stats->auto_open_pins || !app_enabled(BUDDY_APP_PINS) || buddy_timer_app.holds_screen() || ui.menu_open ||
        ui.connection != BUDDY_PC_CONNECTED) return;
    buddy_pins_page_show(fresh);
    if (ui.active_app != BUDDY_APP_PINS) activate_app(BUDDY_APP_PINS, false);
}

static void refresh_printer_alert(buddy_print_alert_t alert, unsigned index)
{
    const buddy_printers_t *printers = &ui.stats.printers;
    if (alert == BUDDY_PRINT_ALERT_NONE || index >= printers->count || ui.connection == BUDDY_PROVISIONING) {
        if (!ui.printer_alert_id) return;
        const buddy_printer_t *current = NULL;
        for (unsigned i = 0; printers->present && i < printers->count; ++i)
            if (printers->items[i].id == ui.printer_alert_id) current = &printers->items[i];
        if (!current || ui.connection == BUDDY_PROVISIONING ||
            (current->state != ui.printer_alert_state && buddy_print_active(current->state))) hide_printer_alert();
        return;
    }
    const buddy_printer_t *p = &printers->items[index];
    if (!ui.printer_alert.page) kit_prompt_create(&ui.printer_alert, ui.screen, printer_alert_clicked);
    ui.printer_alert_id = p->id;
    ui.printer_alert_kind = alert;
    ui.printer_alert_state = p->state;
    bool finished = alert == BUDDY_PRINT_ALERT_FINISHED, failed = alert == BUDDY_PRINT_ALERT_FAILED;
    uint32_t ink = finished ? C_ACCENT : C_WARNING;
    kit_visible(ui.printer_alert.logo, false);
    lv_label_set_text(ui.printer_alert.eyebrow, BT(finished ? BT_PRINT_FINISHED_TITLE : failed ? BT_PRINT_FAILED_TITLE : BT_PRINT_PAUSED_TITLE));
    lv_obj_set_style_text_color(ui.printer_alert.eyebrow, kit_color(ink), 0);
    lv_label_set_text(ui.printer_alert.title, p->file[0] ? p->file : p->name);
    lv_label_set_text(ui.printer_alert.body, BT(finished ? BT_PRINT_FINISHED_BODY : failed ? BT_PRINT_FAILED_BODY :
        p->reason == BUDDY_PRINT_REASON_FILAMENT ? BT_PRINT_FILAMENT_BODY : p->reason == BUDDY_PRINT_REASON_ERROR ? BT_PRINT_ERROR_BODY : BT_PRINT_PAUSED_BODY));
    ui.printer_alert.rows = 0;
    kit_prompt_row(&ui.printer_alert, BT(BT_PRINTER), p->name);
    if (!finished) {
        char value[16];
        snprintf(value, sizeof(value), "%u%%", (unsigned)p->progress);
        kit_prompt_row(&ui.printer_alert, BT(BT_PRINT_PROGRESS_LABEL), value);
        kit_prompt_row(&ui.printer_alert, BT(BT_PRINT_CODE_LABEL), p->error);
    }
    lv_label_set_text(ui.printer_alert.secondary_label, BT(BT_CLOSE));
    lv_label_set_text(ui.printer_alert.primary_label, BT(BT_PRINT_SHOW_PRINTER));
    kit_prompt_primary(ui.printer_alert.primary, ui.printer_alert.primary_label, C_ACCENT);
    buddy_alert_scene_set(ui.printer_alert.scene, BUDDY_ALERT_SCENE_PRINTER, ink, p);
    kit_prompt_layout(&ui.printer_alert, false);
    show_overlay(ui.printer_alert.page);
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
    buddy_shortcuts_page_set_sender(callback);
    buddy_audio_page_set_sender(callback);
    buddy_pins_page_set_sender(callback);
    buddy_music_app.sender(callback);
}

buddy_ui_state_t buddy_ui_get_state(void)
{
    uint32_t timer_remaining_s, timer_duration_s; bool timer_running, timer_completed;
    buddy_timer_app_state(&timer_remaining_s, &timer_running, &timer_duration_s, &timer_completed);
    buddy_agent_app_state_t codex = buddy_agent_app_state(BUDDY_APP_CODEX), claude = buddy_agent_app_state(BUDDY_APP_CLAUDE);
    return (buddy_ui_state_t) {
        .timer_remaining_s = timer_remaining_s, .timer_running = timer_running,
        .timer_duration_s = timer_duration_s, .timer_completed = timer_completed,
        .active_app = (uint32_t)ui.active_app,
        .clock_automatic = ui.clock_automatic,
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
        .music_running = ui.have_stats && ui.stats.music.running,
        .music_available = music_connected() && ui.stats.music.available,
        .music_automatic = ui.music_automatic,
        .codex_running = ui.have_stats && ui.stats.codex.running,
        .claude_running = ui.have_stats && ui.stats.claude.running,
        .codex_available = codex.available, .claude_available = claude.available,
        .codex_stale = codex.stale, .claude_stale = claude.stale,
        .codex_automatic = ui.codex_automatic,
        .claude_automatic = ui.claude_automatic,
        .codex_tasks_available = codex.tasks_available, .claude_tasks_available = claude.tasks_available,
        .codex_tasks_stale = codex.tasks_stale, .claude_tasks_stale = claude.tasks_stale,
        .codex_working_count = codex.tasks_available ? ui.stats.codex.activity.working_count : 0,
        .claude_working_count = claude.tasks_available ? ui.stats.claude.activity.working_count : 0,
        .codex_task_count = codex.tasks_available ? ui.stats.codex.activity.total_count : 0,
        .claude_task_count = claude.tasks_available ? ui.stats.claude.activity.total_count : 0,
        .game_active = music_connected() && ui.stats.game.active,
        .pc_away = ui.pc_away,
        .needs_you = buddy_agent_app_needs_you(),
        .install_stage = ui.install_stage,
        .printer_automatic = ui.printer_automatic,
        .printer_alert = ui.printer_alert_id ? (uint32_t)ui.printer_alert_kind : 0,
        .game_fps = music_connected() && ui.stats.game.active ? ui.stats.game.fps : NAN,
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
