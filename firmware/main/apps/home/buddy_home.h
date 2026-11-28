#pragma once
#include "buddy_ui.h"
#include "lvgl.h"

lv_obj_t *buddy_home_create(lv_obj_t *screen);
/* Redraws Home from the shell's state and every app's status. */
void buddy_home_refresh(void);
void buddy_home_tick(void);
void buddy_home_apply_settings(const buddy_settings_t *settings);
