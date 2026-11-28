#pragma once
/* Plugins in the simulator (sim_plugins.c). */
#include <stdbool.h>

/* Installs the example plugin `id` (plugins/examples/<dir>, by its manifest id) in `slot`, trusted
 * or waiting for its Trust tap. */
bool sim_plugin_install(unsigned slot, const char *id, bool trusted);
/* The next start reports `slot` as running when the display crashed. */
void sim_plugin_crashed(int slot);
/* The body every cp_http_get gets back (default: a GitHub zen line). */
void sim_plugin_http_reply(const char *body);
