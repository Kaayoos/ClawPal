/* The Hello example plugin (plugins/examples/hello), compiled into the simulator: the Trust
 * prompt, the app itself with a fetched line and taps, its Info sheet and the notice after a
 * crash. Run with `clawpal_sim.exe <dir> <look> - app p_hello`. */
#include "sim_scene.h"
#include "sim_plugins.h"
#include "buddy_plugin_host.h"
#include "buddy_language.h"
#include "buddy_plugin_backend.h"
#include "buddy_app.h"
#include <string.h>

int sim_scene_p_hello(void)
{
    if (!sim_plugin_install(0, "hello", false)) return 1;
    /* Opening an unverified plugin asks first. */
    if (!sim_open("p_hello")) return 2;
    sim_save("p_hello-trust");
    if (!sim_shows("Trust 'Hello'?") || !sim_shows("Unverified app, full access to ClawPal, your Wi-Fi and network.")) return 3;
    sim_tap_overlay("Trust");
    sim_live(1000);
    /* It runs: the line arrives over (simulated) HTTP; taps count. */
    if (!sim_shows("Approachable is better than simple.")) return 4;
    sim_tap("Tap");
    sim_tap("Tap");
    sim_live(500);
    if (!sim_shows("2")) return 5;
    sim_save("p_hello");
    /* The display wrote each setting's default when the plugin went in. */
    char wave[16] = "";
    int n = bp_store_get(0, "wave", wave, sizeof(wave) - 1);
    if (n != 6 || memcmp(wave, "gentle", 6)) return 9;
    /* A setting from the PC reaches the plugin through its theme hook. */
    bp_store_set(0, "wave", "still", 5);
    buddy_plugin_app(0)->theme();
    sim_live(300);
    /* In the Apps menu it carries the plugin badge; plugins come after the built-in apps. */
    sim_open_menu();
    for (int i = 0; i < 6; ++i) sim_scroll();
    if (!sim_shows("Hello")) return 10;
    sim_save("p_hello-apps");
    sim_open("p_hello");
    /* A long press on its tile: Info, with Remove. */
    buddy_plugin_app(0)->held();
    sim_live(400);
    if (!sim_shows("App info") || !sim_shows("Remove")) return 6;
    sim_save("p_hello-info");
    sim_tap_overlay("Done");
    sim_live(400);
    /* After a crash while it ran, it is off and says so once the display is up. */
    sim_plugin_crashed(0);
    buddy_plugins_init();
    sim_live(1500);
    if (!sim_shows("Hello stopped working and was turned off")) return 7;
    sim_save("p_hello-crashed");
    sim_tap_overlay("Turn back on");
    sim_live(800);
    if (sim_shows("Hello stopped working and was turned off")) return 8;
    return 0;
}
