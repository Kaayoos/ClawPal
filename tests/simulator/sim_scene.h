#pragma once
/* What an app's scenes can do. Each app may have tests/simulator/scenes/<key>.c defining
 * `int sim_scene_<key>(void)`: it runs after the simulator has booted with a connected PC,
 * feeds the app what it needs, saves frames and returns 0, or another number naming what
 * went wrong. Run it with `clawpal_sim.exe <dir> <look> - app <key>`; build.py finds the file
 * by its name, so nothing else lists it. */
#include <stdbool.h>
#include "buddy_app.h"

/* The frame the simulator sends the display once a second; change it, then sim_send(). */
buddy_stats_t *sim_stats(void);
void sim_send(void);
/* Lets `ms` of simulated time pass, sending the frame each second. */
void sim_live(double ms);
/* Opens the app with this key as if tapped in the Apps menu; false when it did not open. */
bool sim_open(const char *key);
/* Saves the screen as <dir>/<name>.ppm. */
void sim_save(const char *name);
/* A visible label with exactly this text. */
bool sim_shows(const char *text);
/* Taps the control labelled `text`. */
void sim_tap(const char *text);
/* A visible label that contains `text`. */
bool sim_shows_part(const char *text);
/* The same on a full-screen prompt, whose buttons may sit where the footer is. */
void sim_tap_overlay(const char *text);
/* The display's place (Clock & weather; an empty name is no place) and its 12/24-hour choice,
 * as plugins read them with cp_location and cp_clock_24h. Scenes start in Warsaw, 24-hour. */
void sim_set_location(const char *name, double latitude, double longitude);
void sim_set_clock_24h(bool on);
/* Home's Apps menu, opened from its footer; then one page further down it. */
void sim_open_menu(void);
void sim_scroll(void);
/* The screen's width: 800, 480 or 320. */
int sim_width(void);

int sim_app_scene(const char *key);
