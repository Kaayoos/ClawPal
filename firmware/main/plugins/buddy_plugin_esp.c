/* The display's side of plugins (buddy_plugin_backend.h): slots in the `storage` partition, trust
 * and switches in NVS, crash recovery through RTC memory, ELF loading and HTTP.
 *
 * Slot n is 256 KiB at n * 256 KiB of the partition. Its first sector holds a slot_header_t,
 * written last when an upload checks out; the package follows from the second sector. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include "board.h"
#include "buddy_app.h"
#include "buddy_plugin_backend.h"
#include "buddy_plugin_host.h"
#include "cJSON.h"
#include "clawpal_plugin.h"
#include "esp_attr.h"
#include "esp_crt_bundle.h"
#include "esp_elf.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mbedtls/sha256.h"
#include "nvs.h"
#include "private/elf_symbol.h"

static const char *TAG = "plugins";

/* ---- The exports (plugins/sdk/clawpal_exports.h) ---- */
lv_timer_t *buddy_plugin_timer_create(lv_timer_cb_t callback, uint32_t period, void *user);
void buddy_plugin_timer_del(lv_timer_t *timer);
lv_anim_t *buddy_plugin_anim_start(const lv_anim_t *anim);
/* The compiler's helpers have no header; only their addresses are taken. */
#define HELPERS(X) X(__divdi3) X(__udivdi3) X(__moddi3) X(__umoddi3) X(__ashldi3) X(__ashrdi3) X(__lshrdi3) X(__muldi3) \
    X(__divsf3) X(__adddf3) X(__subdf3) X(__muldf3) X(__divdf3) X(__floatsidf) X(__floatunsidf) X(__floatdidf) X(__fixdfsi) \
    X(__fixunsdfsi) X(__fixdfdi) X(__extendsfdf2) X(__truncdfsf2) X(__eqdf2) X(__nedf2) X(__ltdf2) X(__ledf2) X(__gtdf2) \
    X(__gedf2) X(__floatdisf) X(__fixsfdi) X(__floatundisf) X(__floatundidf) X(__fixunsdfdi) X(__unorddf2) X(__negdf2)     X(__fixunssfdi) X(__popcountsi2)
#define DECLARE_HELPER(name) extern void name(void);
HELPERS(DECLARE_HELPER)

typedef struct { const char *name; const void *address; } export_t;
#define CP_EXPORT(name, minor) {#name, (const void *)&name},
#define CP_EXPORT_AS(name, target, minor) {#name, (const void *)&target},
static const export_t exports[] = {
#include "clawpal_exports.h"
};
#undef CP_EXPORT
#undef CP_EXPORT_AS

static char *s_missing;
static size_t s_missing_size;

static uintptr_t resolve(const char *name)
{
    for (size_t i = 0; i < sizeof(exports) / sizeof(exports[0]); ++i)
        if (!strcmp(exports[i].name, name)) return (uintptr_t)exports[i].address;
    if (s_missing && !s_missing[0]) snprintf(s_missing, s_missing_size, "%s", name);
    return 0;
}

/* ---- Slots ---- */
#define SLOT_MAGIC "CPSLOT01"
typedef struct {
    char magic[8];
    uint32_t total;      /* the package's length */
    uint32_t verified;   /* 1: its signature checked out against a catalog key at install */
    uint32_t check;      /* total ^ verified ^ 0x5a5aa5a5 */
} slot_header_t;

static const esp_partition_t *s_partition;
static unsigned s_slots;
static uint32_t s_erased_until[BUDDY_PLUGIN_SLOTS];

static const esp_partition_t *partition(void)
{
    if (!s_partition) {
        s_partition = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "storage");
        s_slots = s_partition ? s_partition->size / BUDDY_PLUGIN_SLOT_SIZE : 0;
        if (s_slots > BUDDY_PLUGIN_SLOTS) s_slots = BUDDY_PLUGIN_SLOTS;
        if (s_partition) ESP_LOGI(TAG, "storage at 0x%lx, %lu bytes: %u slots", (unsigned long)s_partition->address,
                                  (unsigned long)s_partition->size, s_slots);
    }
    return s_partition;
}

unsigned bp_slot_count(void) { partition(); return s_slots; }
static uint32_t slot_base(unsigned slot) { return slot * BUDDY_PLUGIN_SLOT_SIZE; }

bool bp_slot_read_raw(unsigned slot, uint32_t offset, void *data, size_t length)
{
    if (slot >= bp_slot_count() || offset > BUDDY_PLUGIN_PACKAGE_MAX || length > BUDDY_PLUGIN_PACKAGE_MAX - offset) return false;
    return esp_partition_read(partition(), slot_base(slot) + BUDDY_PLUGIN_SLOT_HEADER + offset, data, length) == ESP_OK;
}

static bool header(unsigned slot, slot_header_t *h)
{
    if (slot >= bp_slot_count() || esp_partition_read(partition(), slot_base(slot), h, sizeof(*h)) != ESP_OK) return false;
    return !memcmp(h->magic, SLOT_MAGIC, 8) && h->total <= BUDDY_PLUGIN_PACKAGE_MAX && h->verified <= 1 &&
           h->check == (h->total ^ h->verified ^ 0x5a5aa5a5u);
}

/* Reads and checks a package's header and manifest from flash. */
static buddy_plugin_error_t read_manifest(unsigned slot, uint32_t total, buddy_plugin_layout_t *layout, buddy_plugin_manifest_t *m,
                                          char **json_out)
{
    uint8_t head[BUDDY_PLUGIN_HEADER_SIZE];
    if (!bp_slot_read_raw(slot, 0, head, sizeof(head))) return BUDDY_PLUGIN_ERR_STORAGE;
    buddy_plugin_error_t error = buddy_plugin_layout(head, sizeof(head), total, layout);
    if (error != BUDDY_PLUGIN_OK) return error;
    char *json = heap_caps_malloc(layout->manifest_length, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!json) return BUDDY_PLUGIN_ERR_STORAGE;
    if (!bp_slot_read_raw(slot, BUDDY_PLUGIN_HEADER_SIZE, json, layout->manifest_length)) { free(json); return BUDDY_PLUGIN_ERR_STORAGE; }
    error = buddy_plugin_manifest_parse(json, layout->manifest_length, layout->elf_length, m);
    if (json_out && error == BUDDY_PLUGIN_OK) *json_out = json;
    else free(json);
    return error;
}

bool bp_slot_read(unsigned slot, buddy_plugin_manifest_t *manifest, uint32_t *package_size, bool *verified, buddy_plugin_error_t *error)
{
    slot_header_t h;
    if (!header(slot, &h)) return false;
    *package_size = h.total;
    buddy_plugin_layout_t layout;
    *error = read_manifest(slot, h.total, &layout, manifest, NULL);
    /* A slot we cannot even name is erased: nothing could show it to the user. */
    if (*error == BUDDY_PLUGIN_ERR_STORAGE || *error == BUDDY_PLUGIN_ERR_HEADER || *error == BUDDY_PLUGIN_ERR_MANIFEST ||
        *error == BUDDY_PLUGIN_ERR_TOO_LARGE) {
        ESP_LOGE(TAG, "slot %u holds no readable package (%s); erasing it", slot, buddy_plugin_error_name(*error));
        bp_slot_erase(slot);
        return false;
    }
    if (*error == BUDDY_PLUGIN_OK) *error = buddy_plugin_api_check(manifest, CLAWPAL_API_MAJOR, CLAWPAL_API_MINOR);
    *verified = h.verified == 1;
    return true;
}

bool bp_slot_begin(unsigned slot)
{
    if (slot >= bp_slot_count()) return false;
    s_erased_until[slot] = BUDDY_PLUGIN_SLOT_HEADER;
    /* The header goes first, so a half-written slot never reads as filled. */
    return esp_partition_erase_range(partition(), slot_base(slot), BUDDY_PLUGIN_SLOT_HEADER) == ESP_OK;
}

bool bp_slot_write(unsigned slot, uint32_t offset, const void *data, size_t length)
{
    if (slot >= bp_slot_count() || offset > BUDDY_PLUGIN_PACKAGE_MAX || length > BUDDY_PLUGIN_PACKAGE_MAX - offset) return false;
    uint32_t end = BUDDY_PLUGIN_SLOT_HEADER + offset + (uint32_t)length;
    if (end > s_erased_until[slot]) {
        uint32_t to = (end + 0xfffu) & ~0xfffu;
        if (esp_partition_erase_range(partition(), slot_base(slot) + s_erased_until[slot], to - s_erased_until[slot]) != ESP_OK) return false;
        s_erased_until[slot] = to;
    }
    return esp_partition_write(partition(), slot_base(slot) + BUDDY_PLUGIN_SLOT_HEADER + offset, data, length) == ESP_OK;
}

/* SHA-256 of `length` bytes of the slot's package from `offset`, read from flash. */
static bool hash_range(unsigned slot, uint32_t offset, uint32_t length, uint8_t out[32])
{
    uint8_t *buffer = malloc(2048);
    if (!buffer) return false;
    mbedtls_sha256_context sha;
    mbedtls_sha256_init(&sha);
    bool ok = mbedtls_sha256_starts(&sha, 0) == 0;
    for (uint32_t done = 0; ok && done < length;) {
        uint32_t n = length - done > 2048 ? 2048 : length - done;
        ok = bp_slot_read_raw(slot, offset + done, buffer, n) && mbedtls_sha256_update(&sha, buffer, n) == 0;
        done += n;
    }
    ok = ok && mbedtls_sha256_finish(&sha, out) == 0;
    mbedtls_sha256_free(&sha);
    free(buffer);
    return ok;
}

/* The catalog's public keys (docs/PLUGINS.md): uncompressed P-256 points, 04 || X || Y. A plugin
 * signed by one of them is verified and needs no Trust tap. Add a key here to rotate; keep the old
 * one until every catalog plugin is re-signed. The host tests use their own test key. */
static const uint8_t catalog_keys[][65] = {
    /* clawpal-plugin-catalog, created 2026-11-30 */
    {
     0x04, 0x39, 0x63, 0xaa, 0x33, 0x47, 0x03, 0x0b, 0x5d, 0x8f, 0x62, 0x75, 0x01,
     0xca, 0x7e, 0x31, 0x85, 0x3e, 0x7b, 0xcf, 0xd2, 0xee, 0x67, 0x7f, 0xd2, 0x21,
     0xba, 0x84, 0xd6, 0x12, 0x89, 0x0b, 0x3c, 0x22, 0x5b, 0x31, 0xd6, 0xa6, 0xa5,
     0x82, 0xd4, 0x7f, 0x1a, 0x34, 0x50, 0x2f, 0x44, 0x4a, 0x51, 0x02, 0x73, 0x0c,
     0xcc, 0x02, 0xb4, 0x69, 0x18, 0xbd, 0x5a, 0xca, 0xb2, 0x6e, 0x43, 0x74, 0xf6},
};
static const unsigned catalog_key_count = sizeof(catalog_keys) / sizeof(catalog_keys[0]);

buddy_plugin_error_t bp_slot_commit(unsigned slot, uint32_t total, buddy_plugin_manifest_t *manifest, bool *verified)
{
    buddy_plugin_layout_t layout;
    char *json = NULL;
    buddy_plugin_error_t error = read_manifest(slot, total, &layout, manifest, &json);
    if (error == BUDDY_PLUGIN_OK) error = buddy_plugin_api_check(manifest, CLAWPAL_API_MAJOR, CLAWPAL_API_MINOR);
    uint8_t sha[32];
    if (error == BUDDY_PLUGIN_OK && !hash_range(slot, buddy_plugin_elf_offset(&layout), layout.elf_length, sha)) error = BUDDY_PLUGIN_ERR_STORAGE;
    if (error == BUDDY_PLUGIN_OK) error = buddy_plugin_hash_check(manifest, sha);
    *verified = false;
    if (error == BUDDY_PLUGIN_OK && layout.signature_length == BUDDY_PLUGIN_SIGNATURE) {
        uint8_t signature[BUDDY_PLUGIN_SIGNATURE];
        if (!bp_slot_read_raw(slot, buddy_plugin_signature_offset(&layout), signature, sizeof(signature))) error = BUDDY_PLUGIN_ERR_STORAGE;
        /* A signature by a key this firmware doesn't know (a newer catalog key) installs it as unverified. */
        else *verified = buddy_plugin_signature_valid((const uint8_t *)json, layout.manifest_length, signature, catalog_keys, catalog_key_count);
    }
    free(json);
    if (error != BUDDY_PLUGIN_OK) return error;
    slot_header_t h = {.total = total, .verified = *verified ? 1 : 0};
    memcpy(h.magic, SLOT_MAGIC, 8);
    h.check = h.total ^ h.verified ^ 0x5a5aa5a5u;
    if (esp_partition_write(partition(), slot_base(slot), &h, sizeof(h)) != ESP_OK) return BUDDY_PLUGIN_ERR_STORAGE;
    return BUDDY_PLUGIN_OK;
}

/* ---- NVS: trust, the off switch, developer mode and each plugin's own values ---- */
static bool nvs(nvs_handle_t *handle, bool write)
{
    return nvs_open("plugins", write ? NVS_READWRITE : NVS_READONLY, handle) == ESP_OK;
}

static void key(char *out, char kind, unsigned slot) { out[0] = kind; out[1] = (char)('0' + slot); out[2] = 0; }

bool bp_trusted(unsigned slot, const uint8_t sha256[32])
{
    nvs_handle_t h;
    if (!nvs(&h, false)) return false;
    char k[3]; key(k, 't', slot);
    uint8_t pinned[32];
    size_t size = sizeof(pinned);
    bool ok = nvs_get_blob(h, k, pinned, &size) == ESP_OK && size == 32 && !memcmp(pinned, sha256, 32);
    nvs_close(h);
    return ok;
}

void bp_set_trusted(unsigned slot, const uint8_t sha256[32], bool trusted)
{
    nvs_handle_t h;
    if (!nvs(&h, true)) return;
    char k[3]; key(k, 't', slot);
    if (trusted) nvs_set_blob(h, k, sha256, 32); else nvs_erase_key(h, k);
    nvs_commit(h);
    nvs_close(h);
}

static uint8_t get_u8(const char *k)
{
    nvs_handle_t h;
    uint8_t value = 0;
    if (nvs(&h, false)) { nvs_get_u8(h, k, &value); nvs_close(h); }
    return value;
}

static void set_u8(const char *k, uint8_t value)
{
    nvs_handle_t h;
    if (!nvs(&h, true)) return;
    if (value) nvs_set_u8(h, k, value); else nvs_erase_key(h, k);
    nvs_commit(h);
    nvs_close(h);
}

bool bp_off(unsigned slot) { char k[3]; key(k, 'o', slot); return get_u8(k) != 0; }
void bp_set_off(unsigned slot, bool off) { char k[3]; key(k, 'o', slot); set_u8(k, off); }
bool bp_developer(void) { return get_u8("dev") != 0; }
void bp_set_developer(bool on) { set_u8("dev", on); }

static void store_namespace(char *out, unsigned slot) { snprintf(out, 8, "pl%u", slot); }

static bool store_key_valid(const char *k)
{
    size_t n = k ? strlen(k) : 0;
    if (n < 1 || n > 15) return false;
    for (size_t i = 0; i < n; ++i)
        if (!((k[i] >= 'a' && k[i] <= 'z') || (k[i] >= 'A' && k[i] <= 'Z') || (k[i] >= '0' && k[i] <= '9') || k[i] == '_')) return false;
    return true;
}

int bp_store_get(unsigned slot, const char *k, void *buffer, size_t size)
{
    char ns[8]; store_namespace(ns, slot);
    nvs_handle_t h;
    if (!store_key_valid(k) || nvs_open(ns, NVS_READONLY, &h) != ESP_OK) return -1;
    size_t length = 0;
    int result = -1;
    if (nvs_get_blob(h, k, NULL, &length) == ESP_OK) {
        if (length <= size && nvs_get_blob(h, k, buffer, &length) == ESP_OK) result = (int)length;
        else if (length > size) result = (int)length; /* too small: the caller sees the length it needs */
    }
    nvs_close(h);
    return result;
}

bool bp_store_set(unsigned slot, const char *k, const void *value, size_t length)
{
    char ns[8]; store_namespace(ns, slot);
    nvs_handle_t h;
    if (!store_key_valid(k) || length > 256 || nvs_open(ns, NVS_READWRITE, &h) != ESP_OK) return false;
    /* At most 8 values each: the settings share this small NVS partition. */
    size_t existing = 0;
    bool present = nvs_get_blob(h, k, NULL, &existing) == ESP_OK;
    unsigned count = 0;
    nvs_iterator_t it = NULL;
    for (esp_err_t e = nvs_entry_find(NVS_DEFAULT_PART_NAME, ns, NVS_TYPE_ANY, &it); e == ESP_OK; e = nvs_entry_next(&it)) ++count;
    nvs_release_iterator(it);
    bool ok = (present || count < 8) && nvs_set_blob(h, k, value, length) == ESP_OK && nvs_commit(h) == ESP_OK;
    nvs_close(h);
    return ok;
}

bool bp_store_erase(unsigned slot, const char *k)
{
    char ns[8]; store_namespace(ns, slot);
    nvs_handle_t h;
    if (!store_key_valid(k) || nvs_open(ns, NVS_READWRITE, &h) != ESP_OK) return false;
    bool ok = nvs_erase_key(h, k) == ESP_OK && nvs_commit(h) == ESP_OK;
    nvs_close(h);
    return ok;
}

void bp_slot_erase(unsigned slot)
{
    if (slot >= bp_slot_count()) return;
    esp_partition_erase_range(partition(), slot_base(slot), BUDDY_PLUGIN_SLOT_HEADER);
    s_erased_until[slot] = 0;
    bp_set_trusted(slot, (const uint8_t[32]){0}, false);
    bp_set_off(slot, false);
    char ns[8]; store_namespace(ns, slot);
    nvs_handle_t h;
    if (nvs_open(ns, NVS_READWRITE, &h) == ESP_OK) { nvs_erase_all(h); nvs_commit(h); nvs_close(h); }
}

/* ---- Crash recovery ---- */
#define RUNNING_MAGIC 0x43504c47u /* "CPLG" */
typedef struct {
    uint32_t magic;
    int32_t slot;
    uint32_t hung;
    uint8_t sha256[32];
    uint32_t check;
} running_t;
/* Kept through panics, watchdog and software resets; lost when power goes. */
static RTC_NOINIT_ATTR running_t s_running;
static volatile int64_t s_alive_us;
static esp_timer_handle_t s_watch;

static uint32_t running_check(const running_t *r) { return r->magic ^ (uint32_t)r->slot ^ r->hung ^ ((const uint32_t *)r->sha256)[0] ^ 0x1b873593u; }

static void mark(int slot, const uint8_t *sha, uint32_t hung)
{
    running_t r = {.magic = slot >= 0 ? RUNNING_MAGIC : 0, .slot = slot, .hung = hung};
    if (sha) memcpy(r.sha256, sha, 32);
    r.check = running_check(&r);
    s_running = r;
}

/* A plugin that stops LVGL for 15 seconds is treated like one that crashed: LVGL's own timer
 * below stops beating, and this esp_timer (another task) restarts the display. */
static void watch(void *arg)
{
    (void)arg;
    if (s_running.magic != RUNNING_MAGIC || s_running.check != running_check(&s_running)) return;
    if (esp_timer_get_time() - s_alive_us > 15000000) {
        ESP_LOGE(TAG, "the UI has been stuck for 15 s with slot %ld loaded; restarting", (long)s_running.slot);
        mark(s_running.slot, s_running.sha256, 1);
        esp_restart();
    }
}

static void heartbeat(lv_timer_t *timer) { (void)timer; s_alive_us = esp_timer_get_time(); }

int bp_crashed_slot(uint8_t sha256[32])
{
    running_t r = s_running;
    mark(-1, NULL, 0);
    esp_reset_reason_t reason = esp_reset_reason();
    bool crash = reason == ESP_RST_PANIC || reason == ESP_RST_INT_WDT || reason == ESP_RST_TASK_WDT || reason == ESP_RST_WDT;
    if (r.magic != RUNNING_MAGIC || r.check != running_check(&r) || r.slot < 0 || r.slot >= BUDDY_PLUGIN_SLOTS) return -1;
    if (!crash && !(reason == ESP_RST_SW && r.hung)) return -1;
    memcpy(sha256, r.sha256, 32);
    return r.slot;
}

void bp_running(int slot, const uint8_t sha256[32])
{
    if (!s_watch) {
        const esp_timer_create_args_t args = {.callback = watch, .name = "plugin_watch"};
        if (esp_timer_create(&args, &s_watch) == ESP_OK) esp_timer_start_periodic(s_watch, 1000000);
        lv_timer_create(heartbeat, 500, NULL);
    }
    s_alive_us = esp_timer_get_time();
    mark(slot, sha256, 0);
}

/* ---- Loading ---- */
typedef struct { unsigned slot; uint32_t offset, length; } elf_source_ctx_t;
static size_t source_size(void *ctx) { return ((elf_source_ctx_t *)ctx)->length; }
static int source_read(void *ctx, size_t offset, void *buffer, size_t length)
{
    elf_source_ctx_t *c = ctx;
    if (offset > c->length || length > c->length - offset) return -1;
    return bp_slot_read_raw(c->slot, c->offset + (uint32_t)offset, buffer, length) ? 0 : -1;
}

bool bp_load(unsigned slot, const buddy_plugin_manifest_t *manifest, void **handle, uintptr_t *code_start, uintptr_t *code_end,
             char *missing, size_t missing_size)
{
    *handle = NULL;
    missing[0] = 0;
    slot_header_t h;
    buddy_plugin_layout_t layout;
    uint8_t head[BUDDY_PLUGIN_HEADER_SIZE], sha[32];
    if (!header(slot, &h) || !bp_slot_read_raw(slot, 0, head, sizeof(head)) ||
        buddy_plugin_layout(head, sizeof(head), h.total, &layout) != BUDDY_PLUGIN_OK || layout.elf_length != manifest->elf_size) return false;
    /* Trust is pinned to this hash: check the bytes about to run, not the ones installed. */
    if (!hash_range(slot, buddy_plugin_elf_offset(&layout), layout.elf_length, sha) || buddy_plugin_hash_check(manifest, sha) != BUDDY_PLUGIN_OK) {
        ESP_LOGE(TAG, "slot %u's ELF no longer matches its manifest", slot);
        return false;
    }
    esp_elf_t *elf = heap_caps_calloc(1, sizeof(*elf), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!elf) return false;
    elf_source_ctx_t ctx = {.slot = slot, .offset = buddy_plugin_elf_offset(&layout), .length = layout.elf_length};
    const elf_source_t source = {.size = source_size, .read = source_read, .ctx = &ctx};
    s_missing = missing;
    s_missing_size = missing_size;
    elf_set_symbol_resolver(resolve);
    int64_t started = esp_timer_get_time();
    int result = esp_elf_init(elf);
    if (result == 0) result = esp_elf_relocate_source(elf, &source);
    s_missing = NULL;
    if (result != 0) {
        ESP_LOGE(TAG, "relocating slot %u failed (%d)", slot, result);
        esp_elf_deinit(elf);
        free(elf);
        return false;
    }
    *code_start = esp_elf_runtime_base(elf);
    *code_end = *code_start + elf->sec[ELF_SEC_TEXT].size;
    ESP_LOGI(TAG, "slot %u relocated in %lld ms: code %u bytes at 0x%08lx", slot, (esp_timer_get_time() - started) / 1000,
             (unsigned)elf->sec[ELF_SEC_TEXT].size, (unsigned long)*code_start);
    *handle = elf;
    /* The entry registers the app (cp_register); the host checks that it did. */
    esp_elf_request(elf, 0, 0, NULL);
    return true;
}

void bp_unload(void *handle)
{
    if (!handle) return;
    esp_elf_deinit(handle);
    free(handle);
}

/* ---- HTTP: one request at a time, on its own task ---- */
typedef struct { unsigned slot; uint32_t generation; size_t max; char url[384]; } http_job_t;
static volatile bool s_http_busy;

static void http_task(void *arg)
{
    http_job_t *job = arg;
    char *body = heap_caps_malloc(job->max + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    int status = CP_HTTP_FAILED;
    size_t length = 0;
    esp_http_client_config_t config = {.url = job->url, .timeout_ms = 10000, .crt_bundle_attach = esp_crt_bundle_attach,
                                       .buffer_size = 1024, .disable_auto_redirect = false, .max_redirection_count = 3};
    esp_http_client_handle_t client = body ? esp_http_client_init(&config) : NULL;
    if (client && esp_http_client_open(client, 0) == ESP_OK) {
        esp_http_client_fetch_headers(client);
        int code = esp_http_client_get_status_code(client);
        bool too_large = false;
        for (;;) {
            int n = esp_http_client_read(client, body + length, (int)(job->max - length));
            if (n < 0) { code = CP_HTTP_FAILED; break; }
            if (n == 0) {
                /* Full buffer: one more byte means the body is longer than allowed. */
                if (length == job->max) { char extra; too_large = esp_http_client_read(client, &extra, 1) > 0; }
                break;
            }
            length += (size_t)n;
        }
        status = too_large ? CP_HTTP_TOO_LARGE : code;
    }
    if (client) { esp_http_client_close(client); esp_http_client_cleanup(client); }
    if (body) body[length] = 0;
    board_lvgl_lock(-1);
    buddy_plugin_http_done(job->slot, job->generation, status, status >= 0 ? body : NULL, status >= 0 ? length : 0);
    board_lvgl_unlock();
    free(body);
    free(job);
    s_http_busy = false;
    vTaskDelete(NULL);
}

bool bp_network_up(void)
{
    buddy_connection_state_t state = buddy_ui_env()->connection;
    return state == BUDDY_WIFI_READY || state == BUDDY_PC_CONNECTED || state == BUDDY_PC_OFFLINE;
}

int bp_http_get(unsigned slot, uint32_t generation, const char *url, size_t max_bytes)
{
    if (s_http_busy) return CP_HTTP_BUSY;
    if (strlen(url) >= sizeof(((http_job_t *)0)->url)) return CP_HTTP_FAILED;
    http_job_t *job = calloc(1, sizeof(*job));
    if (!job) return CP_HTTP_FAILED;
    *job = (http_job_t){.slot = slot, .generation = generation, .max = max_bytes};
    snprintf(job->url, sizeof(job->url), "%s", url);
    s_http_busy = true;
    if (xTaskCreatePinnedToCore(http_task, "plugin_http", 8192, job, 3, NULL, 0) != pdPASS) {
        s_http_busy = false;
        free(job);
        return CP_HTTP_FAILED;
    }
    return 0;
}
