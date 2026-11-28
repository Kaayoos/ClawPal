#include "buddy_telemetry_parse.h"

#include <stddef.h>

/* Every app's section of pc.stats: the frame's top-level key and the app's parser, which lives in
 * the app's folder (apps/<name>/buddy_<name>_telemetry.c). A new app names its section after its
 * key. A parser gets NULL when the PC left the section out, which means "this PC app doesn't offer
 * it"; it returns false only for a section it cannot trust, and then the whole frame is refused. */
bool buddy_music_telemetry(const cJSON *section, buddy_stats_t *stats);
bool buddy_codex_telemetry(const cJSON *section, buddy_stats_t *stats);
bool buddy_claude_telemetry(const cJSON *section, buddy_stats_t *stats);
bool buddy_game_telemetry(const cJSON *section, buddy_stats_t *stats);
bool buddy_shortcuts_telemetry(const cJSON *section, buddy_stats_t *stats);
bool buddy_mixer_telemetry(const cJSON *section, buddy_stats_t *stats);
bool buddy_printer_telemetry(const cJSON *section, buddy_stats_t *stats);
bool buddy_pins_telemetry(const cJSON *section, buddy_stats_t *stats);
/* new-app.py adds parsers above this line */

static const struct {
    const char *key;
    bool (*parse)(const cJSON *section, buddy_stats_t *stats);
} sections[] = {
    { "music", buddy_music_telemetry },     /* apps/music */
    { "codex", buddy_codex_telemetry },     /* apps/agents */
    { "claude", buddy_claude_telemetry },    /* apps/agents */
    { "game", buddy_game_telemetry },      /* apps/monitor */
    { "shortcuts", buddy_shortcuts_telemetry }, /* apps/shortcuts */
    { "mixer", buddy_mixer_telemetry },     /* apps/audio */
    { "printer", buddy_printer_telemetry },   /* apps/printer */
    { "pins", buddy_pins_telemetry },      /* apps/pins */
    /* new-app.py adds sections above this line */
};

bool buddy_telemetry_sections(const cJSON *root, buddy_stats_t *stats)
{
    for (size_t i = 0; i < sizeof(sections) / sizeof(sections[0]); ++i)
        if (!sections[i].parse(cJSON_GetObjectItemCaseSensitive(root, sections[i].key), stats)) return false;
    return true;
}
