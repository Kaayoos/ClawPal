/* The audio app's part of pc.stats (docs/PROTOCOL.md). The display calls it through
 * network/buddy_telemetry_sections.c, with NULL when the PC left the section out. */
#include "buddy_telemetry_parse.h"

#include <string.h>

/* Channels are a short list of known kinds; an ID appears once, so a tap names one channel. */
bool buddy_mixer_telemetry(const cJSON *value, buddy_stats_t *stats)
{
    buddy_mixer_t *mixer = &stats->mixer;
    memset(mixer, 0, sizeof(*mixer));
    if (!value || cJSON_IsNull(value)) return true;
    mixer->present = true;
    const cJSON *channels = cJSON_GetObjectItemCaseSensitive(value, "channels");
    if (!cJSON_IsObject(value) || !cJSON_IsArray(channels) || cJSON_GetArraySize(channels) > BUDDY_MIXER_CHANNELS) return false;
    uint32_t seen[(BUDDY_MIXER_MAX_ID + 32) / 32] = {0};
    const cJSON *item;
    cJSON_ArrayForEach(item, channels) {
        buddy_mixer_channel_t *channel = &mixer->channels[mixer->count];
        uint32_t id, kind, volume, color = 0;
        bool muted = false;
        if (!cJSON_IsObject(item) || !cJSON_IsNumber(cJSON_GetObjectItemCaseSensitive(item, "id")) ||
            !cJSON_IsNumber(cJSON_GetObjectItemCaseSensitive(item, "kind")) || !cJSON_IsNumber(cJSON_GetObjectItemCaseSensitive(item, "volume")) ||
            !buddy_json_uint32(item, "id", BUDDY_MIXER_MAX_ID, &id) || !buddy_json_uint32(item, "kind", BUDDY_MIXER_APP, &kind) ||
            !buddy_json_uint32(item, "volume", 100, &volume) || !buddy_json_uint32(item, "color", 15, &color) ||
            !buddy_json_bool(item, "muted", &muted) ||
            !buddy_json_text(item, "name", channel->name, sizeof(channel->name)) ||
            (kind == BUDDY_MIXER_APP && !channel->name[0]) || (seen[id / 32] & (1U << (id % 32)))) return false;
        seen[id / 32] |= 1U << (id % 32);
        channel->id = (uint8_t)id;
        channel->kind = (uint8_t)kind;
        channel->volume = (uint8_t)volume;
        channel->color = (uint8_t)color;
        channel->muted = muted;
        ++mixer->count;
    }
    return true;
}
