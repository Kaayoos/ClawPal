#pragma once
#include <stdbool.h>
/* A game the PC reports as running, and its frame rate (NAN while unknown). */
bool buddy_monitor_app_game(float *fps);
