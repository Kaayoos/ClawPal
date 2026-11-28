/* A plugin that crashes the display two seconds after it opens, to test crash recovery
 * (docs/PLUGINS.md). Never install it on a display you rely on. */
#include "clawpal_plugin.h"

static void boom(lv_timer_t *timer)
{
    (void)timer;
    cp_log("crashing on purpose");
    *(volatile int *)0 = 1;
}

static void create(lv_obj_t *page)
{
    cp_text(page, "This app crashes in two seconds.", 20, 20, cp_screen_width() - 40, cp_font(24), cp_color(CP_COLOR_WARNING));
    lv_timer_create(boom, 2000, NULL);
}

static cp_app_t app = {.create = create};
CLAWPAL_PLUGIN(app)
