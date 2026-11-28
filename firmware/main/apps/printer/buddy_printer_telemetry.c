/* The printer app's part of pc.stats (docs/PROTOCOL.md). The display calls it through
 * network/buddy_telemetry_sections.c, with NULL when the PC left the section out. */
#include "buddy_telemetry_parse.h"

#include <string.h>

/* Printers the PC watches, busiest first. Each names its state from a fixed list; the display
 * never learns where a printer is or how the PC reaches it. */
bool buddy_printer_telemetry(const cJSON *value, buddy_stats_t *stats)
{
    buddy_printers_t *printers = &stats->printers;
    static const char *const states[] = { "offline", "idle", "preparing", "printing", "paused", "finished", "failed" };
    static const char *const reasons[] = { "", "filament", "error", "user" };
    _Static_assert(sizeof(states) / sizeof(states[0]) == BUDDY_PRINT_STATE_COUNT, "a name for every print state");
    _Static_assert(sizeof(reasons) / sizeof(reasons[0]) == BUDDY_PRINT_REASON_COUNT, "a name for every reason");
    memset(printers, 0, sizeof(*printers));
    if (!value || cJSON_IsNull(value)) return true;
    printers->present = true;
    const cJSON *list = cJSON_GetObjectItemCaseSensitive(value, "printers");
    if (!cJSON_IsObject(value) || !cJSON_IsArray(list) || cJSON_GetArraySize(list) > BUDDY_PRINTERS ||
        !buddy_json_bool(value, "alerts", &printers->alerts)) return false;
    uint32_t seen[8] = {0};
    const cJSON *item;
    cJSON_ArrayForEach(item, list) {
        buddy_printer_t *p = &printers->items[printers->count];
        uint32_t id, progress;
        if (!cJSON_IsObject(item) || !cJSON_IsNumber(cJSON_GetObjectItemCaseSensitive(item, "id")) ||
            !buddy_json_uint32(item, "id", 255, &id) || id == 0 || (seen[id / 32] & (1U << (id % 32))) ||
            !buddy_json_named(item, "state", states, BUDDY_PRINT_STATE_COUNT, true, &p->state) ||
            !buddy_json_named(item, "reason", reasons, BUDDY_PRINT_REASON_COUNT, false, &p->reason) ||
            !buddy_json_uint32(item, "progress", 100, &progress) ||
            !buddy_json_uint32(item, "remaining_s", 30U * 24 * 3600, &p->remaining_s) ||
            !buddy_json_uint32(item, "layer", 1000000, &p->layer) ||
            !buddy_json_uint32(item, "layers", 1000000, &p->layers) ||
            !buddy_json_float(item, "nozzle", -50, 600, &p->nozzle) ||
            !buddy_json_float(item, "nozzle_target", -50, 600, &p->nozzle_target) ||
            !buddy_json_float(item, "bed", -50, 300, &p->bed) ||
            !buddy_json_float(item, "bed_target", -50, 300, &p->bed_target) ||
            !buddy_json_text(item, "name", p->name, sizeof(p->name)) || !p->name[0] ||
            !buddy_json_text(item, "file", p->file, sizeof(p->file)) ||
            !buddy_json_text(item, "error", p->error, sizeof(p->error))) return false;
        seen[id / 32] |= 1U << (id % 32);
        p->id = (uint8_t)id;
        p->progress = (uint8_t)progress;
        ++printers->count;
    }
    return true;
}
