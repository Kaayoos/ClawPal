#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "cJSON.h"

/* 10 adds the cased looks, Crab v2 and Crastudio; 11 adds the Printer app (bit 10), which older
 * settings gain as they load; 12 lets the cased looks leave off the case's frame; 13 adds the Pins
 * app (bit 11), which older settings gain as they load. Older settings, including those saved by
 * earlier firmware, still parse. */
#define BUDDY_SETTINGS_SCHEMA 13
#define BUDDY_HOME_SLOTS 5
typedef struct {
    uint32_t revision;
    uint16_t enabled_apps; /* one bit per buddy_app_t */
    uint8_t home_count, home_order[BUDDY_HOME_SLOTS];
    bool use_24h, weather_enabled, weather_fahrenheit;
    uint8_t dim_behavior, dim_brightness, night_start, night_end, offline_app;
    uint8_t theme, accent; /* buddy_theme_id_t and buddy_accent_id_t */
    uint16_t dim_after_seconds;
    bool night_enabled;
    bool show_version; /* Home's footer names the firmware version */
    bool hide_frame; /* cased looks leave off the case: the frame around the screen and the rail along the bottom */
    char language[16];
    char city[64], timezone[128];
    double latitude, longitude;
} buddy_settings_t;

esp_err_t buddy_settings_init(void);
buddy_settings_t buddy_settings_get(void);
bool buddy_settings_parse(const cJSON *json, buddy_settings_t *out);
cJSON *buddy_settings_json(const buddy_settings_t *settings);
esp_err_t buddy_settings_save(const buddy_settings_t *settings);
/* The UI is built once per boot, so a different look needs a restart. */
bool buddy_settings_restart_needed(const buddy_settings_t *settings);
/* Whether the user left the app with this number switched on. */
static inline bool buddy_settings_app_on(const buddy_settings_t *settings, unsigned app)
{
    return app < 16 && (settings->enabled_apps & (1U << app)) != 0;
}
