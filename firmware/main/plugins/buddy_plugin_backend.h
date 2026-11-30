#pragma once
/* What buddy_plugin_host.c needs from the platform: buddy_plugin_esp.c on the display,
 * tests/simulator/sim_plugins.c in the simulator. Slot numbers are 0 to bp_slot_count() - 1. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "buddy_plugin_pkg.h"

unsigned bp_slot_count(void);
/* The slot's manifest and its package's length, or false when it is empty. A slot whose package
 * fails its checks reads as filled with `error` set, so the user can see and remove it. */
bool bp_slot_read(unsigned slot, buddy_plugin_manifest_t *manifest, uint32_t *package_size, bool *verified, buddy_plugin_error_t *error);
/* Erases the slot and everything kept for it (trust, the off switch, the plugin's storage). */
void bp_slot_erase(unsigned slot);

/* Persistent state. Trust is pinned to the ELF's SHA-256. */
bool bp_trusted(unsigned slot, const uint8_t sha256[32]);
void bp_set_trusted(unsigned slot, const uint8_t sha256[32], bool trusted);
bool bp_off(unsigned slot);
void bp_set_off(unsigned slot, bool off);
bool bp_developer(void);
void bp_set_developer(bool on);

/* Crash recovery: the slot that was loading or running when the board last reset by a crash or
 * a watchdog, or -1. Read once at start. `bp_running` marks (or with -1 clears) the slot that
 * is loaded now; only a reset while it is marked counts. */
int bp_crashed_slot(uint8_t sha256[32]);
void bp_running(int slot, const uint8_t sha256[32]);

/* Loads the slot's ELF (checking it against the manifest's hash again) and calls its entry,
 * which registers the app through cp_register. Returns false with `missing` naming a function
 * the firmware does not export, or empty for any other failure. */
bool bp_load(unsigned slot, const buddy_plugin_manifest_t *manifest, void **handle, uintptr_t *code_start, uintptr_t *code_end,
             char *missing, size_t missing_size);
void bp_unload(void *handle);

/* The plugin's small storage. */
int bp_store_get(unsigned slot, const char *key, void *buffer, size_t size);
bool bp_store_set(unsigned slot, const char *key, const void *value, size_t length);
bool bp_store_erase(unsigned slot, const char *key);

/* Whether the display's Wi-Fi is up (cp_wifi_connected); the simulator can turn it off. */
bool bp_network_up(void);

/* Starts a GET; the platform later calls buddy_plugin_http_done with the UI lock held. */
int bp_http_get(unsigned slot, uint32_t generation, const char *url, size_t max_bytes);
void buddy_plugin_http_done(unsigned slot, uint32_t generation, int status, const char *body, size_t length);

/* Upload storage (display only; the simulator installs nothing over the network). */
bool bp_slot_begin(unsigned slot);
bool bp_slot_write(unsigned slot, uint32_t offset, const void *data, size_t length);
bool bp_slot_read_raw(unsigned slot, uint32_t offset, void *data, size_t length);
/* Checks the written package (hash, signature) and commits it: the slot reads as filled after. */
buddy_plugin_error_t bp_slot_commit(unsigned slot, uint32_t total, buddy_plugin_manifest_t *manifest, bool *verified);
