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

/* {"en": "...", "pl": "..."}: English is required, other languages are optional and unknown ones
 * are left for newer firmware. */
static bool label(const cJSON *object, buddy_plugin_manifest_t *m, uint16_t out[BUDDY_PLUGIN_LANGUAGES])
{
    if (!cJSON_IsObject(object)) return false;
    for (unsigned i = 0; i < BUDDY_PLUGIN_LANGUAGES; ++i) {
        out[i] = BUDDY_PLUGIN_NO_TEXT;
        char value[BUDDY_PLUGIN_STRING_MAX + 1];
        if (!text(object, languages[i], value, sizeof(value), i == 0)) return false;
        if (value[0] && !pool_add(m, value, &out[i])) return false;
    }
    return true;
}

static bool whole(const cJSON *item, int32_t min, int32_t max, int32_t *out)
{
    if (!cJSON_IsNumber(item) || item->valuedouble < min || item->valuedouble > max || item->valuedouble != (double)(int32_t)item->valuedouble) return false;
    *out = (int32_t)item->valuedouble;
    return true;
}

#define SETTING_NUMBER_LIMIT 1000000000

static bool setting(const cJSON *entry, buddy_plugin_manifest_t *m)
{
    static const char *const types[] = {"switch", "choice", "number", "text"};
    if (!cJSON_IsObject(entry)) return false;
    const char *type = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(entry, "type"));
    if (!type) return false;
    unsigned kind = 4;
    for (unsigned i = 0; i < 4; ++i) if (!strcmp(type, types[i])) kind = i;
    /* A kind of setting newer firmware knows is left out here. */
    if (kind == 4) return true;
    if (m->setting_count >= BUDDY_PLUGIN_SETTINGS) return false;
    buddy_plugin_setting_t *s = &m->settings[m->setting_count];
    memset(s, 0, sizeof(*s));
    s->type = (uint8_t)kind;
    if (!text(entry, "key", s->key, sizeof(s->key), true) || !string_key_valid(s->key) || strlen(s->key) > BUDDY_PLUGIN_KEY_MAX) return false;
    for (unsigned i = 0; i < m->setting_count; ++i) if (!strcmp(m->settings[i].key, s->key)) return false;
    if (!label(cJSON_GetObjectItemCaseSensitive(entry, "label"), m, s->label)) return false;
    const cJSON *initial = cJSON_GetObjectItemCaseSensitive(entry, "default");
    switch (kind) {
    case BUDDY_PLUGIN_SETTING_SWITCH:
        if (initial && !cJSON_IsBool(initial)) return false;
        s->initial = cJSON_IsTrue(initial);
        break;
    case BUDDY_PLUGIN_SETTING_CHOICE: {
        const cJSON *choices = cJSON_GetObjectItemCaseSensitive(entry, "choices"), *choice;
        if (!cJSON_IsArray(choices) || cJSON_GetArraySize(choices) < 2 || cJSON_GetArraySize(choices) > (int)BUDDY_PLUGIN_CHOICES) return false;
        int found = initial ? -1 : 0;
        cJSON_ArrayForEach(choice, choices) {
            char value[BUDDY_PLUGIN_KEY_MAX + 1];
            unsigned n = s->choice_count;
            if (!cJSON_IsObject(choice) || !text(choice, "value", value, sizeof(value), true) || !string_key_valid(value) ||
                strlen(value) > BUDDY_PLUGIN_KEY_MAX) return false;
            for (unsigned i = 0; i < n; ++i) if (!strcmp(m->pool + s->choice_value[i], value)) return false;
            if (!pool_add(m, value, &s->choice_value[n]) || !label(cJSON_GetObjectItemCaseSensitive(choice, "label"), m, s->choice_label[n])) return false;
            if (initial && cJSON_IsString(initial) && !strcmp(initial->valuestring, value)) found = (int)n;
            s->choice_count = (uint8_t)(n + 1);
        }
        if (found < 0) return false;
        s->initial = found;
        break;
    }
    case BUDDY_PLUGIN_SETTING_NUMBER:
        if (!whole(cJSON_GetObjectItemCaseSensitive(entry, "min"), -SETTING_NUMBER_LIMIT, SETTING_NUMBER_LIMIT, &s->min) ||
            !whole(cJSON_GetObjectItemCaseSensitive(entry, "max"), -SETTING_NUMBER_LIMIT, SETTING_NUMBER_LIMIT, &s->max) || s->min >= s->max) return false;
        s->initial = s->min;
        if (initial && !whole(initial, s->min, s->max, &s->initial)) return false;
        break;
    default: {
        int32_t longest = 32;
        const cJSON *max_length = cJSON_GetObjectItemCaseSensitive(entry, "max_length");
        if (max_length && !whole(max_length, 1, BUDDY_PLUGIN_TEXT_MAX, &longest)) return false;
        s->max_length = (uint8_t)longest;
        char value[BUDDY_PLUGIN_TEXT_MAX + 1] = "";
        if (initial && (!cJSON_IsString(initial) || !text(entry, "default", value, sizeof(value), false) || strlen(value) > s->max_length)) return false;
        if (!pool_add(m, value, &s->text)) return false;
        break;
    }
    }
    m->setting_count++;
    return true;
}

static bool settings(const cJSON *array, buddy_plugin_manifest_t *m)
{
    if (!array) return true;
    /* Room for kinds this firmware leaves out, but not without end. */
    if (!cJSON_IsArray(array) || cJSON_GetArraySize(array) > (int)(2 * BUDDY_PLUGIN_SETTINGS)) return false;
    const cJSON *entry;
    cJSON_ArrayForEach(entry, array) if (!setting(entry, m)) return false;
    return true;
}

/* "permissions": up to 8 words of a-z and _; "domains": up to 8 {"host", "why"}. */
static bool declarations(const cJSON *root, buddy_plugin_manifest_t *m)
{
    const cJSON *list = cJSON_GetObjectItemCaseSensitive(root, "permissions"), *item;
    if (list) {
        if (!cJSON_IsArray(list) || cJSON_GetArraySize(list) > (int)BUDDY_PLUGIN_PERMISSIONS) return false;
        cJSON_ArrayForEach(item, list) {
            const char *word = cJSON_GetStringValue(item);
            if (!word || !string_key_valid(word) || strlen(word) > 15) return false;
            for (unsigned i = 0; i < m->permission_count; ++i) if (!strcmp(m->pool + m->permission[i], word)) return false;
            if (!pool_add(m, word, &m->permission[m->permission_count])) return false;
            m->permission_count++;
        }
    }
    list = cJSON_GetObjectItemCaseSensitive(root, "domains");
    if (list) {
        if (!cJSON_IsArray(list) || cJSON_GetArraySize(list) > (int)BUDDY_PLUGIN_DOMAINS) return false;
        cJSON_ArrayForEach(item, list) {
            char host[BUDDY_PLUGIN_HOST_MAX + 1], why[BUDDY_PLUGIN_STRING_MAX + 1];
            if (!cJSON_IsObject(item) || !text(item, "host", host, sizeof(host), true) || !text(item, "why", why, sizeof(why), false)) return false;
            for (const char *c = host; *c; ++c)
                if (!((*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') || *c == '.' || *c == '-' || (*c == '*' && c == host))) return false;
            unsigned n = m->domain_count;
            if (!pool_add(m, host, &m->domain_host[n]) || !pool_add(m, why, &m->domain_why[n])) return false;
            m->domain_count = (uint8_t)(n + 1);
        }
    }
    return true;
}

buddy_plugin_error_t buddy_plugin_values_parse(const buddy_plugin_manifest_t *manifest, const char *json, size_t length, buddy_plugin_values_t *out)
{
    if (!manifest || !json || !out || length < 2 || length > 2048) return BUDDY_PLUGIN_ERR_SETTINGS;
    memset(out, 0, sizeof(*out));
    if (!buddy_display_text_valid(json, length)) return BUDDY_PLUGIN_ERR_SETTINGS;
    cJSON *root = cJSON_ParseWithLength(json, length);
    bool ok = cJSON_IsObject(root) && cJSON_GetArraySize(root) >= 1 && cJSON_GetArraySize(root) <= (int)BUDDY_PLUGIN_SETTINGS;
    const cJSON *item;
    if (ok) cJSON_ArrayForEach(item, root) {
        unsigned index = manifest->setting_count;
        for (unsigned i = 0; item->string && i < manifest->setting_count; ++i) if (!strcmp(manifest->settings[i].key, item->string)) index = i;
        for (unsigned i = 0; i < out->count; ++i) if (out->setting[i] == index) index = manifest->setting_count;
        if (index == manifest->setting_count) { ok = false; break; }
        const buddy_plugin_setting_t *s = &manifest->settings[index];
        char *value = out->value[out->count];
        switch (s->type) {
        case BUDDY_PLUGIN_SETTING_SWITCH:
            ok = cJSON_IsBool(item);
            if (ok) strcpy(value, cJSON_IsTrue(item) ? "1" : "0");
            break;
        case BUDDY_PLUGIN_SETTING_NUMBER: {
            int32_t number;
            ok = whole(item, s->min, s->max, &number);
            if (ok) snprintf(value, BUDDY_PLUGIN_TEXT_MAX + 1, "%ld", (long)number);
            break;
        }
        default:
            /* Checked display text, then against what the setting allows. */
            ok = cJSON_IsString(item) && buddy_json_text(root, item->string, value, BUDDY_PLUGIN_TEXT_MAX + 1) &&
                 buddy_plugin_setting_valid(manifest, s, value, strlen(value));
            break;
        }
        if (!ok) break;
        out->setting[out->count++] = (uint8_t)index;
    }
    cJSON_Delete(root);
    if (!ok) { memset(out, 0, sizeof(*out)); return BUDDY_PLUGIN_ERR_SETTINGS; }
    return BUDDY_PLUGIN_OK;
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
    ok = ok && settings(cJSON_GetObjectItemCaseSensitive(root, "settings"), out);
    ok = ok && declarations(root, out);
    cJSON_Delete(root);
    if (!ok) { memset(out, 0, sizeof(*out)); return BUDDY_PLUGIN_ERR_MANIFEST; }
    snprintf(out->key, sizeof(out->key), "p_%s", out->id);
    return BUDDY_PLUGIN_OK;
}

