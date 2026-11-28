/* The agents app's part of pc.stats (docs/PROTOCOL.md). The display calls it through
 * network/buddy_telemetry_sections.c, with NULL when the PC left the section out. */
#include "buddy_telemetry_parse.h"

#include <limits.h>
#include <string.h>

static bool parse_codex_window(const cJSON *codex, const char *key, buddy_codex_window_t *window)
{
    memset(window, 0, sizeof(*window));
    const cJSON *value = cJSON_GetObjectItemCaseSensitive(codex, key);
    if (!value || cJSON_IsNull(value)) return true;
    /* Present Codex objects have a complete typed schema. Availability, not
     * the numeric value, distinguishes an absent limit from zero remaining. */
    return cJSON_IsObject(value) &&
           cJSON_IsBool(cJSON_GetObjectItemCaseSensitive(value, "available")) &&
           buddy_json_bool(value, "available", &window->available) &&
           cJSON_IsNumber(cJSON_GetObjectItemCaseSensitive(value, "remaining_percent")) &&
           buddy_json_float(value, "remaining_percent", 0, 100, &window->remaining_percent) &&
           cJSON_IsNumber(cJSON_GetObjectItemCaseSensitive(value, "window_minutes")) &&
           buddy_json_uint32(value, "window_minutes", 525600, &window->window_minutes) &&
           cJSON_IsString(cJSON_GetObjectItemCaseSensitive(value, "reset_text")) &&
           buddy_json_text(value, "reset_text", window->reset_text, sizeof(window->reset_text)) &&
           buddy_json_uint32(value,"resets_at",UINT32_MAX,&window->resets_at);
}

static bool parse_codex_task(const cJSON *value, buddy_codex_task_t *task)
{
    if (!(cJSON_IsObject(value) &&
          cJSON_IsString(cJSON_GetObjectItemCaseSensitive(value, "title")) &&
          buddy_json_text(value, "title", task->title, sizeof(task->title)) &&
          cJSON_IsString(cJSON_GetObjectItemCaseSensitive(value, "project")) &&
          buddy_json_text(value, "project", task->project, sizeof(task->project)) &&
          cJSON_IsString(cJSON_GetObjectItemCaseSensitive(value, "state")) &&
          buddy_json_text(value, "state", task->state, sizeof(task->state)) &&
          cJSON_IsNumber(cJSON_GetObjectItemCaseSensitive(value, "age_s")) &&
          buddy_json_uint32(value, "age_s", 31536000, &task->age_s))) return false;
    return strcmp(task->state, "working") == 0 || strcmp(task->state, "completed") == 0 ||
           strcmp(task->state, "interrupted") == 0 || strcmp(task->state, "recent") == 0 ||
           strcmp(task->state, "unknown") == 0 || strcmp(task->state, "waiting") == 0;
}

static bool parse_codex_activity(const cJSON *codex, buddy_codex_activity_t *activity)
{
    memset(activity, 0, sizeof(*activity));
    const cJSON *value = cJSON_GetObjectItemCaseSensitive(codex, "activity");
    if (!value || cJSON_IsNull(value)) return true;
    if (!(cJSON_IsObject(value) &&
          cJSON_IsBool(cJSON_GetObjectItemCaseSensitive(value, "available")) &&
          buddy_json_bool(value, "available", &activity->available) &&
          cJSON_IsBool(cJSON_GetObjectItemCaseSensitive(value, "stale")) &&
          buddy_json_bool(value, "stale", &activity->stale) &&
          cJSON_IsString(cJSON_GetObjectItemCaseSensitive(value, "status")) &&
          buddy_json_text(value, "status", activity->status, sizeof(activity->status)) &&
          cJSON_IsNumber(cJSON_GetObjectItemCaseSensitive(value, "age_s")) &&
          buddy_json_uint32(value, "age_s", 31536000, &activity->age_s) &&
          cJSON_IsNumber(cJSON_GetObjectItemCaseSensitive(value, "working_count")) &&
          buddy_json_uint32(value, "working_count", 1000, &activity->working_count) &&
          cJSON_IsNumber(cJSON_GetObjectItemCaseSensitive(value, "total_count")) &&
          buddy_json_uint32(value, "total_count", 1000, &activity->total_count))) return false;
    if (strcmp(activity->status, "local") != 0 && strcmp(activity->status, "partial") != 0 &&
        strcmp(activity->status, "waiting") != 0 && strcmp(activity->status, "unavailable") != 0 &&
        strcmp(activity->status, "closed") != 0 && strcmp(activity->status, "error") != 0) return false;

    const cJSON *items = cJSON_GetObjectItemCaseSensitive(value, "items");
    if (!cJSON_IsArray(items)) return false;
    int count = cJSON_GetArraySize(items);
    if (count < 0 || count > sizeof(activity->items) / sizeof(activity->items[0])) return false;
    const cJSON *item;
    cJSON_ArrayForEach(item, items) {
        if (!parse_codex_task(item, &activity->items[activity->item_count])) return false;
        ++activity->item_count;
    }
    return true;
}

static bool parse_codex(const cJSON *value, buddy_codex_t *codex)
{
    memset(codex, 0, sizeof(*codex));
    if (!value || cJSON_IsNull(value)) return true;
    return cJSON_IsObject(value) &&
           cJSON_IsBool(cJSON_GetObjectItemCaseSensitive(value, "running")) &&
           buddy_json_bool(value, "running", &codex->running) &&
           cJSON_IsBool(cJSON_GetObjectItemCaseSensitive(value, "available")) &&
           buddy_json_bool(value, "available", &codex->available) &&
           cJSON_IsBool(cJSON_GetObjectItemCaseSensitive(value, "stale")) &&
           buddy_json_bool(value, "stale", &codex->stale) &&
           cJSON_IsString(cJSON_GetObjectItemCaseSensitive(value, "status")) &&
           buddy_json_text(value, "status", codex->status, sizeof(codex->status)) &&
           cJSON_IsString(cJSON_GetObjectItemCaseSensitive(value, "plan")) &&
           buddy_json_text(value, "plan", codex->plan, sizeof(codex->plan)) &&
           cJSON_IsNumber(cJSON_GetObjectItemCaseSensitive(value, "age_s")) &&
           buddy_json_uint32(value, "age_s", 31536000, &codex->age_s) &&
           parse_codex_window(value, "primary", &codex->primary) &&
           parse_codex_window(value, "secondary", &codex->secondary) &&
           parse_codex_activity(value, &codex->activity);
}

/* Codex and Claude Code send the same shape, each under its own key. */
bool buddy_codex_telemetry(const cJSON *value, buddy_stats_t *stats) { return parse_codex(value, &stats->codex); }
bool buddy_claude_telemetry(const cJSON *value, buddy_stats_t *stats) { return parse_codex(value, &stats->claude); }
