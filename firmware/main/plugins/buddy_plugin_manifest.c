/* The manifest parser (buddy_plugin_pkg.h). */
#include <stdio.h>
#include <string.h>
#include "buddy_plugin_pkg.h"
#include "buddy_telemetry_parse.h"
#include "cJSON.h"

static const char *const languages[BUDDY_PLUGIN_LANGUAGES] = {"en", "pl"};

/* Text of 1 to size-1 bytes that the display can show. */
static bool text(const cJSON *object, const char *key, char *out, size_t size, bool required)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(object, key);
    if (!item) { out[0] = 0; return !required; }
    if (!buddy_json_text(object, key, out, size)) return false;
    return !required || out[0];
}

static bool id_valid(const char *id)
{
    size_t n = strlen(id);
    if (n < 2 || n > BUDDY_PLUGIN_ID_MAX || id[0] < 'a' || id[0] > 'z') return false;
    for (size_t i = 0; i < n; ++i)
        if (!((id[i] >= 'a' && id[i] <= 'z') || (id[i] >= '0' && id[i] <= '9') || id[i] == '_')) return false;
    return true;
}

static bool version_valid(const char *v)
{
    if (!v[0]) return false;
    for (const char *p = v; *p; ++p)
        if (!((*p >= '0' && *p <= '9') || (*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || *p == '.' || *p == '-' || *p == '+')) return false;
    return true;
}

static int hex_digit(char c)
{
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

/* "M.m" with each part 0 to 255 and no leading zeros or signs. */
static bool api_valid(const char *s, uint8_t *major, uint8_t *minor)
{
    unsigned parts[2] = {0, 0}, part = 0, digits = 0;
    for (const char *p = s;; ++p) {
        if (*p >= '0' && *p <= '9') {
            if (digits && parts[part] == 0) return false;
            parts[part] = parts[part] * 10 + (unsigned)(*p - '0');
            if (++digits > 3 || parts[part] > 255) return false;
        } else if (*p == '.' && part == 0 && digits) { part = 1; digits = 0; }
        else if (*p == 0 && part == 1 && digits) break;
        else return false;
    }
    *major = (uint8_t)parts[0]; *minor = (uint8_t)parts[1];
    return true;
}

/* An array of up to `max` arrays of `width` whole numbers within the 100 x 100 grid. */
static bool shapes(const cJSON *array, unsigned max, unsigned width, uint8_t *out, uint8_t *count)
{
    *count = 0;
    if (!array) return true;
    if (!cJSON_IsArray(array) || cJSON_GetArraySize(array) > (int)max) return false;
    const cJSON *row;
    cJSON_ArrayForEach(row, array) {
        if (!cJSON_IsArray(row) || cJSON_GetArraySize(row) != (int)width) return false;
        unsigned i = 0;
        const cJSON *value;
        cJSON_ArrayForEach(value, row) {
            if (!cJSON_IsNumber(value) || value->valuedouble < 0 || value->valuedouble > 100 || value->valuedouble != (double)(int)value->valuedouble) return false;
            out[*count * width + i++] = (uint8_t)value->valueint;
        }
        ++*count;
    }
    return true;
}

static bool pool_add(buddy_plugin_manifest_t *m, const char *value, uint16_t *offset)
{
    size_t n = strlen(value) + 1;
    if (m->pool_used + n > sizeof(m->pool)) return false;
    memcpy(m->pool + m->pool_used, value, n);
    *offset = m->pool_used;
    m->pool_used = (uint16_t)(m->pool_used + n);
    return true;
}

static bool string_key_valid(const char *key)
{
    size_t n = strlen(key);
    if (n < 1 || n > 23) return false;
    for (size_t i = 0; i < n; ++i)
        if (!((key[i] >= 'a' && key[i] <= 'z') || (key[i] >= '0' && key[i] <= '9') || key[i] == '_')) return false;
    return true;
}

static bool strings(const cJSON *object, buddy_plugin_manifest_t *m)
{
    if (!object) return true;
    if (!cJSON_IsObject(object)) return false;
    const cJSON *table;
    cJSON_ArrayForEach(table, object) {
        unsigned language = BUDDY_PLUGIN_LANGUAGES;
        for (unsigned i = 0; i < BUDDY_PLUGIN_LANGUAGES; ++i) if (table->string && !strcmp(table->string, languages[i])) language = i;
        /* Unknown languages are left for newer firmware. */
        if (language == BUDDY_PLUGIN_LANGUAGES) continue;
        if (!cJSON_IsObject(table) || m->string_count[language]) return false;
        const cJSON *entry;
        cJSON_ArrayForEach(entry, table) {
            char value[BUDDY_PLUGIN_STRING_MAX + 1];
            if (m->string_count[language] >= BUDDY_PLUGIN_STRINGS || !entry->string || !string_key_valid(entry->string) ||
                !cJSON_IsString(entry) || !text(table, entry->string, value, sizeof(value), true)) return false;
            for (unsigned i = 0; i < m->string_count[language]; ++i)
                if (!strcmp(m->pool + m->string_key[language][i], entry->string)) return false;
            unsigned n = m->string_count[language];
            if (!pool_add(m, entry->string, &m->string_key[language][n]) || !pool_add(m, value, &m->string_value[language][n])) return false;
            m->string_count[language] = (uint8_t)(n + 1);
        }
    }
    return true;
}

buddy_plugin_error_t buddy_plugin_manifest_parse(const char *json, size_t length, uint32_t elf_length, buddy_plugin_manifest_t *out)
{
    if (!json || !out || length < 2 || length > BUDDY_PLUGIN_MANIFEST_MAX) return BUDDY_PLUGIN_ERR_MANIFEST;
    memset(out, 0, sizeof(*out));
    if (!buddy_display_text_valid(json, length)) return BUDDY_PLUGIN_ERR_MANIFEST;
    cJSON *root = cJSON_ParseWithLength(json, length);
    bool ok = cJSON_IsObject(root);
    const cJSON *format = ok ? cJSON_GetObjectItemCaseSensitive(root, "format") : NULL;
    ok = ok && cJSON_IsNumber(format) && format->valuedouble == 1;
    char api[8], sha[65];
    ok = ok && text(root, "id", out->id, sizeof(out->id), true) && id_valid(out->id) &&
         text(root, "name", out->name, sizeof(out->name), true) &&
         text(root, "version", out->version, sizeof(out->version), true) && version_valid(out->version) &&
         text(root, "author", out->author, sizeof(out->author), false) &&
         text(root, "api", api, sizeof(api), true) && api_valid(api, &out->api_major, &out->api_minor) &&
         text(root, "sha256", sha, sizeof(sha), true) && strlen(sha) == 64;
    for (unsigned i = 0; ok && i < 32; ++i) {
        int hi = hex_digit(sha[i * 2]), lo = hex_digit(sha[i * 2 + 1]);
        ok = hi >= 0 && lo >= 0;
        if (ok) out->sha256[i] = (uint8_t)(hi << 4 | lo);
    }
    uint32_t size = 0;
    ok = ok && cJSON_IsNumber(cJSON_GetObjectItemCaseSensitive(root, "size")) && buddy_json_uint32(root, "size", BUDDY_PLUGIN_ELF_MAX, &size) && size == elf_length;
    out->elf_size = size;
    ok = ok && buddy_json_bool(root, "autoload", &out->autoload);
    const cJSON *icon = ok ? cJSON_GetObjectItemCaseSensitive(root, "icon") : NULL;
    ok = ok && (!icon || cJSON_IsObject(icon)) &&
         shapes(cJSON_GetObjectItemCaseSensitive(icon, "lines"), BUDDY_PLUGIN_ICON_LINES, 4, &out->lines[0][0], &out->icon_lines) &&
         shapes(cJSON_GetObjectItemCaseSensitive(icon, "boxes"), BUDDY_PLUGIN_ICON_BOXES, 5, &out->boxes[0][0], &out->icon_boxes);
    ok = ok && strings(cJSON_GetObjectItemCaseSensitive(root, "strings"), out);
    cJSON_Delete(root);
    if (!ok) { memset(out, 0, sizeof(*out)); return BUDDY_PLUGIN_ERR_MANIFEST; }
    snprintf(out->key, sizeof(out->key), "p_%s", out->id);
    return BUDDY_PLUGIN_OK;
}

