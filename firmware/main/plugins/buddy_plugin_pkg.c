/* Packages, versions, strings and uploads. The manifest parser, which needs cJSON, is in
 * buddy_plugin_manifest.c, so the simulator can share this part without it. */
#include "buddy_plugin_pkg.h"
#include <stdio.h>
#include <string.h>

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
    case BUDDY_PLUGIN_ERR_SETTINGS: return "bad_settings";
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

static const char *labelled(const buddy_plugin_manifest_t *m, const uint16_t *label, const char *language)
{
    for (unsigned i = 1; language && i < BUDDY_PLUGIN_LANGUAGES; ++i)
        if (!strcmp(language, languages[i]) && label[i] != BUDDY_PLUGIN_NO_TEXT) return m->pool + label[i];
    return label[0] != BUDDY_PLUGIN_NO_TEXT ? m->pool + label[0] : "";
}

const char *buddy_plugin_setting_label(const buddy_plugin_manifest_t *manifest, const buddy_plugin_setting_t *setting, const char *language)
{
    return labelled(manifest, setting->label, language);
}

const char *buddy_plugin_choice_label(const buddy_plugin_manifest_t *manifest, const buddy_plugin_setting_t *setting, unsigned choice,
                                      const char *language)
{
    return choice < setting->choice_count ? labelled(manifest, setting->choice_label[choice], language) : "";
}

void buddy_plugin_setting_default(const buddy_plugin_manifest_t *manifest, const buddy_plugin_setting_t *setting, char *out, size_t size)
{
    switch (setting->type) {
    case BUDDY_PLUGIN_SETTING_SWITCH: snprintf(out, size, "%s", setting->initial ? "1" : "0"); break;
    case BUDDY_PLUGIN_SETTING_CHOICE: snprintf(out, size, "%s", manifest->pool + setting->choice_value[setting->initial]); break;
    case BUDDY_PLUGIN_SETTING_NUMBER: snprintf(out, size, "%ld", (long)setting->initial); break;
    default: snprintf(out, size, "%s", manifest->pool + setting->text); break;
    }
}

bool buddy_plugin_setting_valid(const buddy_plugin_manifest_t *manifest, const buddy_plugin_setting_t *setting, const char *value, size_t length)
{
    if (!value || memchr(value, 0, length)) return false;
    switch (setting->type) {
    case BUDDY_PLUGIN_SETTING_SWITCH: return length == 1 && (value[0] == '0' || value[0] == '1');
    case BUDDY_PLUGIN_SETTING_CHOICE:
        for (unsigned i = 0; i < setting->choice_count; ++i) {
            const char *choice = manifest->pool + setting->choice_value[i];
            if (strlen(choice) == length && !memcmp(choice, value, length)) return true;
        }
        return false;
    case BUDDY_PLUGIN_SETTING_NUMBER: {
        if (length < 1 || length > 11) return false;
        int64_t number = 0;
        size_t i = value[0] == '-' ? 1 : 0;
        if (i == length) return false;
        for (; i < length; ++i) {
            if (value[i] < '0' || value[i] > '9') return false;
            number = number * 10 + (value[i] - '0');
        }
        if (value[0] == '-') number = -number;
        return number >= setting->min && number <= setting->max;
    }
    default:
        if (length > setting->max_length) return false;
        for (size_t i = 0; i < length; ++i) if ((unsigned char)value[i] < 0x20 || value[i] == 0x7f) return false;
        return true;
    }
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
