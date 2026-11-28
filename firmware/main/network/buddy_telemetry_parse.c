#include "buddy_telemetry_parse.h"

#include <limits.h>
#include <math.h>
#include <string.h>


static bool valid_display_utf8(const char *value, size_t length)
{
    for (size_t i = 0; i < length;) {
        unsigned char first = (unsigned char)value[i++];
        uint32_t point;
        unsigned remaining;
        uint32_t minimum;
        if (first < 0x80) {
            point = first;
            remaining = 0;
            minimum = 0;
        } else if (first >= 0xC2 && first <= 0xDF) {
            point = first & 0x1F;
            remaining = 1;
            minimum = 0x80;
        } else if (first >= 0xE0 && first <= 0xEF) {
            point = first & 0x0F;
            remaining = 2;
            minimum = 0x800;
        } else if (first >= 0xF0 && first <= 0xF4) {
            point = first & 0x07;
            remaining = 3;
            minimum = 0x10000;
        } else return false;
        if (i + remaining > length) return false;
        while (remaining--) {
            unsigned char next = (unsigned char)value[i++];
            if ((next & 0xC0) != 0x80) return false;
            point = (point << 6) | (next & 0x3F);
        }
        if (point < minimum || point > 0x10FFFF ||
            (point >= 0xD800 && point <= 0xDFFF) || point < 32 ||
            (point >= 0x7F && point <= 0x9F) || point == 0x2028 || point == 0x2029) return false;
    }
    return true;
}

bool buddy_display_text_valid(const char *value, size_t length)
{
    return value && valid_display_utf8(value, length);
}

bool buddy_json_text(const cJSON *object, const char *key, char *out, size_t size)
{
    const cJSON *value = cJSON_GetObjectItemCaseSensitive(object, key);
    if (!value || cJSON_IsNull(value)) {
        out[0] = '\0';
        return true;
    }
    if (!cJSON_IsString(value) || !value->valuestring) return false;
    size_t length = strlen(value->valuestring);
    if (length >= size || !valid_display_utf8(value->valuestring, length)) return false;
    strlcpy(out, value->valuestring, size);
    return true;
}

static bool get_metric(const cJSON *object, const char *key, double min, double max, double *out)
{
    const cJSON *value = cJSON_GetObjectItemCaseSensitive(object, key);
    if (!value || cJSON_IsNull(value)) {
        *out = NAN;
        return true;
    }
    if (!cJSON_IsNumber(value) || !isfinite(value->valuedouble) ||
        value->valuedouble < min || value->valuedouble > max) return false;
    *out = value->valuedouble;
    return true;
}

bool buddy_json_float(const cJSON *object, const char *key, double min, double max, float *out)
{
    double value;
    if (!get_metric(object, key, min, max, &value)) return false;
    *out = (float)value;
    return true;
}

static bool get_uint64(const cJSON *object, const char *key, uint64_t *out)
{
    double value;
    if (!get_metric(object, key, 0, 9007199254740991.0, &value) ||
        !isfinite(value) || floor(value) != value) return false;
    *out = (uint64_t)value;
    return true;
}

/* Optional per-app choice: {"music":bool,"codex":bool,"claude":bool}, all three required when present,
 * plus an optional "printer":bool; without it the Printer app follows the other three. An optional
 * "pins":bool opens the Pins app for a new pin; without it Pins never opens by itself. */
static bool parse_auto_open(const cJSON *root, buddy_stats_t *stats)
{
    const cJSON *value = cJSON_GetObjectItemCaseSensitive(root, "auto_open");
    if (!value) return true;
    const cJSON *music = cJSON_GetObjectItemCaseSensitive(value, "music");
    const cJSON *codex = cJSON_GetObjectItemCaseSensitive(value, "codex");
    const cJSON *claude = cJSON_GetObjectItemCaseSensitive(value, "claude");
    const cJSON *printer = cJSON_GetObjectItemCaseSensitive(value, "printer");
    const cJSON *pins = cJSON_GetObjectItemCaseSensitive(value, "pins");
    if (!cJSON_IsObject(value) || !cJSON_IsBool(music) || !cJSON_IsBool(codex) || !cJSON_IsBool(claude) || (printer && !cJSON_IsBool(printer)) ||
        (pins && !cJSON_IsBool(pins))) return false;
    stats->auto_open_pins = cJSON_IsTrue(pins);
    stats->auto_open_music = cJSON_IsTrue(music); stats->auto_open_codex = cJSON_IsTrue(codex); stats->auto_open_claude = cJSON_IsTrue(claude);
    stats->auto_open_apps = stats->auto_open_music || stats->auto_open_codex || stats->auto_open_claude;
    stats->auto_open_printer = printer ? cJSON_IsTrue(printer) : stats->auto_open_apps;
    stats->auto_open_apps |= stats->auto_open_printer;
    return true;
}

bool buddy_json_bool(const cJSON *object, const char *key, bool *out)
{
    const cJSON *value = cJSON_GetObjectItemCaseSensitive(object, key);
    if (!value) {
        *out = false;
        return true;
    }
    if (!cJSON_IsBool(value)) return false;
    *out = cJSON_IsTrue(value);
    return true;
}

bool buddy_json_uint32(const cJSON *object, const char *key, uint32_t maximum, uint32_t *out)
{
    const cJSON *value = cJSON_GetObjectItemCaseSensitive(object, key);
    if (!value) {
        *out = 0;
        return true;
    }
    if (!cJSON_IsNumber(value) || !isfinite(value->valuedouble) || value->valuedouble < 0 ||
        value->valuedouble > maximum || floor(value->valuedouble) != value->valuedouble) return false;
    *out = (uint32_t)value->valuedouble;
    return true;
}

static bool bounded_json(const char *payload, size_t length)
{
    unsigned depth = 0;
    bool in_string = false;
    bool escaped = false;
    for (size_t i = 0; i < length; ++i) {
        unsigned char c = (unsigned char)payload[i];
        if (c == '\0') return false;
        if (in_string) {
            if (escaped) {
                /* cJSON strings are NUL-terminated; do not allow an escaped
                 * NUL to conceal the rest of a decoded field. */
                if (c == 'u' && i + 4 < length && memcmp(payload + i + 1, "0000", 4) == 0) return false;
                escaped = false;
            }
            else if (c == '\\') escaped = true;
            else if (c == '"') in_string = false;
        } else if (c == '"') {
            in_string = true;
        } else if (c == '{' || c == '[') {
            if (++depth > 8) return false;
        } else if (c == '}' || c == ']') {
            if (!depth) return false;
            --depth;
        }
    }
    return !in_string && depth == 0;
}

bool buddy_json_named(const cJSON *object, const char *key, const char *const *names, unsigned count, bool required, uint8_t *out)
{
    const cJSON *value = cJSON_GetObjectItemCaseSensitive(object, key);
    *out = 0;
    if (!value) return !required;
    if (!cJSON_IsString(value)) return false;
    for (unsigned i = 0; i < count; ++i) if (strcmp(value->valuestring, names[i]) == 0) { *out = (uint8_t)i; return true; }
    return false;
}

bool buddy_telemetry_parse(const char *payload, size_t length, buddy_stats_t *stats)
{
    if (!bounded_json(payload, length)) return false;
    cJSON *root = cJSON_ParseWithLengthOpts(payload, length + 1, NULL, true);
    if (!root) return false;
    const cJSON *type = cJSON_GetObjectItemCaseSensitive(root, "type");
    const cJSON *version = cJSON_GetObjectItemCaseSensitive(root, "v");
    const cJSON *cpu = cJSON_GetObjectItemCaseSensitive(root, "cpu");
    const cJSON *gpu = cJSON_GetObjectItemCaseSensitive(root, "gpu");
    const cJSON *memory = cJSON_GetObjectItemCaseSensitive(root, "memory");
    const cJSON *network = cJSON_GetObjectItemCaseSensitive(root, "network");
    const cJSON *auto_open = cJSON_GetObjectItemCaseSensitive(root, "auto_open_apps");
    memset(stats, 0, sizeof(*stats));
    /* Older companions omit this setting and keep their existing behavior. */
    stats->auto_open_apps = !auto_open || cJSON_IsTrue(auto_open);
    stats->auto_open_music = stats->auto_open_codex = stats->auto_open_claude = stats->auto_open_printer = stats->auto_open_apps;
    uint64_t timestamp;
    bool valid = cJSON_IsObject(root) && cJSON_IsString(type) &&
                 strcmp(type->valuestring, "pc.stats") == 0 &&
                 cJSON_IsNumber(version) && version->valuedouble == 1 &&
                 cJSON_IsObject(cpu) && cJSON_IsObject(gpu) &&
                 cJSON_IsObject(memory) && cJSON_IsObject(network) &&
                 (!auto_open || cJSON_IsBool(auto_open)) && parse_auto_open(root, stats) &&
                 buddy_json_bool(root, "away", &stats->away) &&
                 buddy_json_text(root, "hostname", stats->hostname, sizeof(stats->hostname)) &&
                 buddy_json_text(cpu, "name", stats->cpu_name, sizeof(stats->cpu_name)) &&
                 buddy_json_text(gpu, "name", stats->gpu_name, sizeof(stats->gpu_name)) &&
                 get_uint64(root, "seq", &stats->sequence) &&
                 get_uint64(root, "timestamp", &timestamp) &&
                 get_uint64(root, "uptime_s", &stats->uptime_s) &&
                 buddy_json_float(cpu, "usage", 0, 100, &stats->cpu_usage) &&
                 buddy_json_float(cpu, "temperature", -100, 200, &stats->cpu_temperature) &&
                 buddy_json_float(gpu, "usage", 0, 100, &stats->gpu_usage) &&
                 buddy_json_float(gpu, "temperature", -100, 200, &stats->gpu_temperature) &&
                 buddy_json_float(gpu, "vram_used_mb", 0, 1e9, &stats->vram_used_mb) &&
                 buddy_json_float(gpu, "vram_total_mb", 0, 1e9, &stats->vram_total_mb) &&
                 buddy_json_float(memory, "usage", 0, 100, &stats->memory_usage) &&
                 buddy_json_float(memory, "used_mb", 0, 1e9, &stats->memory_used_mb) &&
                 buddy_json_float(memory, "total_mb", 0, 1e9, &stats->memory_total_mb) &&
                 get_metric(network, "rx_bps", 0, 1e15, &stats->network_rx_bps) &&
                 get_metric(network, "tx_bps", 0, 1e15, &stats->network_tx_bps) &&
                 buddy_telemetry_sections(root, stats);
    if (valid) stats->timestamp_ms = (int64_t)timestamp;
    cJSON_Delete(root);
    return valid;
}
