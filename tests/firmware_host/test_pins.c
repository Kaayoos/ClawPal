/* Host checks for the Pins app: its settings bit, the telemetry naming the pins and the check a
 * picture passes before it is stored. Included by test_parsers.c after test_telemetry.c. */
#include "buddy_pin_jpeg.h"

static bool settings(const char *city, const char *timezone, int schema, int apps, buddy_settings_t *out);
static bool settings_look(const char *city, const char *timezone, int schema, int apps, const char *look, buddy_settings_t *out);

/* telemetry_full with a pins object (and optionally more) added after auto_open_apps. */
static bool pins_frame(const char *object, buddy_stats_t *out)
{
    static char frame[sizeof(telemetry_full) + 4096];
    const char *open = "\"auto_open_apps\":false", *at = strstr(telemetry_full, open);
    snprintf(frame, sizeof(frame), "%.*s%s,\"pins\":%s%s", (int)(at - telemetry_full), telemetry_full, open, object, at + strlen(open));
    return telemetry(frame, out);
}

#define PIN(fields) "{\"hotkey\":\"Win+Shift+P\",\"items\":[{\"id\":7,\"name\":\"Discord\"," fields "}]}"

static void pins_settings_checks(void)
{
    buddy_settings_t parsed;
    check(settings("Warsaw", "UTC0", 13, 4095, &parsed) && (parsed.enabled_apps & 2048), "schema 13 settings carry the Pins app");
    check(settings("Warsaw", "UTC0", 13, 2047, &parsed) && !(parsed.enabled_apps & 2048) && (parsed.enabled_apps & 1024), "schema 13 settings can turn Pins off alone");
    check(settings("Warsaw", "UTC0", 12, 2047, &parsed) && (parsed.enabled_apps & 2048) && !parsed.hide_frame, "schema 12 settings gain Pins and keep their frame");
    check(settings_look("Warsaw", "UTC0", 12, 2047, "\"theme\":\"crabv2\",\"accent\":\"champagne\",\"show_version\":false,\"hide_frame\":true,", &parsed) &&
          parsed.hide_frame && (parsed.enabled_apps & 2048), "schema 12 settings keep a hidden frame hidden");
    check(settings("Warsaw", "UTC0", 11, 1023, &parsed) && (parsed.enabled_apps & 2048) && !(parsed.enabled_apps & 1024),
          "schema 11 settings gain Pins and keep the Printer app off");
    bool all = true;
    for (int schema = 2; schema <= 12; ++schema) {
        int apps = schema == 2 ? 63 : schema < 6 ? 127 : schema < 8 ? 255 : schema < 9 ? 511 : schema < 11 ? 1023 : 2047;
        all = all && settings("Warsaw", "UTC0", schema, apps, &parsed) && (parsed.enabled_apps & 2048);
    }
    check(all, "every older schema from 2 to 12 still parses and gains Pins");
    check(!settings("Warsaw", "UTC0", 12, 4095, NULL), "schema 12 settings cannot name a twelfth app");
    check(!settings("Warsaw", "UTC0", 13, 8191, NULL), "apps beyond Pins are rejected");
    check(!settings_look("Warsaw", "UTC0", 13, 4095, "\"theme\":\"crab\",\"accent\":\"champagne\",\"show_version\":false,", NULL), "schema 13 still says whether the frame is hidden");
    check(!settings("Warsaw", "UTC0", 14, 4095, NULL), "an unknown newer schema is rejected");
    cJSON *json = cJSON_Parse("{\"schema\":13,\"enabled_apps\":4095,\"home_order\":[11,0],\"use_24h\":true,\"weather_enabled\":true,"
        "\"city\":\"W\",\"latitude\":1,\"longitude\":2,\"timezone\":\"UTC0\",\"language\":\"en\",\"weather_fahrenheit\":false,"
        "\"dim_behavior\":1,\"dim_after_seconds\":60,\"dim_brightness\":40,\"theme\":\"crab\",\"accent\":\"champagne\",\"show_version\":false,"
        "\"hide_frame\":false,\"night_enabled\":true,\"night_start\":1,\"night_end\":10,\"offline_app\":1}");
    check(json && buddy_settings_parse(json, &parsed) && parsed.home_order[0] == 11, "Pins can sit on Home");
    cJSON *saved = buddy_settings_json(&parsed);
    const cJSON *schema = cJSON_GetObjectItemCaseSensitive(saved, "schema");
    buddy_settings_t again;
    check(saved && cJSON_IsNumber(schema) && schema->valueint == 13 && buddy_settings_parse(saved, &again) && again.enabled_apps == 4095 && again.home_order[0] == 11,
          "settings are saved as schema 13 and read back");
    cJSON_Delete(saved);
    cJSON_ReplaceItemInObjectCaseSensitive(json, "schema", cJSON_CreateNumber(12));
    cJSON_ReplaceItemInObjectCaseSensitive(json, "enabled_apps", cJSON_CreateNumber(2047));
    check(!buddy_settings_parse(json, &parsed), "schema 12 Home cannot name Pins");
    cJSON_ReplaceItemInObjectCaseSensitive(json, "schema", cJSON_CreateNumber(13));
    cJSON_ReplaceItemInObjectCaseSensitive(json, "enabled_apps", cJSON_CreateNumber(4095));
    cJSON_ReplaceItemInObjectCaseSensitive(json, "home_order", cJSON_CreateIntArray((const int[]){0}, 1));
    cJSON_ReplaceItemInObjectCaseSensitive(json, "offline_app", cJSON_CreateNumber(11));
    check(!buddy_settings_parse(json, &parsed), "Pins need the PC, so they cannot be the offline app");
    cJSON_Delete(json);
}

static void pins_telemetry_checks(void)
{
    buddy_stats_t s;
    check(telemetry(telemetry_full, &s) && !s.pins.present && !s.auto_open_pins, "pins: an older companion has no Pins app");
    check(pins_frame("{\"hotkey\":\"Win+Shift+P\",\"items\":[]}", &s) && s.pins.present && !s.pins.count && !strcmp(s.pins.hotkey, "Win+Shift+P"),
          "pins: nothing pinned yet, with the shortcut to explain");
    check(pins_frame("{\"items\":[]}", &s) && s.pins.present && !s.pins.hotkey[0], "pins: the shortcut may be missing");
    check(pins_frame(PIN("\"live\":true,\"state\":\"ok\""), &s) && s.pins.count == 1 && s.pins.items[0].id == 7 && s.pins.items[0].live &&
          s.pins.items[0].state == BUDDY_PIN_OK && !strcmp(s.pins.items[0].name, "Discord"), "pins: a live pin's id, name and state");
    check(pins_frame(PIN("\"state\":\"ok\""), &s) && !s.pins.items[0].live, "pins: a pin is a snapshot unless it says live");
    const char *states[] = { "ok", "waiting", "paused", "closed", "blocked" };
    bool all = true;
    for (unsigned i = 0; i < sizeof(states) / sizeof(states[0]); ++i) {
        char object[200];
        snprintf(object, sizeof(object), "{\"items\":[{\"id\":3,\"name\":\"OBS\",\"live\":true,\"state\":\"%s\"}]}", states[i]);
        all = all && pins_frame(object, &s) && s.pins.items[0].state == i;
    }
    check(all, "pins: every state parses");
    check(pins_frame(PIN("\"state\":\"dreaming\""), &s) && s.pins.items[0].state == BUDDY_PIN_OK, "pins: a state from a newer PC app reads as ok");
    check(pins_frame(PIN("\"live\":false"), &s) && s.pins.items[0].state == BUDDY_PIN_OK, "pins: a missing state reads as ok");
    check(!pins_frame(PIN("\"state\":7"), NULL) && !pins_frame(PIN("\"live\":1"), NULL), "pins: state is a name and live a boolean");
    check(!pins_frame("{\"items\":[{\"id\":0,\"name\":\"A\"}]}", NULL) && !pins_frame("{\"items\":[{\"id\":256,\"name\":\"A\"}]}", NULL) &&
          !pins_frame("{\"items\":[{\"id\":2,\"name\":\"A\"},{\"id\":2,\"name\":\"B\"}]}", NULL) &&
          !pins_frame("{\"items\":[{\"name\":\"A\"}]}", NULL) && !pins_frame("{\"items\":[{\"id\":\"2\",\"name\":\"A\"}]}", NULL),
          "pins: ids are unique numbers from 1 to 255");
    check(!pins_frame("{\"items\":[{\"id\":2,\"name\":\"\"}]}", NULL) && !pins_frame("{\"items\":[{\"id\":2}]}", NULL) &&
          !pins_frame("{\"items\":[{\"id\":2,\"name\":\"a\\u0007b\"}]}", NULL), "pins: every pin has a name the display can draw");
    check(pins_frame("{\"items\":[{\"id\":2,\"name\":\"012345678901234567890123456789012345678901234\\u00f3\"}]}", &s) &&
          !pins_frame("{\"items\":[{\"id\":2,\"name\":\"0123456789012345678901234567890123456789012345678\"}]}", NULL),
          "pins: names are at most 47 bytes of UTF-8");
    check(!pins_frame("{\"hotkey\":\"01234567890123456789012345678901\",\"items\":[]}", NULL) && !pins_frame("{\"hotkey\":5,\"items\":[]}", NULL),
          "pins: the shortcut is short display text");
    char eight[1024] = "{\"items\":[", nine[1100];
    for (int i = 1; i <= 8; ++i) { char item[64]; snprintf(item, sizeof(item), "%s{\"id\":%d,\"name\":\"Pin %d\"}", i > 1 ? "," : "", i * 30, i); strcat(eight, item); }
    snprintf(nine, sizeof(nine), "%s,{\"id\":9,\"name\":\"Pin 9\"}]}", eight);
    strcat(eight, "]}");
    check(pins_frame(eight, &s) && s.pins.count == 8 && s.pins.items[7].id == 240 && !pins_frame(nine, NULL), "pins: at most eight, in the PC's order");
    check(!pins_frame("[]", NULL) && !pins_frame("{\"items\":{}}", NULL) && !pins_frame("{}", NULL), "pins: the object's shape is checked");
    check(pins_frame("null", &s) && !s.pins.present, "pins: null means no Pins app");
    check(telemetry_edit("\"auto_open_apps\":false", "\"auto_open_apps\":true,\"auto_open\":{\"music\":false,\"codex\":false,\"claude\":false,\"pins\":true}", &s) &&
          s.auto_open_pins && !s.auto_open_music, "pins: Pins can open themselves for a new pin");
    check(telemetry_edit("\"auto_open_apps\":false", "\"auto_open_apps\":true,\"auto_open\":{\"music\":true,\"codex\":true,\"claude\":true}", &s) &&
          !s.auto_open_pins, "pins: without their own choice Pins never open by themselves");
    check(!telemetry_with("\"auto_open_apps\":false", "\"auto_open_apps\":false,\"auto_open\":{\"music\":true,\"codex\":true,\"claude\":true,\"pins\":\"yes\"}"),
          "pins: the auto-open choice is a boolean");
}

/* Builds the start of a JPEG up to its frame header: SOI, an APP0, a quantisation table stub and
 * the frame marker with the given precision, size, components and luma sampling. */
static size_t jpeg_header(uint8_t *out, uint8_t frame, uint8_t precision, unsigned w, unsigned h, unsigned components, uint8_t luma)
{
    size_t n = 0;
    const uint8_t start[] = { 0xFF, 0xD8, 0xFF, 0xE0, 0x00, 0x10, 'J', 'F', 'I', 'F', 0, 1, 1, 0, 0, 1, 0, 1, 0, 0,
                              0xFF, 0xDB, 0x00, 0x04, 0x00, 0x01 };
    memcpy(out, start, sizeof(start)); n += sizeof(start);
    out[n++] = 0xFF; out[n++] = frame;
    unsigned length = 8 + 3 * components;
    out[n++] = (uint8_t)(length >> 8); out[n++] = (uint8_t)length; out[n++] = precision;
    out[n++] = (uint8_t)(h >> 8); out[n++] = (uint8_t)h; out[n++] = (uint8_t)(w >> 8); out[n++] = (uint8_t)w; out[n++] = (uint8_t)components;
    for (unsigned c = 0; c < components; ++c) { out[n++] = (uint8_t)(c + 1); out[n++] = c ? 0x11 : luma; out[n++] = c ? 1 : 0; }
    out[n++] = 0xFF; out[n++] = 0xDA;
    return n;
}

static void pin_jpeg_checks(void)
{
    uint8_t data[128];
    uint16_t w = 0, h = 0;
    size_t n = jpeg_header(data, 0xC0, 8, 1066, 600, 3, 0x22);
    check(buddy_pin_jpeg_info(data, n, &w, &h) && w == 1066 && h == 600, "pin pictures: a baseline 4:2:0 JPEG's size is read from its header");
    n = jpeg_header(data, 0xC0, 8, 320, 200, 3, 0x11);
    check(buddy_pin_jpeg_info(data, n, &w, &h) && w == 320 && h == 200, "pin pictures: 4:4:4 is accepted");
    n = jpeg_header(data, 0xC0, 8, 320, 200, 3, 0x21);
    check(buddy_pin_jpeg_info(data, n, &w, &h), "pin pictures: 4:2:2 is accepted");
    n = jpeg_header(data, 0xC0, 8, 64, 64, 1, 0x11);
    check(buddy_pin_jpeg_info(data, n, &w, &h) && w == 64, "pin pictures: greyscale is accepted");
    n = jpeg_header(data, 0xC2, 8, 320, 200, 3, 0x22);
    check(!buddy_pin_jpeg_info(data, n, &w, &h), "pin pictures: progressive JPEGs are rejected");
    n = jpeg_header(data, 0xC9, 8, 320, 200, 3, 0x22);
    check(!buddy_pin_jpeg_info(data, n, &w, &h), "pin pictures: arithmetic coding is rejected");
    n = jpeg_header(data, 0xC0, 12, 320, 200, 3, 0x22);
    check(!buddy_pin_jpeg_info(data, n, &w, &h), "pin pictures: 12-bit samples are rejected");
    n = jpeg_header(data, 0xC0, 8, 320, 200, 4, 0x11);
    check(!buddy_pin_jpeg_info(data, n, &w, &h), "pin pictures: CMYK is rejected");
    n = jpeg_header(data, 0xC0, 8, 320, 200, 3, 0x41);
    check(!buddy_pin_jpeg_info(data, n, &w, &h), "pin pictures: sampling TJpgDec can't decode is rejected");
    n = jpeg_header(data, 0xC0, 8, 0, 200, 3, 0x22);
    check(!buddy_pin_jpeg_info(data, n, &w, &h), "pin pictures: an empty picture is rejected");
    n = jpeg_header(data, 0xC0, 8, 320, 200, 3, 0x22);
    bool truncated = true;
    for (size_t cut = 0; cut < n - 2; ++cut) truncated = truncated && !buddy_pin_jpeg_info(data, cut, &w, &h);
    check(truncated, "pin pictures: a header cut short anywhere is rejected");
    data[0] = 0x89;
    check(!buddy_pin_jpeg_info(data, n, &w, &h) && !buddy_pin_jpeg_info(NULL, 0, &w, &h), "pin pictures: other files are rejected");
    const uint8_t scan_first[] = { 0xFF, 0xD8, 0xFF, 0xDA, 0x00, 0x02, 0xFF, 0xC0, 0x00, 0x11 };
    check(!buddy_pin_jpeg_info(scan_first, sizeof(scan_first), &w, &h), "pin pictures: a scan before the frame is rejected");
    const uint8_t overlong[] = { 0xFF, 0xD8, 0xFF, 0xE0, 0xFF, 0xF0, 0, 0 };
    check(!buddy_pin_jpeg_info(overlong, sizeof(overlong), &w, &h), "pin pictures: a segment longer than the file is rejected");
    check(buddy_pin_size_fits(800, 480, 800, 480) && buddy_pin_size_fits(1066, 600, 800, 480) && buddy_pin_size_fits(1, 1, 320, 240),
          "pin pictures: up to twice the screen fits");
    check(!buddy_pin_size_fits(1601, 100, 800, 480) && !buddy_pin_size_fits(100, 961, 800, 480) && !buddy_pin_size_fits(1600, 960, 800, 480) &&
          !buddy_pin_size_fits(641, 100, 320, 240) && !buddy_pin_size_fits(0, 10, 800, 480),
          "pin pictures: wider, taller or bigger than the display can hold decoded is rejected");
}
