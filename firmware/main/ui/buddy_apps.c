/* The display's apps, in the order the Apps menu shows them; the shell builds their pages in
 * this order too. A new built-in app adds one line here (scripts/new-app.py does it for you).
 * The plugin slots follow them (plugins/buddy_plugin_host.h). */
#include "buddy_app.h"
#include "buddy_plugin_host.h"
#include "board.h"
#include <string.h>

extern const buddy_app_def_t buddy_home_app, buddy_monitor_app, buddy_clock_app, buddy_music_app, buddy_timer_app,
    buddy_codex_app, buddy_weather_app, buddy_claude_app, buddy_shortcuts_app, buddy_audio_app, buddy_printer_app,
    buddy_pins_app;

static const buddy_app_def_t *const builtin[] = {
    &buddy_home_app,
    &buddy_monitor_app,
    &buddy_clock_app,
    &buddy_music_app,
    &buddy_timer_app,
    &buddy_codex_app,
    &buddy_weather_app,
    &buddy_claude_app,
    &buddy_shortcuts_app,
    &buddy_audio_app,
    &buddy_printer_app,
    &buddy_pins_app,
    /* new-app.py adds apps above this line */
};

#define BUILTIN_COUNT (sizeof(builtin) / sizeof(builtin[0]))

unsigned buddy_apps_count(void) { return BUILTIN_COUNT + BUDDY_PLUGIN_SLOTS; }

const buddy_app_def_t *buddy_apps_at(unsigned index)
{
    return index < BUILTIN_COUNT ? builtin[index] : index < buddy_apps_count() ? buddy_plugin_app(index - BUILTIN_COUNT) : NULL;
}

const buddy_app_def_t *buddy_apps_find(unsigned id)
{
    for (unsigned i = 0; i < buddy_apps_count(); ++i) if (buddy_apps_at(i)->id == id) return buddy_apps_at(i);
    return NULL;
}

const buddy_app_def_t *buddy_apps_find_key(const char *key)
{
    for (unsigned i = 0; key && i < buddy_apps_count(); ++i) if (strcmp(buddy_apps_at(i)->key, key) == 0) return buddy_apps_at(i);
    return NULL;
}

const char *buddy_app_title(const buddy_app_def_t *app, bool short_form)
{
    if (app->title) return app->title(short_form);
    return BT(short_form ? app->short_name : app->name);
}

bool buddy_apps_fits(const buddy_app_def_t *app)
{
    unsigned size = BOARD_DISPLAY_WIDTH >= 800 ? BUDDY_APP_SIZE_WIDE : BOARD_DISPLAY_HEIGHT < 400 ? BUDDY_APP_SIZE_SMALL : BUDDY_APP_SIZE_SQUARE;
    return app && (app->sizes & size) != 0;
}
