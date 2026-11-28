#pragma once
/* The one shape every display app has.
 *
 * An app is a `buddy_app_def_t`: a const entry that names the app, says which screens it has a
 * layout for, and hands the shell a few hooks. The shell (buddy_ui.c) builds every app's page at
 * start, shows the one that is open, routes each telemetry frame to every app, asks the apps
 * which of them wants the screen, and draws the Apps menu and Home from the same list. Nothing
 * outside an app's own files names it, apart from its line in buddy_apps.c.
 *
 * Every hook may be NULL. Built-in apps are listed in buddy_apps.c; the plugin host adds one
 * entry of this same type per plugin slot after them, so keep the struct free of anything a
 * loaded app could not provide. docs/ADDING-AN-APP.md walks through a new app from start to finish. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "lvgl.h"
#ifndef BUDDY_LANGUAGE_LVGL
#define BUDDY_LANGUAGE_LVGL
#endif
#include "buddy_language.h"
#include "buddy_mascot.h"
#include "buddy_model.h"
#include "buddy_settings.h"
#include "buddy_ui.h"

/* The screens an app has a layout for: 800 x 480, 480 x 480 and 320 x 240. */
#define BUDDY_APP_SIZE_WIDE   1u
#define BUDDY_APP_SIZE_SQUARE 2u
#define BUDDY_APP_SIZE_SMALL  4u
#define BUDDY_APP_SIZE_ALL    7u

/* Other apps may open by themselves over this one, and when it closes by itself it hands the
 * screen back to Home rather than to the next app that wants it (Home, PC Monitor, Media). */
#define BUDDY_APP_YIELDS      1u
/* The app can be the one shown while the PC is away (Settings > Screen > offline app). */
#define BUDDY_APP_OFFLINE     2u
/* Always on and always first in the Apps menu; it cannot be switched off (Home only). */
#define BUDDY_APP_ALWAYS      4u
/* The only app while the display waits for Wi-Fi setup; it explains what to do (PC Monitor). */
#define BUDDY_APP_SETUP       8u
/* Home's footer button opens this app instead of Home (the Clock). */
#define BUDDY_APP_FROM_HOME   16u

/* A line-art icon on a 100 x 100 grid, scaled to the icon's size. */
typedef struct {
    lv_draw_ctx_t *ctx;
    lv_area_t area;
    int size;
    lv_draw_line_dsc_t line;
    lv_draw_rect_dsc_t rect;
} buddy_icon_pen_t;

typedef struct buddy_app_def {
    /* A stable number: Home's order and the offline app were saved as numbers before settings
     * schema 14, and the PC names Codex (4) and Claude (7) by number when it focuses a window. */
    uint8_t id;
    /* A stable lower-case name: settings, the health report, telemetry and the PC app use it.
     * Never rename it once released. */
    const char *key;
    buddy_text_key_t name, short_name, description;
    uint8_t sizes, flags;
    /* 0: never opens by itself. Otherwise apps that want the screen open in this order (1 first). */
    uint8_t auto_rank;

    /* Icon: a logo picture, or line art drawn with buddy_icon_line/box. `icon_made` sees every
     * icon object made for the app, for an app that changes its icon later (Media and Spotify). */
    const lv_img_dsc_t *logo;
    void (*icon)(buddy_icon_pen_t *pen);
    void (*icon_made)(lv_obj_t *icon, int size);
    /* Home's row may draw something live instead of the icon (Weather's current conditions). */
    lv_obj_t *(*home_icon)(lv_obj_t *box, int size);

    /* Builds the page on `screen`, hidden. Called once at start, in list order. */
    lv_obj_t *(*create)(lv_obj_t *screen);
    /* After every page exists, in list order: `layout` fits the page to the 480 x 480 and
     * 320 x 240 screens (it does nothing on the wide one), then `theme` applies the look: hide
     * the crab in looks without one, heavy headings, numerals. */
    void (*layout)(void);
    void (*theme)(void);
    /* The page shows or hides (the open app, the Apps menu closed). */
    void (*show)(bool shown);
    /* The page just opened: play its entrance. NULL slides the page in. */
    void (*enter)(void);
    /* The app was opened, by hand or by itself, even if it was open already. */
    void (*opened)(void);
    /* Stop any entrance still playing (another app is opening). */
    void (*settle)(void);
    /* Someone can see the page: it is open, the menu is closed and the screen is lit. */
    void (*seen)(bool seen);

    /* Every telemetry frame, after the shell has taken it (buddy_ui_env()->stats is this frame). */
    void (*update)(const buddy_stats_t *stats);
    /* The same frame, after the shell has chosen the open app: raise or drop the app's alert. */
    void (*update_late)(void);
    void (*connection)(buddy_connection_state_t state);
    /* Redraw from the latest frame: the connection or settings changed. */
    void (*refresh)(void);
    /* Once a second (countdowns, the history chart). */
    void (*second)(void);
    /* About every 300 ms, whether or not the app is open. */
    void (*tick)(void);
    /* Later in the same heartbeat, once the shell has settled which app is open: live
     * indicators such as Media's equalizer. */
    void (*animate)(void);
    /* The clock ticked over (buddy_ui_env()->time_text) or the weather changed. */
    void (*time_changed)(void);
    void (*weather_changed)(const buddy_weather_t *weather);
    /* Settings changed; `enabled` says whether this app is on. */
    void (*settings)(const buddy_settings_t *settings, bool enabled);
    /* Commands to the PC (music controls, shortcuts, mixer, pins): queue only, true when queued. */
    void (*sender)(buddy_music_control_callback_t send);

    /* What the app shows now, for its Apps tile (`home` false, up to two lines) or its Home row. */
    const char *(*status)(char *buffer, size_t size, bool home);
    /* NULL: the Apps tile shows whenever the app is on. Otherwise only while this says so. */
    bool (*offered)(void);

    /* Opening by itself. `wants_screen`: the app has something to show now (a track playing,
     * a print running). `auto_open`: the PC app's switch for it in this frame. */
    bool (*wants_screen)(void);
    bool (*auto_open)(const buddy_stats_t *stats);
    /* While true no app opens by itself (a running Timer). */
    bool (*holds_screen)(void);

    /* The crab. `mascot` picks its mood while the app is open (BUDDY_MASCOT_STATE_COUNT: the
     * shell's own choice). `crab` is the app's large crab image, `small_crab` takes the plain frame
     * for a small one. `crab_still` freezes the crab on its first frame. */
    buddy_mascot_state_t (*mascot)(void);
    lv_obj_t *(*crab)(void);
    void (*small_crab)(const lv_img_dsc_t *frame);
    bool (*crab_still)(void);
    /* The crab hops in as the app opens: its actor (NULL: the shell's crab at the foot of the
     * page), where it comes to rest and its mood. */
    bool (*hop)(lv_obj_t **actor, int *rest_y, buddy_mascot_state_t *state);

    /* The footer's middle while the app is open: write a short note or nothing. `chip` says the
     * timer pill shares the footer. Return BUDDY_FOOTER_* flags. */
    unsigned (*footer)(char *buffer, size_t size, bool chip);
    /* A button on the footer's left beside Apps (PC Monitor's Details). */
    const char *(*footer_button)(bool *on);
    void (*footer_clicked)(void);
    /* A pill in the footer while other apps are open (the running Timer). `chip_create` runs once
     * after the footer exists; `chip` returns whether the pill shows, given whether it may. */
    lv_obj_t *(*chip_create)(lv_obj_t *screen);
    bool (*chip)(bool allowed);

    /* Loaded apps (plugins, plugins/buddy_plugin_host.c) name themselves at run time: `title`
     * replaces `name` (or `short_name` when `short_form`) wherever the shell writes the name. */
    const char *(*title)(bool short_form);
    /* A long press on the app's Apps tile (a plugin's Info and Remove). */
    void (*held)(void);
} buddy_app_def_t;

#define BUDDY_FOOTER_SHORT   1u /* short enough for the 320 x 240 footer */
#define BUDDY_FOOTER_WARNING 2u /* in the warning colour */

/* ---- The app list (buddy_apps.c) ---- */
#define BUDDY_APPS_MAX 32
unsigned buddy_apps_count(void);
const buddy_app_def_t *buddy_apps_at(unsigned index);
const buddy_app_def_t *buddy_apps_find(unsigned id);
const buddy_app_def_t *buddy_apps_find_key(const char *key);
/* Whether the app has a layout for this board's screen. */
bool buddy_apps_fits(const buddy_app_def_t *app);
/* The app's name as the shell shows it: its `title`, else its name or short name. */
const char *buddy_app_title(const buddy_app_def_t *app, bool short_form);
/* A plugin was installed or removed: refresh names, icons and tiles. */
void buddy_ui_refresh_apps(void);

/* ---- What the shell shares with apps ---- */
typedef struct {
    buddy_connection_state_t connection;
    bool have_stats;          /* at least one frame since start */
    bool pc_away;             /* the PC is locked or asleep */
    bool menu_open;
    bool startup;             /* the start screen is still up */
    buddy_app_t active_app;
    bool opened_offline;      /* the open app opened by itself because the PC went quiet */
    uint32_t last_stats_tick; /* lv_tick of the last frame */
    const buddy_stats_t *stats;       /* the last frame (zeros before the first) */
    const buddy_settings_t *settings; /* what the display shows now */
    const buddy_weather_t *weather;
    const char *time_text, *date_text; /* the header clock, "--:--" until the time is known */
    const char *ssid, *ip, *message;   /* Wi-Fi, the display's address and the network's last word */
    buddy_music_control_callback_t send;
} buddy_app_env_t;
const buddy_app_env_t *buddy_ui_env(void);
/* The shell's own part of buddy_ui_get_state() (ui/buddy_ui_state.c adds the apps' part). */
typedef struct {
    uint32_t active_app, display_idle_ms, last_stats_age_ms, install_stage;
    bool automatic, offline_automatic, screen_dimmed, screen_off, night_hours, menu_open, transition_active;
    bool has_stats, auto_open_apps, pc_away;
} buddy_ui_shell_state_t;
void buddy_ui_shell_state(buddy_ui_shell_state_t *state);
/* A connected PC whose last frame is under 30 seconds old. */
bool buddy_ui_pc_fresh(void);
bool buddy_ui_app_enabled(unsigned id);
/* Opens an app as if it opened by itself without being asked to stay (Pins on a new pin). */
void buddy_ui_show_app(unsigned id);
/* Leaves the app for Home if it is the one open (Pins when the PC drops the app). */
void buddy_ui_leave_app(unsigned id);
/* Whether any app holds the screen (no app opens by itself meanwhile). */
bool buddy_ui_screen_held(void);
/* An app's status changed: refresh its Apps tile (Home reads statuses on its own refresh). */
void buddy_ui_refresh_status(void);
void buddy_ui_refresh_footer(void);
void buddy_ui_refresh_power(void);

/* ---- Full-screen alerts an app raises over everything (prompt kit, buddy_ui_kit.h) ---- */
/* Higher urgency stacks above lower; approvals and installs stay above every app alert. */
void buddy_ui_alert_shown(lv_obj_t *page, unsigned urgency, buddy_mascot_state_t mascot);
void buddy_ui_alert_hidden(lv_obj_t *page);

/* Icon drawing on the 100 x 100 grid. */
void buddy_icon_line(buddy_icon_pen_t *pen, int x1, int y1, int x2, int y2);
void buddy_icon_box(buddy_icon_pen_t *pen, int x, int y, int w, int h, int radius);
