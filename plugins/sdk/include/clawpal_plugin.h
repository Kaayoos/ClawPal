#pragma once
/* The ClawPal plugin SDK, API 1.1 (docs/PLUGINS.md, API.md).
 *
 * A plugin is one C app compiled into an ELF that the display loads from its own flash. It calls
 * LVGL and the cp_* functions below like any built-in app; the display links each call by name
 * to the function it exports for this API version (clawpal_exports.h lists every one). A call
 * the display doesn't export makes it refuse the plugin with the function's name, so build with
 * plugin.py, which checks before packaging.
 *
 * Every board is an ESP32-S3, so one build runs on all of them: read the screen size and lay the
 * page out for it. Colours come from the look the user picked (cp_color), never fixed values.
 *
 * Versions: CLAWPAL_API_MAJOR changes only when something exported changes or goes away; a
 * display refuses a plugin built for another major. CLAWPAL_API_MINOR grows when exports are
 * added; a display refuses a plugin built for a newer minor than it has. plugin.py stamps each
 * package with the oldest minor that has everything the plugin calls, so a plugin that needs
 * nothing new still runs on displays with an older minor. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "lvgl.h"

#define CLAWPAL_API_MAJOR 1
#define CLAWPAL_API_MINOR 1
/* The minor this plugin is built for: plugin.py sets it to the oldest one it needs. */
#ifndef CLAWPAL_PLUGIN_API_MINOR
#define CLAWPAL_PLUGIN_API_MINOR CLAWPAL_API_MINOR
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* ---- The app: the hooks the display calls, like buddy_app.h's for built-in apps ---- */
typedef struct {
    uint16_t size;                      /* sizeof(cp_app_t): fields added later are read only if present */
    uint8_t api_major, api_minor;       /* filled in by CLAWPAL_PLUGIN */
    /* Builds the page inside `page`, which fills the screen above the 44-pixel footer and
     * starts empty and transparent. Called once, when the user first opens the app. */
    void (*create)(lv_obj_t *page);
    /* The page shows or hides. */
    void (*show)(bool shown);
    /* The look or language changed, or the user changed one of the plugin's settings on the PC
     * (API.md, Settings): recolour from cp_color, reset text and read settings again. */
    void (*theme)(void);
    /* Once a second, and once per telemetry frame from the PC (cp_pc_connected says whether one
     * is there). */
    void (*second)(void);
    void (*update)(void);
    /* The line on the app's Apps tile (`home` false, up to two lines) or Home row. NULL: the
     * description from the manifest. */
    const char *(*status)(char *buffer, size_t size, bool home);
    /* Before the display unloads the plugin (removed or replaced). Delete anything made outside
     * `page`; the display deletes the page, the plugin's timers and its animations itself. */
    void (*destroy)(void);
    /* Opening by itself, for plugins whose manifest says "autoload": true: the plugin has
     * something to show now. A trusted autoload plugin is created (hidden) a few seconds after
     * the display starts, so this is asked without the user opening it first. */
    bool (*wants_screen)(void);
} cp_app_t;

int cp_register(const cp_app_t *app);

/* The plugin's entry point. Use it once, at file scope: CLAWPAL_PLUGIN(my_app);
 * The API word lives in 4-byte-aligned read-only data, which also keeps the plugin's .rodata
 * aligned: elf_loader 2.1.0 rounds .text up to 4 bytes when it maps addresses, and would send a
 * string that starts right after unaligned code to the instruction bus. */
#define CLAWPAL_PLUGIN(app_)                                                         \
    static const volatile uint32_t clawpal_plugin_api __attribute__((aligned(4))) =  \
        (CLAWPAL_API_MAJOR << 8) | CLAWPAL_PLUGIN_API_MINOR;                         \
    int clawpal_plugin_main(int argc, char **argv)                                   \
    {                                                                                \
        (void)argc; (void)argv;                                                      \
        (app_).size = sizeof(cp_app_t);                                              \
        (app_).api_major = (uint8_t)(clawpal_plugin_api >> 8);                       \
        (app_).api_minor = (uint8_t)clawpal_plugin_api;                              \
        return cp_register(&(app_));                                                 \
    }

/* ---- The screen ---- */
int cp_screen_width(void);
int cp_screen_height(void);
/* The page's height: the screen less the footer. */
int cp_page_height(void);
/* Ask to open this app now (as if the user tapped its tile). */
void cp_open(void);

/* ---- The look ---- */
typedef enum {
    CP_COLOR_BG, CP_COLOR_SURFACE, CP_COLOR_PRESSED, CP_COLOR_TEXT, CP_COLOR_MUTED,
    CP_COLOR_RULE, CP_COLOR_ACCENT, CP_COLOR_WARNING,
} cp_color_role_t;
/* 0x00RRGGBB in the current look. Use lv_color_hex() on it. */
uint32_t cp_color(cp_color_role_t role);
typedef enum { CP_LOOK_CRAB, CP_LOOK_STUDIO, CP_LOOK_CRAB_V2, CP_LOOK_CRASTUDIO } cp_look_t;
cp_look_t cp_look(void);
/* A corner radius in this look: 0 in the square looks. */
int cp_round(int radius);
/* The look's heading voice, light numerals, heavy display type (apply after building). */
void cp_theme_heading(lv_obj_t *label);
void cp_theme_numerals(lv_obj_t *label);
void cp_theme_type(lv_obj_t *root);
/* The display's own fonts, which have every Latin letter the languages need: 14, 16, 20, 24,
 * 32 or 48 pixels (other sizes round down). */
const lv_font_t *cp_font(int size);

/* ---- The UI kit the built-in apps use (ui/buddy_ui_kit.h) ---- */
lv_obj_t *cp_box(lv_obj_t *parent, int x, int y, int w, int h);
lv_obj_t *cp_text(lv_obj_t *parent, const char *value, int x, int y, int width, const lv_font_t *font, uint32_t ink);
lv_obj_t *cp_card(lv_obj_t *parent, int radius);
lv_obj_t *cp_button(lv_obj_t *parent, const char *label, int x, int y, int width, int height, lv_obj_t **caption);
void cp_button_enabled(lv_obj_t *button, bool enabled);
lv_obj_t *cp_progress_bar(lv_obj_t *parent, int x, int y, int width);
void cp_visible(lv_obj_t *obj, bool shown);
/* Sets a label's text only when it changed. */
void cp_set_text(lv_obj_t *label, const char *value);

/* ---- Strings from the manifest, in the display's language ---- */
/* The value of `key` in the display's language, else English, else the key itself. */
const char *cp_str(const char *key);
/* "en" or "pl". */
const char *cp_language(void);

/* ---- Time and the PC ---- */
/* Wall-clock seconds, or 0 until the display knows the time. */
int64_t cp_wall_clock(void);
uint32_t cp_millis(void);
bool cp_pc_connected(void);
bool cp_wifi_connected(void);
uint32_t cp_random(void);
/* A line in the display's log, prefixed with the plugin's id. */
void cp_log(const char *format, ...) __attribute__((format(printf, 1, 2)));

/* ---- Small storage: up to 8 values of up to 256 bytes, kept until the plugin is removed ----
 * The manifest's settings live here too, as text under their keys (API.md, Settings). */
/* The value's length, or -1 when there is none. Keys are 1 to 15 letters, digits or _. */
int cp_store_get(const char *key, void *buffer, size_t size);
bool cp_store_set(const char *key, const void *value, size_t length);
bool cp_store_erase(const char *key);

/* ---- HTTP over the display's Wi-Fi ---- */
/* Called on the UI thread when the request ends. `status` is the HTTP status, or a negative
 * CP_HTTP_* error; `body` holds `length` bytes plus a terminating 0 and lives until the call
 * returns. */
typedef void (*cp_http_done_t)(int status, const char *body, size_t length, void *user);
#define CP_HTTP_BUSY       (-1) /* this plugin already has a request running */
#define CP_HTTP_OFFLINE    (-2) /* no Wi-Fi */
#define CP_HTTP_FAILED     (-3) /* no connection, a TLS failure or a timeout (10 s) */
#define CP_HTTP_TOO_LARGE  (-4) /* the body was longer than max_bytes */
#define CP_HTTP_MAX_BYTES  16384
/* GET `url` (http:// or https://, verified against the display's certificate bundle). Returns 0
 * when started, or a negative CP_HTTP_* error without calling `done`. One request at a time. */
int cp_http_get(const char *url, size_t max_bytes, cp_http_done_t done, void *user);

/* ==== Added in API 1.1 ==== */

/* ---- The display's place and clock preference (Settings > Clock & weather in the PC app) ---- */
typedef struct {
    char name[64];              /* the place's name as the user chose it, e.g. "Warsaw" */
    double latitude, longitude; /* degrees; north and east are positive */
} cp_location_t;
/* The place Weather uses. False, with `out` emptied, when the user hasn't set one. */
bool cp_location(cp_location_t *out);
/* Whether the user wants 24-hour times ("14:05") rather than 12-hour ones ("2:05"). */
bool cp_clock_24h(void);

/* ---- Small JSON reading, for replies to cp_http_get ----
 * `path` names a value inside `json` (`length` bytes, no terminating NUL needed): object keys
 * and array indexes separated by dots, e.g. "iss_position.latitude" or "results.0.name"; an
 * empty path is the whole document. Each call reads the text afresh, so keep replies small. A
 * malformed document reads as having no values. */
bool cp_json_number(const char *json, size_t length, const char *path, double *out);
/* A string value, unescaped into `out` (always terminated). False when it is not a string or
 * doesn't fit. */
bool cp_json_text(const char *json, size_t length, const char *path, char *out, size_t size);
bool cp_json_bool(const char *json, size_t length, const char *path, bool *out);
/* How many members an object, or elements an array, has; -1 when the path is neither. */
int cp_json_count(const char *json, size_t length, const char *path);

#ifdef __cplusplus
}
#endif
