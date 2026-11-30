/* A plugin that stops the display's UI two seconds after it opens, to test the hang watchdog
 * (docs/PLUGINS.md). Never install it on a display you rely on. */
#include "clawpal_plugin.h"

static void stuck(lv_timer_t *timer)
{
    (void)timer;
    cp_log("hanging on purpose");
    for (volatile unsigned i = 0;; ++i) {}
}

static void create(lv_obj_t *page)
{
    cp_text(page, "This app hangs in two seconds.", 20, 20, cp_screen_width() - 40, cp_font(24), cp_color(CP_COLOR_WARNING));
    lv_timer_create(stuck, 2000, NULL);
}

static cp_app_t app = {.create = create};
CLAWPAL_PLUGIN(app)
