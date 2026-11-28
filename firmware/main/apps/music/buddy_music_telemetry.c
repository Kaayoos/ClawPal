/* The music app's part of pc.stats (docs/PROTOCOL.md). The display calls it through
 * network/buddy_telemetry_sections.c, with NULL when the PC left the section out. */
#include "buddy_telemetry_parse.h"

#include <limits.h>
#include <string.h>

/* music.lyrics: absent while lyrics are off. A state this firmware doesn't know reads as
 * "unavailable" rather than refusing the frame, so a newer PC app can add states. */
static bool parse_lyrics(const cJSON *music, buddy_lyrics_sync_t *lyrics)
{
    memset(lyrics, 0, sizeof(*lyrics));
    const cJSON *value = cJSON_GetObjectItemCaseSensitive(music, "lyrics");
    if (!value || cJSON_IsNull(value)) return true;
    static const char *const states[] = { "loading", "synced", "plain", "none", "instrumental", "unsupported", "unavailable" };
    char state[32];
    if (!cJSON_IsObject(value) || !cJSON_IsString(cJSON_GetObjectItemCaseSensitive(value, "state")) ||
        !buddy_json_text(value, "state", state, sizeof(state)) ||
        !buddy_json_uint32(value, "id", INT_MAX, &lyrics->id) ||
        !buddy_json_uint32(value, "anchor", INT_MAX, &lyrics->anchor) ||
        !buddy_json_uint32(value, "pos_ms", BUDDY_LYRICS_MAX_MS, &lyrics->position_ms) ||
        !buddy_json_uint32(value, "at_ms", UINT32_MAX, &lyrics->at_ms) ||
        !buddy_json_bool(value, "playing", &lyrics->playing) ||
        !buddy_json_bool(value, "auto_open", &lyrics->auto_open)) return false;
    lyrics->status = BUDDY_LYRICS_UNAVAILABLE;
    for (unsigned i = 0; i < sizeof(states) / sizeof(states[0]); ++i)
        if (strcmp(state, states[i]) == 0) lyrics->status = (uint8_t)i;
    lyrics->present = true;
    return true;
}

bool buddy_music_telemetry(const cJSON *value, buddy_stats_t *stats)
{
    buddy_music_t *music = &stats->music;
    memset(music, 0, sizeof(*music));
    if (!value || cJSON_IsNull(value)) return true;
    return cJSON_IsObject(value) &&
           buddy_json_bool(value, "running", &music->running) &&
           buddy_json_bool(value, "available", &music->available) &&
           buddy_json_bool(value, "playing", &music->playing) &&
           buddy_json_bool(value, "can_play_pause", &music->can_play_pause) &&
           buddy_json_bool(value, "can_next", &music->can_next) &&
           buddy_json_bool(value, "can_previous", &music->can_previous) &&
           buddy_json_text(value, "title", music->title, sizeof(music->title)) &&
           buddy_json_text(value, "artist", music->artist, sizeof(music->artist)) &&
           buddy_json_text(value, "album", music->album, sizeof(music->album)) &&
           buddy_json_uint32(value, "position_s", BUDDY_MUSIC_MAX_SECONDS, &music->position_s) &&
           buddy_json_uint32(value, "duration_s", BUDDY_MUSIC_MAX_SECONDS, &music->duration_s) &&
           buddy_json_uint32(value, "control_id", INT_MAX, &music->control_id) &&
           buddy_json_bool(value, "control_ok", &music->control_ok) &&
           buddy_json_text(value, "control_error", music->control_error, sizeof(music->control_error)) &&
           buddy_json_bool(value, "can_shuffle", &music->can_shuffle) &&
           buddy_json_bool(value, "shuffle", &music->shuffle) &&
           buddy_json_bool(value, "can_repeat", &music->can_repeat) &&
           buddy_json_uint32(value, "repeat", 2, &music->repeat) &&
           buddy_json_bool(value, "can_seek", &music->can_seek) &&
           buddy_json_bool(value, "can_volume", &music->can_volume) &&
           buddy_json_uint32(value, "volume", 100, &music->volume) &&
           buddy_json_bool(value, "muted", &music->muted) &&
           buddy_json_uint32(value, "art_color", 0xFFFFFF, &music->art_color) &&
           buddy_json_text(value, "source", music->source, sizeof(music->source)) &&
           buddy_json_uint32(value, "art_id", INT_MAX, &music->art_id) &&
           parse_lyrics(value, &music->lyrics);
}
