#pragma once
/* Plugins in the simulator (sim_plugins.c). */
#include <stdbool.h>

/* Installs the example plugin `id` (plugins/examples/<dir>, by its manifest id) in `slot`, trusted
 * or waiting for its Trust tap. */
bool sim_plugin_install(unsigned slot, const char *id, bool trusted);
/* The next start reports `slot` as running when the display crashed. */
void sim_plugin_crashed(int slot);
/* The body every cp_http_get gets back with status 200, unless a route says otherwise (default:
 * a GitHub zen line). */
void sim_plugin_http_reply(const char *body);
/* Requests whose URL starts with `url_prefix` (the longest match wins) get `status` and `body`:
 * an HTTP status, or a negative CP_HTTP_* failure such as CP_HTTP_FAILED (no connection, a TLS
 * failure or a timeout), which arrives with no body. The same prefix again replaces its reply;
 * NULL clears every route. Up to 16. The body is not copied: keep it alive. */
void sim_plugin_http_route(const char *url_prefix, int status, const char *body);
/* Wi-Fi off: cp_wifi_connected() is false and every request fails with CP_HTTP_OFFLINE. */
void sim_plugin_wifi(bool on);
