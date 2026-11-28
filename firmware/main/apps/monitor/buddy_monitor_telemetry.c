/* The monitor app's part of pc.stats (docs/PROTOCOL.md). The display calls it through
 * network/buddy_telemetry_sections.c, with NULL when the PC left the section out. */
#include "buddy_telemetry_parse.h"

#include <math.h>
#include <string.h>

bool buddy_game_telemetry(const cJSON *value, buddy_stats_t *stats)
{
    buddy_game_t *game = &stats->game;
    memset(game, 0, sizeof(*game));
    game->fps = NAN;
    if (!value || cJSON_IsNull(value)) return true;
    return cJSON_IsObject(value) && buddy_json_bool(value, "active", &game->active) &&
        buddy_json_text(value, "name", game->name, sizeof(game->name)) &&
        buddy_json_text(value, "status", game->status, sizeof(game->status)) &&
        buddy_json_float(value, "fps", 0, 2000, &game->fps) &&
        (!game->active || game->name[0]);
}
