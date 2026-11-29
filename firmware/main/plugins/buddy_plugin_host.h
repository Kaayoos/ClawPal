#pragma once
/* Native plugins on the display (docs/PLUGINS.md).
 *
 * Six slots, each one more entry in the app list (ids 26 to 31, keys "p_<id>"). An empty slot's
 * entry is never offered, so it adds nothing to the Apps menu or Home. A plugin loads when the
 * user first opens it, after a Trust tap on the display for an unverified one, and stays loaded
 * until it is removed, replaced or the display restarts.
 *
 * buddy_plugin_host.c is the part the simulator shares; buddy_plugin_esp.c keeps the slots in the
 * storage partition, loads ELFs and fetches over HTTP; tests/simulator/sim_plugins.c stands in
 * for it on the PC. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "buddy_plugin_pkg.h"

#define BUDDY_PLUGIN_SLOTS    6u
#define BUDDY_PLUGIN_FIRST_ID 26u

struct buddy_app_def;
/* The app entry for slot `slot` (buddy_apps.c lists them after the built-in apps). */
const struct buddy_app_def *buddy_plugin_app(unsigned slot);

/* Before the UI exists: read the slots and turn off a plugin that was running when the display
 * last crashed. */
void buddy_plugins_init(void);
/* With the UI lock held, once the start screen is gone: say which plugin was turned off. */
void buddy_plugins_started(void);

/* ---- From the network (any task; each takes the UI lock itself when it needs it) ---- */
/* JSON for GET /plugins into `out`; false when it does not fit. */
bool buddy_plugins_describe(char *out, size_t size);
/* One chunk of an upload (POST /plugin). On the last chunk the package is checked and
 * installed; `result` then gets the JSON answer. */
buddy_plugin_error_t buddy_plugins_upload(uint32_t offset, const uint8_t *data, uint32_t length, uint32_t total,
                                          char *result, size_t result_size);
/* Slots there are, slots filled and the bytes their packages take (the firmware info's report). */
void buddy_plugins_usage(unsigned *slots, unsigned *used, uint32_t *bytes);
/* POST /plugin-settings: new values for a plugin's settings, a JSON object of `length` bytes.
 * `found` says whether the plugin is installed. */
buddy_plugin_error_t buddy_plugins_set_settings(const char *id, const char *values, size_t length, bool *found);
/* POST /plugin-remove and /plugin-open: by plugin id. */
bool buddy_plugins_remove_id(const char *id);
bool buddy_plugins_open_id(const char *id);

/* ---- The shell ---- */
bool buddy_plugins_developer(void);
