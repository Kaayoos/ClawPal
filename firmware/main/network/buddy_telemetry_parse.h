#pragma once

#include <stdbool.h>
#include <stddef.h>
#include "buddy_model.h"
#include "cJSON.h"

/* Longest track position or duration the display accepts, in seconds. */
#define BUDDY_MUSIC_MAX_SECONDS (7U * 24 * 60 * 60)

/* Validates one companion `pc.stats` WebSocket message. `payload` holds `length`
 * bytes followed by a NUL. Kept apart from networking so the build host can
 * test and fuzz it (tests/firmware_host). */
bool buddy_telemetry_parse(const char *payload, size_t length, buddy_stats_t *stats);

/* UTF-8 the display can show: no control characters, surrogates or line separators. */
bool buddy_display_text_valid(const char *value, size_t length);

/* Reading an app's section (apps/<name>/buddy_<name>_telemetry.c). Each returns false for a value
 * it cannot trust; a missing field reads as empty, false or 0 and is not an error. */
/* Text the display can show, shorter than `size`; missing or null reads as "". */
bool buddy_json_text(const cJSON *object, const char *key, char *out, size_t size);
/* A number from `min` to `max`; missing or null reads as NAN ("not reported"). */
bool buddy_json_float(const cJSON *object, const char *key, double min, double max, float *out);
bool buddy_json_bool(const cJSON *object, const char *key, bool *out);
/* A whole number from 0 to `maximum`. */
bool buddy_json_uint32(const cJSON *object, const char *key, uint32_t maximum, uint32_t *out);
/* A string from the fixed list `names`, stored as its index; `required` refuses a missing one. */
bool buddy_json_named(const cJSON *object, const char *key, const char *const *names, unsigned count, bool required, uint8_t *out);

/* Hands every app its section of the frame (network/buddy_telemetry_sections.c). */
bool buddy_telemetry_sections(const cJSON *root, buddy_stats_t *stats);
