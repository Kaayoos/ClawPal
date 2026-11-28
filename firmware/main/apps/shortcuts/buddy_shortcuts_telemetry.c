/* The shortcuts app's part of pc.stats (docs/PROTOCOL.md). The display calls it through
 * network/buddy_telemetry_sections.c, with NULL when the PC left the section out. */
#include "buddy_telemetry_parse.h"

#include <string.h>

bool buddy_shortcuts_telemetry(const cJSON *value, buddy_stats_t *stats)
{
    buddy_shortcuts_state_t *shortcuts = &stats->shortcuts;
    memset(shortcuts, 0, sizeof(*shortcuts));
    if (!value || cJSON_IsNull(value)) return true;
    shortcuts->present = true;
    return cJSON_IsObject(value) && cJSON_IsNumber(cJSON_GetObjectItemCaseSensitive(value, "rev")) &&
        buddy_json_uint32(value, "rev", BUDDY_SHORTCUT_MAX_REV, &shortcuts->rev) && shortcuts->rev > 0 &&
        buddy_json_uint32(value, "on", (1U << BUDDY_SHORTCUT_SLOTS) - 1, &shortcuts->on);
}
