#include "buddy_plugin_pkg.h"
#include <stdio.h>
#include <string.h>
#include "cJSON.h"
#include "buddy_telemetry_parse.h"

static const char *const languages[BUDDY_PLUGIN_LANGUAGES] = {"en", "pl"};

const char *buddy_plugin_error_name(buddy_plugin_error_t error)
{
    switch (error) {
    case BUDDY_PLUGIN_OK: return "ok";
    case BUDDY_PLUGIN_ERR_HEADER: return "not_a_package";
    case BUDDY_PLUGIN_ERR_TOO_LARGE: return "too_large";
    case BUDDY_PLUGIN_ERR_MANIFEST: return "bad_manifest";
    case BUDDY_PLUGIN_ERR_API_MAJOR: return "api_major";
    case BUDDY_PLUGIN_ERR_API_NEWER: return "api_newer";
    case BUDDY_PLUGIN_ERR_HASH: return "hash_mismatch";
    case BUDDY_PLUGIN_ERR_SIGNATURE: return "bad_signature";
    case BUDDY_PLUGIN_ERR_UPLOAD: return "upload_order";
    case BUDDY_PLUGIN_ERR_FULL: return "no_free_slot";
    case BUDDY_PLUGIN_ERR_LOAD: return "load_failed";
    case BUDDY_PLUGIN_ERR_STORAGE: return "storage";
    }
    return "unknown";
}

static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

buddy_plugin_error_t buddy_plugin_layout(const uint8_t *header, size_t length, uint32_t total, buddy_plugin_layout_t *out)
{
    if (!header || !out || length < BUDDY_PLUGIN_HEADER_SIZE || memcmp(header, BUDDY_PLUGIN_MAGIC, 8) != 0) return BUDDY_PLUGIN_ERR_HEADER;
    buddy_plugin_layout_t l = {le32(header + 8), le32(header + 12), le32(header + 16)};
    if (l.manifest_length < 2 || l.manifest_length > BUDDY_PLUGIN_MANIFEST_MAX) return BUDDY_PLUGIN_ERR_HEADER;
    if (l.signature_length != 0 && l.signature_length != BUDDY_PLUGIN_SIGNATURE) return BUDDY_PLUGIN_ERR_HEADER;
    if (l.elf_length < BUDDY_PLUGIN_ELF_MIN) return BUDDY_PLUGIN_ERR_HEADER;
    if (l.elf_length > BUDDY_PLUGIN_ELF_MAX) return BUDDY_PLUGIN_ERR_TOO_LARGE;
    /* Each length is bounded above, so the sum cannot wrap. */
    if (BUDDY_PLUGIN_HEADER_SIZE + l.manifest_length + l.signature_length + l.elf_length != total) return BUDDY_PLUGIN_ERR_HEADER;
    *out = l;
    return BUDDY_PLUGIN_OK;
}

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
        out->sha256[i] = (uint8_t)(hi << 4 | lo);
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

buddy_plugin_error_t buddy_plugin_api_check(const buddy_plugin_manifest_t *manifest, unsigned major, unsigned minor)
{
    if (manifest->api_major != major) return BUDDY_PLUGIN_ERR_API_MAJOR;
    if (manifest->api_minor > minor) return BUDDY_PLUGIN_ERR_API_NEWER;
    return BUDDY_PLUGIN_OK;
}

buddy_plugin_error_t buddy_plugin_hash_check(const buddy_plugin_manifest_t *manifest, const uint8_t sha256[32])
{
    /* Not secret, so a plain comparison is fine. */
    return memcmp(manifest->sha256, sha256, 32) == 0 ? BUDDY_PLUGIN_OK : BUDDY_PLUGIN_ERR_HASH;
}

static const char *lookup(const buddy_plugin_manifest_t *m, unsigned language, const char *key)
{
    for (unsigned i = 0; i < m->string_count[language]; ++i)
        if (!strcmp(m->pool + m->string_key[language][i], key)) return m->pool + m->string_value[language][i];
    return NULL;
}

const char *buddy_plugin_string(const buddy_plugin_manifest_t *manifest, const char *language, const char *key)
{
    if (!manifest || !key) return NULL;
    for (unsigned i = 1; language && i < BUDDY_PLUGIN_LANGUAGES; ++i)
        if (!strcmp(language, languages[i])) { const char *v = lookup(manifest, i, key); if (v) return v; }
    return lookup(manifest, 0, key);
}

const char *buddy_plugin_name(const buddy_plugin_manifest_t *manifest, const char *language)
{
    const char *name = buddy_plugin_string(manifest, language, "name");
    return name && strlen(name) <= 24 ? name : manifest->name;
}

const char *buddy_plugin_description(const buddy_plugin_manifest_t *manifest, const char *language)
{
    const char *value = buddy_plugin_string(manifest, language, "description");
    return value ? value : "";
}

void buddy_plugin_hex(const uint8_t *hash, unsigned bytes, char *out)
{
    static const char digits[] = "0123456789abcdef";
    for (unsigned i = 0; i < bytes; ++i) { out[i * 2] = digits[hash[i] >> 4]; out[i * 2 + 1] = digits[hash[i] & 15]; }
    out[bytes * 2] = 0;
}

buddy_plugin_error_t buddy_plugin_upload_chunk(buddy_plugin_upload_t *upload, uint32_t offset, uint32_t length, uint32_t total)
{
    if (offset == 0) {
        upload->active = false;
        if (total < BUDDY_PLUGIN_HEADER_SIZE + 2 + BUDDY_PLUGIN_ELF_MIN) return BUDDY_PLUGIN_ERR_HEADER;
        if (total > BUDDY_PLUGIN_PACKAGE_MAX) return BUDDY_PLUGIN_ERR_TOO_LARGE;
        /* The first chunk holds the whole header, so it can be checked before anything is kept. */
        if (length < BUDDY_PLUGIN_HEADER_SIZE) return BUDDY_PLUGIN_ERR_UPLOAD;
        upload->active = true;
        upload->total = total;
        upload->received = 0;
    }
    if (!upload->active || total != upload->total || offset != upload->received || length == 0 ||
        length > BUDDY_PLUGIN_CHUNK_MAX || length > upload->total - upload->received) return BUDDY_PLUGIN_ERR_UPLOAD;
    upload->received += length;
    return BUDDY_PLUGIN_OK;
}
