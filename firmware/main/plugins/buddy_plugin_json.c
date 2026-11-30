/* cp_json_*: small JSON reading for plugins (clawpal_plugin.h, API 1.1). Free of ESP-IDF and of
 * cJSON, so the simulator runs plugins that use it and the build host fuzzes it
 * (tests/firmware_host/test_plugins.c). Each call checks the whole document first, then walks
 * `path` to one value; nothing is allocated. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
/* The display and the simulator check these against the SDK's declarations; the build host's
 * tests have no LVGL, so they get the same prototypes here. */
#if __has_include("lvgl.h")
#include "clawpal_plugin.h"
#else
bool cp_json_number(const char *json, size_t length, const char *path, double *out);
bool cp_json_text(const char *json, size_t length, const char *path, char *out, size_t size);
bool cp_json_bool(const char *json, size_t length, const char *path, bool *out);
int cp_json_count(const char *json, size_t length, const char *path);
#endif

#define DEPTH_MAX 32
#define KEY_MAX   64

typedef struct { const char *at, *end; } span_t;

static const char *ws(const char *p, const char *end)
{
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) ++p;
    return p;
}

static int hex4(const char *p, const char *end)
{
    if (end - p < 4) return -1;
    int v = 0;
    for (int i = 0; i < 4; ++i) {
        char c = p[i];
        int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (d < 0) return -1;
        v = v << 4 | d;
    }
    return v;
}

/* A string starting at its opening quote. Writes its UTF-8 to `out` when given (`size` bytes,
 * terminated); returns just past the closing quote, or NULL when it is not valid. `fits` says
 * whether all of it fitted. */
static const char *string(const char *p, const char *end, char *out, size_t size, bool *fits)
{
    if (p >= end || *p != '"') return NULL;
    size_t n = 0;
    bool room = true;
#define PUT(c) do { if (out) { if (n + 1 < size) out[n] = (char)(c); else room = false; } ++n; } while (0)
    for (++p; p < end; ++p) {
        unsigned char c = (unsigned char)*p;
        if (c == '"') {
            if (out && size) out[n < size ? n : size - 1] = 0;
            if (fits) *fits = room;
            return p + 1;
        }
        if (c < 0x20) return NULL;
        if (c != '\\') { PUT(c); continue; }
        if (++p >= end) return NULL;
        switch (*p) {
        case '"': PUT('"'); break;
        case '\\': PUT('\\'); break;
        case '/': PUT('/'); break;
        case 'b': PUT('\b'); break;
        case 'f': PUT('\f'); break;
        case 'n': PUT('\n'); break;
        case 'r': PUT('\r'); break;
        case 't': PUT('\t'); break;
        case 'u': {
            int u = hex4(p + 1, end);
            if (u < 0) return NULL;
            p += 4;
            uint32_t code = (uint32_t)u;
            if (code >= 0xd800 && code < 0xdc00) {
                /* A surrogate pair: the low half must follow. */
                if (end - p < 7 || p[1] != '\\' || p[2] != 'u') return NULL;
                int low = hex4(p + 3, end);
                if (low < 0xdc00 || low >= 0xe000) return NULL;
                code = 0x10000 + ((code - 0xd800) << 10) + (uint32_t)(low - 0xdc00);
                p += 6;
            } else if (code >= 0xdc00 && code < 0xe000) return NULL;
            /* A NUL would cut the text short; refuse it rather than hand back less. */
            if (code == 0) return NULL;
            if (code < 0x80) PUT(code);
            else if (code < 0x800) { PUT(0xc0 | code >> 6); PUT(0x80 | (code & 0x3f)); }
            else if (code < 0x10000) { PUT(0xe0 | code >> 12); PUT(0x80 | (code >> 6 & 0x3f)); PUT(0x80 | (code & 0x3f)); }
            else { PUT(0xf0 | code >> 18); PUT(0x80 | (code >> 12 & 0x3f)); PUT(0x80 | (code >> 6 & 0x3f)); PUT(0x80 | (code & 0x3f)); }
            break;
        }
        default: return NULL;
        }
    }
#undef PUT
    return NULL;
}

static const char *number(const char *p, const char *end)
{
    if (p < end && *p == '-') ++p;
    if (p >= end) return NULL;
    if (*p == '0') ++p;
    else if (*p >= '1' && *p <= '9') while (p < end && *p >= '0' && *p <= '9') ++p;
    else return NULL;
    if (p < end && *p == '.') {
        ++p;
        if (p >= end || *p < '0' || *p > '9') return NULL;
        while (p < end && *p >= '0' && *p <= '9') ++p;
    }
    if (p < end && (*p == 'e' || *p == 'E')) {
        ++p;
        if (p < end && (*p == '+' || *p == '-')) ++p;
        if (p >= end || *p < '0' || *p > '9') return NULL;
        while (p < end && *p >= '0' && *p <= '9') ++p;
    }
    return p;
}

static const char *literal(const char *p, const char *end, const char *word)
{
    size_t n = strlen(word);
    return (size_t)(end - p) >= n && !memcmp(p, word, n) ? p + n : NULL;
}

/* One value starting at `p` (no leading space); returns just past it, or NULL. */
static const char *value(const char *p, const char *end, int depth)
{
    if (p >= end || depth > DEPTH_MAX) return NULL;
    switch (*p) {
    case '"': return string(p, end, NULL, 0, NULL);
    case 't': return literal(p, end, "true");
    case 'f': return literal(p, end, "false");
    case 'n': return literal(p, end, "null");
    case '{': case '[': {
        const bool object = *p == '{';
        const char close = object ? '}' : ']';
        p = ws(p + 1, end);
        if (p < end && *p == close) return p + 1;
        for (;;) {
            if (object) {
                p = string(p, end, NULL, 0, NULL);
                if (!p) return NULL;
                p = ws(p, end);
                if (p >= end || *p != ':') return NULL;
                p = ws(p + 1, end);
            }
            p = value(p, end, depth + 1);
            if (!p) return NULL;
            p = ws(p, end);
            if (p >= end) return NULL;
            if (*p == close) return p + 1;
            if (*p != ',') return NULL;
            p = ws(p + 1, end);
        }
    }
    default: return number(p, end);
    }
}

/* The value `path` names, or false. The whole document is checked first. */
static bool find(const char *json, size_t length, const char *path, span_t *out)
{
    if (!json || !path) return false;
    const char *end = json + length, *p = ws(json, end);
    const char *after = value(p, end, 0);
    if (!after || ws(after, end) != end) return false;
    while (*path) {
        const char *dot = strchr(path, '.');
        size_t n = dot ? (size_t)(dot - path) : strlen(path);
        if (n == 0 || n >= KEY_MAX) return false;
        bool found = false;
        if (*p == '{') {
            const char *q = ws(p + 1, end);
            while (*q != '}') {
                char key[KEY_MAX];
                bool fits = false;
                q = string(q, end, key, sizeof(key), &fits);
                q = ws(q, end);
                q = ws(q + 1, end); /* the colon: the document is valid */
                if (fits && strlen(key) == n && !memcmp(key, path, n)) { p = q; found = true; break; }
                q = ws(value(q, end, 0), end);
                if (*q == ',') q = ws(q + 1, end);
            }
        } else if (*p == '[') {
            unsigned long index = 0;
            for (size_t i = 0; i < n; ++i) {
                if (path[i] < '0' || path[i] > '9' || index > 100000) return false;
                index = index * 10 + (unsigned long)(path[i] - '0');
            }
            const char *q = ws(p + 1, end);
            for (unsigned long i = 0; *q != ']'; ++i) {
                if (i == index) { p = q; found = true; break; }
                q = ws(value(q, end, 0), end);
                if (*q == ',') q = ws(q + 1, end);
            }
        }
        if (!found) return false;
        path += n + (dot ? 1 : 0);
        if (dot && !*path) return false;
    }
    out->at = p;
    out->end = value(p, end, 0);
    return true;
}

bool cp_json_number(const char *json, size_t length, const char *path, double *out)
{
    span_t v;
    if (!out || !find(json, length, path, &v) || !(*v.at == '-' || (*v.at >= '0' && *v.at <= '9'))) return false;
    char text[48];
    size_t n = (size_t)(v.end - v.at);
    if (n >= sizeof(text)) return false;
    memcpy(text, v.at, n);
    text[n] = 0;
    *out = strtod(text, NULL);
    return true;
}

bool cp_json_text(const char *json, size_t length, const char *path, char *out, size_t size)
{
    span_t v;
    bool fits = false;
    if (!out || !size) return false;
    out[0] = 0;
    if (!find(json, length, path, &v) || *v.at != '"' || !string(v.at, v.end, out, size, &fits) || !fits) {
        out[0] = 0;
        return false;
    }
    return true;
}

bool cp_json_bool(const char *json, size_t length, const char *path, bool *out)
{
    span_t v;
    if (!out || !find(json, length, path, &v) || (*v.at != 't' && *v.at != 'f')) return false;
    *out = *v.at == 't';
    return true;
}

int cp_json_count(const char *json, size_t length, const char *path)
{
    span_t v;
    if (!find(json, length, path, &v) || (*v.at != '{' && *v.at != '[')) return -1;
    const char *end = v.end, *q = ws(v.at + 1, end);
    const char close = *v.at == '{' ? '}' : ']';
    int count = 0;
    while (*q != close) {
        if (*v.at == '{') { q = string(q, end, NULL, 0, NULL); q = ws(ws(q, end) + 1, end); }
        q = ws(value(q, end, 0), end);
        ++count;
        if (*q == ',') q = ws(q + 1, end);
    }
    return count;
}
