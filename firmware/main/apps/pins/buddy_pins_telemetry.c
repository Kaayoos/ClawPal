/* The pins app's part of pc.stats (docs/PROTOCOL.md). The display calls it through
 * network/buddy_telemetry_sections.c, with NULL when the PC left the section out. */
#include "buddy_telemetry_parse.h"

#include <string.h>

/* Pins: what the user pinned on the PC, in their order. Names only; each picture comes over POST /pin. */
bool buddy_pins_telemetry(const cJSON *value, buddy_stats_t *stats)
{
    buddy_pins_t *pins = &stats->pins;
    memset(pins, 0, sizeof(*pins));
    if (!value || cJSON_IsNull(value)) return true;
    pins->present = true;
    const cJSON *list = cJSON_GetObjectItemCaseSensitive(value, "items");
    if (!cJSON_IsObject(value) || !cJSON_IsArray(list) || cJSON_GetArraySize(list) > BUDDY_PINS ||
        !buddy_json_text(value, "hotkey", pins->hotkey, sizeof(pins->hotkey))) return false;
    uint32_t seen[8] = {0};
    const cJSON *item;
    cJSON_ArrayForEach(item, list) {
        buddy_pin_t *p = &pins->items[pins->count];
        uint32_t id;
        if (!cJSON_IsObject(item) || !cJSON_IsNumber(cJSON_GetObjectItemCaseSensitive(item, "id")) ||
            !buddy_json_uint32(item, "id", 255, &id) || id == 0 || (seen[id / 32] & (1U << (id % 32))) ||
            !buddy_json_text(item, "name", p->name, sizeof(p->name)) || !p->name[0]) return false;
        seen[id / 32] |= 1U << (id % 32);
        p->id = (uint8_t)id;
        ++pins->count;
    }
    return true;
}
