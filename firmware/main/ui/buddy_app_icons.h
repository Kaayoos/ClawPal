#pragma once
#include "buddy_ui.h"
#include "lvgl.h"
/* An app's icon: its logo, or its line art (buddy_app_def_t.icon), `size` pixels square. */
lv_obj_t *buddy_app_icon_create(lv_obj_t *parent, buddy_app_t app, int x, int y, int size);
/* A logo picture inside an icon, scaled from its 56 px source. */
lv_obj_t *buddy_app_icon_logo(lv_obj_t *icon, const lv_img_dsc_t *source, int size);
