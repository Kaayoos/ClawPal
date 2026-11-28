#include "buddy_language.h"
#include "buddy_settings.h"
#include "buddy_theme_data.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "nvs.h"
#include "freertos/FreeRTOS.h"

static portMUX_TYPE settings_lock = portMUX_INITIALIZER_UNLOCKED;
static buddy_settings_t current;
static uint8_t boot_theme, boot_accent;
static bool boot_hide_frame;
static bool integer(const cJSON *json, const char *key, int low, int high, int *out)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(json, key);
    if (!cJSON_IsNumber(v) || v->valuedouble != v->valueint || v->valueint < low || v->valueint > high) return false;
    *out = v->valueint; return true;
}
static bool named(const cJSON *json, const char *key, const char *const *names, unsigned count, uint8_t *out)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(json, key);
    if (!cJSON_IsString(v)) return false;
    for (unsigned i = 0; i < count; ++i) if (strcmp(v->valuestring, names[i]) == 0) { *out = (uint8_t)i; return true; }
    return false;
}

/* The apps by the numbers settings named them with before schema 14. Frozen: apps added since
 * have keys only, and are on unless switched off by key. */
static const char *const legacy_keys[] = { "pc_monitor", "clock", "music", "timer", "codex", "home", "weather",
    "claude", "shortcuts", "audio", "printer", "pins" };

static bool valid_key(const char *key)
{
    size_t length = strlen(key);
    if (length < 1 || length >= BUDDY_APP_KEY_BYTES) return false;
    for (const char *p = key; *p; ++p) if (!strchr("abcdefghijklmnopqrstuvwxyz0123456789_", *p)) return false;
    return true;
}

static bool add_key(char *list, size_t size, const char *key)
{
    size_t used = strlen(list), length = strlen(key);
    if (used + (used ? 1 : 0) + length >= size) return false;
    if (used) list[used++] = ',';
    memcpy(list + used, key, length + 1);
    return true;
}

/* Schemas 2 to 13: a bit per app, Home's shortcuts and the offline app by number. Apps that came
 * after the schema the settings were saved with arrive switched on, as they always have. */
static bool parse_legacy_apps(const cJSON *json, int schema, buddy_settings_t *value)
{
    const cJSON *apps = cJSON_GetObjectItemCaseSensitive(json, "enabled_apps");
    const cJSON *order = cJSON_GetObjectItemCaseSensitive(json, "home_order");
    if (!cJSON_IsNumber(apps) || apps->valuedouble != apps->valueint || !(apps->valueint & 32) || apps->valueint < 0 ||
        apps->valueint > (schema == 2 ? 63 : schema < 6 ? 127 : schema < 8 ? 255 : schema < 9 ? 511 : schema < 11 ? 1023 : schema < 13 ? 2047 : 4095))
        return false;
    unsigned enabled = (unsigned)(apps->valueint | (schema == 2 ? 64 : 0) | (schema < 6 ? 128 : 0) | (schema < 8 ? 256 : 0) |
        (schema < 9 ? 512 : 0) | (schema < 11 ? 1024 : 0) | (schema < 13 ? 2048 : 0));
    int offline = 1;
    if (schema >= 3 && !integer(json, "offline_app", 0, schema < 6 ? 6 : 7, &offline)) return false;
    unsigned used = 0;
    const cJSON *item;
    cJSON_ArrayForEach(item, order) {
        if (!cJSON_IsNumber(item) || item->valuedouble != item->valueint || item->valueint < 0 || item->valueint > (schema<6?6:schema<8?7:schema<9?8:schema<11?9:schema<13?10:11) || item->valueint == 5) return false;
        unsigned bit = 1U << item->valueint;
        if ((used & bit) || !(enabled & bit)) return false;
        used |= bit;
        strcpy(value->home_order[value->home_count++], legacy_keys[item->valueint]);
    }
    for (unsigned app = 0; app < sizeof(legacy_keys) / sizeof(legacy_keys[0]); ++app)
        if (app != 5 && !(enabled & (1U << app))) add_key(value->apps_off, sizeof(value->apps_off), legacy_keys[app]);
    strcpy(value->offline_app, legacy_keys[offline]);
    return true;
}

/* Schema 14: apps by key. Unknown keys are fine (an app this display does not have yet) and kept. */
static bool parse_apps(const cJSON *json, buddy_settings_t *value)
{
    const cJSON *off = cJSON_GetObjectItemCaseSensitive(json, "apps_off");
    const cJSON *order = cJSON_GetObjectItemCaseSensitive(json, "home_order");
    const cJSON *offline = cJSON_GetObjectItemCaseSensitive(json, "offline_app");
    if (!cJSON_IsArray(off) || !cJSON_IsString(offline) || !valid_key(offline->valuestring)) return false;
    const cJSON *item;
    cJSON_ArrayForEach(item, off) {
        if (!cJSON_IsString(item) || !valid_key(item->valuestring) || strcmp(item->valuestring, "home") == 0 ||
            buddy_settings_list_has(value->apps_off, item->valuestring) ||
            !add_key(value->apps_off, sizeof(value->apps_off), item->valuestring)) return false;
    }
    cJSON_ArrayForEach(item, order) {
        if (!cJSON_IsString(item) || !valid_key(item->valuestring) || strcmp(item->valuestring, "home") == 0 ||
            !buddy_settings_app_on(value, item->valuestring)) return false;
        for (unsigned i = 0; i < value->home_count; ++i) if (strcmp(value->home_order[i], item->valuestring) == 0) return false;
        strcpy(value->home_order[value->home_count++], item->valuestring);
    }
    strcpy(value->offline_app, offline->valuestring);
    return true;
}

bool buddy_settings_parse(const cJSON *json, buddy_settings_t *out)
{
    const cJSON *schema = cJSON_GetObjectItemCaseSensitive(json, "schema");
    const cJSON *order = cJSON_GetObjectItemCaseSensitive(json, "home_order");
    const cJSON *hours = cJSON_GetObjectItemCaseSensitive(json, "use_24h");
    const cJSON *weather = cJSON_GetObjectItemCaseSensitive(json, "weather_enabled");
    const cJSON *city = cJSON_GetObjectItemCaseSensitive(json, "city");
    const cJSON *lat = cJSON_GetObjectItemCaseSensitive(json, "latitude");
    const cJSON *lon = cJSON_GetObjectItemCaseSensitive(json, "longitude");
    const cJSON *tz = cJSON_GetObjectItemCaseSensitive(json, "timezone");
    if (!cJSON_IsObject(json) || !cJSON_IsNumber(schema) || (schema->valuedouble != 2 && schema->valuedouble != 3 && schema->valuedouble != 4 && schema->valuedouble != 5 && schema->valuedouble != 6 && schema->valuedouble != 7 && schema->valuedouble != 8 && schema->valuedouble != 9 && schema->valuedouble != 10 && schema->valuedouble != 11 && schema->valuedouble != 12 && schema->valuedouble != 13 && schema->valuedouble != BUDDY_SETTINGS_SCHEMA) ||
        !cJSON_IsArray(order) || cJSON_GetArraySize(order) > BUDDY_HOME_SLOTS ||
        !cJSON_IsBool(hours) || !cJSON_IsBool(weather) ||
        !cJSON_IsString(city) || strlen(city->valuestring) < 1 || strlen(city->valuestring) >= sizeof(out->city) ||
        !cJSON_IsString(tz) || strlen(tz->valuestring) < 3 || strlen(tz->valuestring) >= sizeof(out->timezone) ||
        !cJSON_IsNumber(lat) || !isfinite(lat->valuedouble) || fabs(lat->valuedouble) > 90 ||
        !cJSON_IsNumber(lon) || !isfinite(lon->valuedouble) || fabs(lon->valuedouble) > 180) return false;
    for (const char *p = tz->valuestring; *p; ++p)
        if (!strchr("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+,.:/<>-", *p)) return false;
    buddy_settings_t value = {.use_24h = cJSON_IsTrue(hours),
        .weather_enabled = cJSON_IsTrue(weather), .latitude = lat->valuedouble, .longitude = lon->valuedouble,
        .dim_behavior = 1, .dim_after_seconds = 60, .dim_brightness = 40,
        .night_enabled = true, .night_start = 1, .night_end = 10};
    if (!(schema->valueint >= 14 ? parse_apps(json, &value) : parse_legacy_apps(json, schema->valueint, &value))) return false;
    if (schema->valueint >= 3) {
        int behavior, delay, brightness, start, end;
        const cJSON *night = cJSON_GetObjectItemCaseSensitive(json, "night_enabled");
        if (!integer(json,"dim_behavior",0,2,&behavior) || !integer(json,"dim_after_seconds",15,3600,&delay) ||
            !integer(json,"dim_brightness",5,90,&brightness) || !integer(json,"night_start",0,23,&start) ||
            !integer(json,"night_end",0,23,&end) || start == end || !cJSON_IsBool(night)) return false;
        value.dim_behavior=behavior; value.dim_after_seconds=delay; value.dim_brightness=brightness;
        value.night_enabled=cJSON_IsTrue(night); value.night_start=start; value.night_end=end;
    }
    strcpy(value.language,"en");
    if(schema->valueint>=4){
        const cJSON *language=cJSON_GetObjectItemCaseSensitive(json,"language");
        if(!cJSON_IsString(language)||!buddy_language_supported(language->valuestring))return false;
        strlcpy(value.language,language->valuestring,sizeof(value.language));
    }
    if(schema->valueint>=5){
        const cJSON *fahrenheit=cJSON_GetObjectItemCaseSensitive(json,"weather_fahrenheit");
        if(!cJSON_IsBool(fahrenheit))return false;
        value.weather_fahrenheit=cJSON_IsTrue(fahrenheit);
    }
    if(schema->valueint>=7&&(!named(json,"theme",buddy_theme_ids,BUDDY_THEME_COUNT,&value.theme)||
        !named(json,"accent",buddy_accent_ids,BUDDY_ACCENT_COUNT,&value.accent)))return false;
    /* Older PC apps never asked, so the version stays hidden for them. */
    if(schema->valueint>=9){
        const cJSON *version=cJSON_GetObjectItemCaseSensitive(json,"show_version");
        if(!cJSON_IsBool(version))return false;
        value.show_version=cJSON_IsTrue(version);
    }
    /* Older PC apps (before schema 12) never asked either, so the frame stays on for them. */
    if(schema->valueint>=12){
        const cJSON *frame=cJSON_GetObjectItemCaseSensitive(json,"hide_frame");
        if(!cJSON_IsBool(frame))return false;
        value.hide_frame=cJSON_IsTrue(frame);
    }
    strlcpy(value.city, city->valuestring, sizeof(value.city));
    strlcpy(value.timezone, tz->valuestring, sizeof(value.timezone));
    *out = value;
    return true;
}

cJSON *buddy_settings_json(const buddy_settings_t *s)
{
    cJSON *json = cJSON_CreateObject();
    if (!json) return NULL;
    cJSON_AddNumberToObject(json, "schema", BUDDY_SETTINGS_SCHEMA);
    cJSON_AddStringToObject(json,"language",s->language[0]?s->language:"en");
    cJSON *off = cJSON_AddArrayToObject(json, "apps_off");
    for (const char *p = s->apps_off; *p; ) {
        const char *end = strchr(p, ',');
        char key[BUDDY_APP_KEY_BYTES];
        size_t n = end ? (size_t)(end - p) : strlen(p);
        if (n < sizeof(key)) { memcpy(key, p, n); key[n] = 0; cJSON_AddItemToArray(off, cJSON_CreateString(key)); }
        if (!end) break;
        p = end + 1;
    }
    cJSON_AddBoolToObject(json, "use_24h", s->use_24h);
    cJSON_AddBoolToObject(json, "weather_enabled", s->weather_enabled);
    cJSON_AddBoolToObject(json, "weather_fahrenheit", s->weather_fahrenheit);
    cJSON_AddStringToObject(json, "theme", buddy_theme_ids[s->theme < BUDDY_THEME_COUNT ? s->theme : 0]);
    cJSON_AddStringToObject(json, "accent", buddy_accent_ids[s->accent < BUDDY_ACCENT_COUNT ? s->accent : 0]);
    cJSON_AddStringToObject(json, "city", s->city);
    cJSON_AddStringToObject(json, "timezone", s->timezone);
    cJSON_AddNumberToObject(json, "latitude", s->latitude);
    cJSON_AddNumberToObject(json, "longitude", s->longitude);
    cJSON_AddNumberToObject(json, "dim_behavior", s->dim_behavior);
    cJSON_AddNumberToObject(json, "dim_after_seconds", s->dim_after_seconds);
    cJSON_AddNumberToObject(json, "dim_brightness", s->dim_brightness);
    cJSON_AddBoolToObject(json, "night_enabled", s->night_enabled);
    cJSON_AddNumberToObject(json, "night_start", s->night_start);
    cJSON_AddNumberToObject(json, "night_end", s->night_end);
    cJSON_AddStringToObject(json, "offline_app", s->offline_app[0] ? s->offline_app : "clock");
    cJSON_AddBoolToObject(json, "show_version", s->show_version);
    cJSON_AddBoolToObject(json, "hide_frame", s->hide_frame);
    cJSON *order = cJSON_AddArrayToObject(json, "home_order");
    for (unsigned i = 0; i < s->home_count; ++i) cJSON_AddItemToArray(order, cJSON_CreateString(s->home_order[i]));
    return json;
}

buddy_settings_t buddy_settings_get(void)
{
    portENTER_CRITICAL(&settings_lock);
    buddy_settings_t copy = current;
    portEXIT_CRITICAL(&settings_lock);
    return copy;
}

bool buddy_settings_restart_needed(const buddy_settings_t *s)
{
    if (s->theme != boot_theme) return true;
    if (s->theme >= BUDDY_THEME_COUNT) return false;
    return (buddy_themes[s->theme].accents && s->accent != boot_accent) || (buddy_themes[s->theme].cased && s->hide_frame != boot_hide_frame);
}

esp_err_t buddy_settings_save(const buddy_settings_t *settings)
{
    cJSON *json = buddy_settings_json(settings);
    char *encoded = cJSON_PrintUnformatted(json);
    cJSON_Delete(json);
    if (!encoded) return ESP_ERR_NO_MEM;
    nvs_handle_t nvs;
    esp_err_t result = nvs_open("buddy", NVS_READWRITE, &nvs);
    if (result == ESP_OK) {
        result = nvs_set_str(nvs, "display_cfg", encoded);
        if (result == ESP_OK) result = nvs_commit(nvs);
        nvs_close(nvs);
    }
    free(encoded);
    if (result == ESP_OK) {
        portENTER_CRITICAL(&settings_lock);
        uint32_t revision = current.revision + 1;
        current = *settings; current.revision = revision;
        portEXIT_CRITICAL(&settings_lock);
    }
    return result;
}

static esp_err_t load_settings(void);
esp_err_t buddy_settings_init(void)
{
    esp_err_t result = load_settings();
    boot_theme = current.theme; boot_accent = current.accent; boot_hide_frame = current.hide_frame;
    return result;
}

static esp_err_t load_settings(void)
{
    current = (buddy_settings_t){.revision = 1, .home_count = 5,
        .home_order = {"pc_monitor", "codex", "claude", "music", "clock"}, .offline_app = "clock", .use_24h = true, .weather_enabled = true,
        .language = "en", .city = "Weather", .timezone = "UTC0", .dim_behavior = 1, .dim_after_seconds = 60,
        .dim_brightness = 40, .night_enabled = true, .night_start = 1, .night_end = 10};
    nvs_handle_t nvs;
    esp_err_t result = nvs_open("buddy", NVS_READONLY, &nvs);
    if (result == ESP_ERR_NVS_NOT_FOUND) return ESP_OK;
    if (result != ESP_OK) return result;
    char saved[1536]; size_t size = sizeof(saved);
    if (nvs_get_str(nvs, "display_cfg", saved, &size) == ESP_OK) {
        cJSON *json = cJSON_Parse(saved); buddy_settings_t restored;
        const cJSON *saved_language=cJSON_GetObjectItemCaseSensitive(json,"language");
        if(cJSON_IsString(saved_language)&&!buddy_language_supported(saved_language->valuestring))cJSON_ReplaceItemInObjectCaseSensitive(json,"language",cJSON_CreateString("en"));
        bool valid = buddy_settings_parse(json, &restored); cJSON_Delete(json);
        if (valid) { current = restored; current.revision = 1; nvs_close(nvs); return ESP_OK; }
    }
    size=sizeof(current.language); nvs_get_str(nvs,"language",current.language,&size);
    if(!buddy_language_supported(current.language))strcpy(current.language,"en");
    size = sizeof(current.city); nvs_get_str(nvs, "city", current.city, &size);
    size = sizeof(current.timezone); nvs_get_str(nvs, "timezone", current.timezone, &size);
    char value[32] = "0"; size = sizeof(value); nvs_get_str(nvs, "latitude", value, &size); current.latitude = atof(value);
    strcpy(value, "0"); size = sizeof(value); nvs_get_str(nvs, "longitude", value, &size); current.longitude = atof(value);
    /* The USB installer writes the look chosen during setup as plain names. */
    size = sizeof(value);
    if (nvs_get_str(nvs, "theme", value, &size) == ESP_OK)
        for (unsigned i = 0; i < BUDDY_THEME_COUNT; ++i) if (strcmp(value, buddy_theme_ids[i]) == 0) current.theme = (uint8_t)i;
    size = sizeof(value);
    if (nvs_get_str(nvs, "accent", value, &size) == ESP_OK)
        for (unsigned i = 0; i < BUDDY_ACCENT_COUNT; ++i) if (strcmp(value, buddy_accent_ids[i]) == 0) current.accent = (uint8_t)i;
    nvs_close(nvs);
    return ESP_OK;
}
