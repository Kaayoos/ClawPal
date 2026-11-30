/* The simulator's stand-in for buddy_plugin_esp.c (firmware/main/plugins/buddy_plugin_backend.h).
 *
 * The example plugins in plugins/examples are compiled into the simulator itself: build.py renames
 * each one's entry to sim_plugin_main_<id> and writes its manifest into sim_plugin_table.c. Nothing
 * is installed until a scene calls sim_plugin_install, so every other scene sees empty slots and
 * draws exactly what it drew before plugins existed. */
#include <stdio.h>
#include <string.h>
#include "buddy_app.h"
#include "buddy_plugin_backend.h"
#include "buddy_plugin_host.h"
#include "clawpal_plugin.h"
#include "lvgl.h"
#include "sim_plugins.h"

typedef struct {
    const char *id;
    void (*manifest)(buddy_plugin_manifest_t *m);
    int (*entry)(int argc, char **argv);
} sim_plugin_t;
extern const sim_plugin_t sim_plugin_table[];
extern const unsigned sim_plugin_count;

static struct {
    const sim_plugin_t *installed[BUDDY_PLUGIN_SLOTS];
    bool trusted[BUDDY_PLUGIN_SLOTS], off[BUDDY_PLUGIN_SLOTS], developer;
    int crashed;
    struct { char key[16]; uint8_t value[256]; size_t length; bool used; } store[BUDDY_PLUGIN_SLOTS][8];
    unsigned http_slot;
    uint32_t http_generation;
    size_t http_max;
    char http_url[384];
    const char *http_body;
    struct { char prefix[256]; int status; const char *body; } routes[16];
    unsigned route_count;
    bool wifi_off;
} sim = {.crashed = -1};

void sim_plugin_http_route(const char *url_prefix, int status, const char *body)
{
    if (!url_prefix) { sim.route_count = 0; return; }
    unsigned i = 0;
    while (i < sim.route_count && strcmp(sim.routes[i].prefix, url_prefix)) ++i;
    if (i == sim.route_count) {
        if (sim.route_count == sizeof(sim.routes) / sizeof(sim.routes[0])) return;
        ++sim.route_count;
        snprintf(sim.routes[i].prefix, sizeof(sim.routes[i].prefix), "%s", url_prefix);
    }
    sim.routes[i].status = status;
    sim.routes[i].body = body;
}

void sim_plugin_wifi(bool on) { sim.wifi_off = !on; }

bool sim_plugin_install(unsigned slot, const char *id, bool trusted)
{
    for (unsigned i = 0; slot < BUDDY_PLUGIN_SLOTS && i < sim_plugin_count; ++i)
        if (!strcmp(sim_plugin_table[i].id, id)) {
            sim.installed[slot] = &sim_plugin_table[i];
            sim.trusted[slot] = trusted;
            buddy_plugins_init();
            buddy_ui_refresh_apps();
            return true;
        }
    return false;
}

void sim_plugin_crashed(int slot) { sim.crashed = slot; }
void sim_plugin_http_reply(const char *body) { sim.http_body = body; }

unsigned bp_slot_count(void) { return BUDDY_PLUGIN_SLOTS; }

bool bp_slot_read(unsigned slot, buddy_plugin_manifest_t *manifest, uint32_t *package_size, bool *verified, buddy_plugin_error_t *error)
{
    if (slot >= BUDDY_PLUGIN_SLOTS || !sim.installed[slot]) return false;
    *package_size = 8192;
    memset(manifest, 0, sizeof(*manifest));
    sim.installed[slot]->manifest(manifest);
    snprintf(manifest->key, sizeof(manifest->key), "p_%s", manifest->id);
    *verified = false;
    *error = buddy_plugin_api_check(manifest, CLAWPAL_API_MAJOR, CLAWPAL_API_MINOR);
    return true;
}

void bp_slot_erase(unsigned slot)
{
    if (slot >= BUDDY_PLUGIN_SLOTS) return;
    sim.installed[slot] = NULL;
    sim.trusted[slot] = sim.off[slot] = false;
    memset(sim.store[slot], 0, sizeof(sim.store[slot]));
}

bool bp_trusted(unsigned slot, const uint8_t sha256[32]) { (void)sha256; return slot < BUDDY_PLUGIN_SLOTS && sim.trusted[slot]; }
void bp_set_trusted(unsigned slot, const uint8_t sha256[32], bool trusted) { (void)sha256; if (slot < BUDDY_PLUGIN_SLOTS) sim.trusted[slot] = trusted; }
bool bp_off(unsigned slot) { return slot < BUDDY_PLUGIN_SLOTS && sim.off[slot]; }
void bp_set_off(unsigned slot, bool off) { if (slot < BUDDY_PLUGIN_SLOTS) sim.off[slot] = off; }
bool bp_developer(void) { return sim.developer; }
void bp_set_developer(bool on) { sim.developer = on; }

int bp_crashed_slot(uint8_t sha256[32])
{
    int slot = sim.crashed;
    sim.crashed = -1;
    if (slot >= 0 && sim.installed[slot]) {
        buddy_plugin_manifest_t m;
        memset(&m, 0, sizeof(m));
        sim.installed[slot]->manifest(&m);
        memcpy(sha256, m.sha256, 32);
    }
    return slot;
}
void bp_running(int slot, const uint8_t sha256[32]) { (void)slot; (void)sha256; }

bool bp_load(unsigned slot, const buddy_plugin_manifest_t *manifest, void **handle, uintptr_t *code_start, uintptr_t *code_end,
             char *missing, size_t missing_size)
{
    (void)manifest; (void)missing_size;
    missing[0] = 0;
    if (slot >= BUDDY_PLUGIN_SLOTS || !sim.installed[slot]) return false;
    /* Linked into the simulator: any address can be the plugin's, and only one is loaded. */
    *code_start = 0;
    *code_end = UINTPTR_MAX;
    *handle = (void *)sim.installed[slot];
    sim.installed[slot]->entry(0, NULL);
    return true;
}
void bp_unload(void *handle) { (void)handle; }

int bp_store_get(unsigned slot, const char *key, void *buffer, size_t size)
{
    for (unsigned i = 0; slot < BUDDY_PLUGIN_SLOTS && i < 8; ++i)
        if (sim.store[slot][i].used && !strcmp(sim.store[slot][i].key, key)) {
            if (sim.store[slot][i].length <= size) memcpy(buffer, sim.store[slot][i].value, sim.store[slot][i].length);
            return (int)sim.store[slot][i].length;
        }
    return -1;
}

bool bp_store_set(unsigned slot, const char *key, const void *value, size_t length)
{
    if (slot >= BUDDY_PLUGIN_SLOTS || length > 256 || strlen(key) > 15) return false;
    int free_entry = -1;
    for (int i = 0; i < 8; ++i) {
        if (sim.store[slot][i].used && !strcmp(sim.store[slot][i].key, key)) { free_entry = i; break; }
        if (!sim.store[slot][i].used && free_entry < 0) free_entry = i;
    }
    if (free_entry < 0) return false;
    snprintf(sim.store[slot][free_entry].key, sizeof(sim.store[slot][free_entry].key), "%s", key);
    memcpy(sim.store[slot][free_entry].value, value, length);
    sim.store[slot][free_entry].length = length;
    sim.store[slot][free_entry].used = true;
    return true;
}

bool bp_store_erase(unsigned slot, const char *key)
{
    for (unsigned i = 0; slot < BUDDY_PLUGIN_SLOTS && i < 8; ++i)
        if (sim.store[slot][i].used && !strcmp(sim.store[slot][i].key, key)) { sim.store[slot][i].used = false; return true; }
    return false;
}

bool bp_network_up(void)
{
    if (sim.wifi_off) return false;
    buddy_connection_state_t state = buddy_ui_env()->connection;
    return state == BUDDY_WIFI_READY || state == BUDDY_PC_CONNECTED || state == BUDDY_PC_OFFLINE;
}

/* The reply arrives on the next LVGL timer pass, as a real one would after the request: the
 * longest route that starts the URL, else the default body with 200. A negative status is a
 * CP_HTTP_* failure, as the display reports one; a body longer than max_bytes is too large. */
static void http_reply(lv_timer_t *timer)
{
    lv_timer_del(timer);
    int status = 200;
    const char *body = sim.http_body ? sim.http_body : "Approachable is better than simple.";
    size_t best = 0;
    for (unsigned i = 0; i < sim.route_count; ++i) {
        size_t n = strlen(sim.routes[i].prefix);
        if (n >= best && !strncmp(sim.http_url, sim.routes[i].prefix, n)) { best = n; status = sim.routes[i].status; body = sim.routes[i].body; }
    }
    if (sim.wifi_off) status = CP_HTTP_OFFLINE;
    if (status < 0 || !body) body = "";
    if (status >= 0 && strlen(body) > sim.http_max) { status = CP_HTTP_TOO_LARGE; body = ""; }
    buddy_plugin_http_done(sim.http_slot, sim.http_generation, status, body, strlen(body));
}

int bp_http_get(unsigned slot, uint32_t generation, const char *url, size_t max_bytes)
{
    sim.http_slot = slot;
    sim.http_generation = generation;
    sim.http_max = max_bytes;
    snprintf(sim.http_url, sizeof(sim.http_url), "%s", url);
    lv_timer_create(http_reply, 1, NULL);
    return 0;
}

bool bp_slot_begin(unsigned slot) { (void)slot; return false; }
bool bp_slot_write(unsigned slot, uint32_t offset, const void *data, size_t length) { (void)slot; (void)offset; (void)data; (void)length; return false; }
bool bp_slot_read_raw(unsigned slot, uint32_t offset, void *data, size_t length) { (void)slot; (void)offset; (void)data; (void)length; return false; }
buddy_plugin_error_t bp_slot_commit(unsigned slot, uint32_t total, buddy_plugin_manifest_t *manifest, bool *verified)
{
    (void)slot; (void)total; (void)manifest; (void)verified;
    return BUDDY_PLUGIN_ERR_STORAGE;
}

/* The plugin host takes the UI lock for network requests, which the simulator never makes. */
bool board_lvgl_lock(int timeout_ms) { (void)timeout_ms; return true; }
void board_lvgl_unlock(void) {}
/* Uploads never reach the simulator, so neither does the manifest parser (it needs cJSON). */
buddy_plugin_error_t buddy_plugin_manifest_parse(const char *json, size_t length, uint32_t elf_length, buddy_plugin_manifest_t *out)
{
    (void)json; (void)length; (void)elf_length; (void)out;
    return BUDDY_PLUGIN_ERR_MANIFEST;
}
buddy_plugin_error_t buddy_plugin_values_parse(const buddy_plugin_manifest_t *manifest, const char *json, size_t length, buddy_plugin_values_t *out)
{
    (void)manifest; (void)json; (void)length; (void)out;
    return BUDDY_PLUGIN_ERR_SETTINGS;
}
