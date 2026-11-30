# The ClawPal plugin API

What a plugin may rely on, by API version. A display runs a plugin built for the same API major
and the same or an older minor; it refuses a plugin built for another major or a newer minor,
and says so in the PC app. `plugin.py build` checks a plugin's calls against this list before
it packages anything.

| Version | What changed |
| --- | --- |
| 1.0 | Everything listed below without "Added in 1.1" |
| 1.1 | `cp_location` and `cp_clock_24h`; `cp_json_*`; more of the C library (including what the compiler calls by itself, such as `strcpy` for `snprintf(b, n, "%s", "x")`) and of `math.h`; a few compiler helpers |

A package says which API it needs. `plugin.py` works that out from what the plugin calls and
stamps the oldest minor that has it all, so a plugin that uses nothing from 1.1 is a 1.0 plugin
and runs on 1.0 displays. `"api"` in `plugin.json` can ask for a newer minor, never an older one
than the calls need; `plugin.py` says which calls need more.

Rules for ClawPal's own developers: within a major, nothing listed here is removed or changes
what it does. New calls are added with the next minor (`CLAWPAL_API_MINOR` in
`include/clawpal_plugin.h`, a new line at the end of `clawpal_exports.h`). Anything that would
change a listed call, a structure LVGL hands a plugin, or LVGL's configuration
(`include/sdkconfig.h`) is a new major.

## API 1.1

### The app

A plugin fills in a `cp_app_t` and ends its source with `CLAWPAL_PLUGIN(app)`. Every hook may be
NULL.

| Hook | When the display calls it |
| --- | --- |
| `create(page)` | Once, the first time the user opens the app, or for a trusted `"autoload": true` plugin a few seconds after the display starts, while hidden: build the page inside `page` (the screen above the 44-pixel footer). |
| `show(shown)` | The page shows or hides. |
| `theme()` | The look or language changed, or the user changed one of the plugin's settings on the PC: recolour, reset text, read settings again. |
| `second()` | Once a second. |
| `update()` | Once per telemetry frame from the PC. |
| `status(buffer, size, home)` | The line on the app's tile (`home` false) or Home row; NULL shows the manifest's description. |
| `destroy()` | Before the display unloads the plugin (removed or replaced). |
| `wants_screen()` | For `"autoload": true` plugins: return true to open by yourself. Asked from start-up on, without the user opening the app first. |

`cp_app_t.size` lets later minors add hooks at the end: a display reads only the hooks it knows.

### Settings

A manifest may list up to six settings (`"settings"` in `plugin.json`), which the PC app shows
on its Plugins page. The display keeps each value in the plugin's storage under the setting's
key, as text, writes the default when the plugin is installed, and calls `theme()` when the
user changes one. Read them with `cp_store_get`.

| `type` | Fields | Stored as |
| --- | --- | --- |
| `switch` | `default`: true or false | `"1"` or `"0"` |
| `choice` | `choices`: 2 to 6 of `{"value", "label"}`; `default`: a value | the value |
| `number` | `min`, `max`, `default`: whole numbers within ±1,000,000,000 | decimal text |
| `text` | `max_length`: 1 to 64 bytes (32); `default` | the text |

Every setting has a `key` (1 to 15 of a-z, 0-9 and _) and a `label` with English (`"en"`) and
optionally Polish (`"pl"`). Settings count towards the storage's eight values. A display whose
firmware predates settings ignores them, so read each with a fallback. A type this firmware
doesn't know is left out, which leaves room for more types later without a new API version.

### The display's place and clock (1.1)

`cp_location(&out)` gives the place the display's Weather uses (Settings > Clock & weather in the
PC app): its name, latitude and longitude. It returns false, with `out` emptied, when the user
hasn't set one. `cp_clock_24h()` is the user's choice of 24-hour times. Both can change while
the plugin runs: the display then calls `theme()`.

### JSON (1.1)

`cp_json_number`, `cp_json_text`, `cp_json_bool` and `cp_json_count` read one value from JSON
text by a dotted path (`"results.0.name"`). They need no memory and work in the simulator too;
cJSON (`cJSON_Parse` and the rest) is there for bigger documents, on the display only.

### Functions and data

The `cp_*` calls are declared and described in `include/clawpal_plugin.h`. LVGL's are LVGL
8.4's own, compiled against `include/sdkconfig.h`; `lv_timer_create`, `lv_timer_del` and
`lv_anim_start` are tracked so the display can unload a plugin cleanly. The C library and
compiler helpers are the ESP-IDF 5.5.2 toolchain's.

### ClawPal (clawpal_plugin.h)

`cp_register`, `cp_screen_width`, `cp_screen_height`, `cp_page_height`, `cp_open`, `cp_color`, `cp_look`, `cp_round`, `cp_theme_heading`, `cp_theme_numerals`, `cp_theme_type`, `cp_font`, `cp_box`, `cp_text`, `cp_card`, `cp_button`, `cp_button_enabled`, `cp_progress_bar`, `cp_visible`, `cp_set_text`, `cp_str`, `cp_language`, `cp_wall_clock`, `cp_millis`, `cp_pc_connected`, `cp_wifi_connected`, `cp_random`, `cp_log`, `cp_store_get`, `cp_store_set`, `cp_store_erase`, `cp_http_get`

### LVGL 8.4: objects

`lv_obj_create`, `lv_obj_del`, `lv_obj_del_async`, `lv_obj_clean`, `lv_obj_set_pos`, `lv_obj_set_x`, `lv_obj_set_y`, `lv_obj_set_size`, `lv_obj_set_width`, `lv_obj_set_height`, `lv_obj_align`, `lv_obj_align_to`, `lv_obj_center`, `lv_obj_get_x`, `lv_obj_get_y`, `lv_obj_get_width`, `lv_obj_get_height`, `lv_obj_get_content_width`, `lv_obj_get_content_height`, `lv_obj_update_layout`, `lv_obj_add_flag`, `lv_obj_clear_flag`, `lv_obj_has_flag`, `lv_obj_add_state`, `lv_obj_clear_state`, `lv_obj_has_state`, `lv_obj_get_parent`, `lv_obj_get_child`, `lv_obj_get_child_cnt`, `lv_obj_move_foreground`, `lv_obj_move_background`, `lv_obj_invalidate`, `lv_obj_set_user_data`, `lv_obj_get_user_data`, `lv_obj_add_event_cb`, `lv_obj_remove_event_cb`, `lv_obj_set_ext_click_area`, `lv_obj_set_scroll_dir`, `lv_obj_scroll_to_y`, `lv_obj_remove_style_all`, `lv_obj_set_flex_flow`, `lv_obj_set_flex_align`, `lv_obj_set_flex_grow`, `lv_obj_set_layout`, `lv_obj_get_style_text_font`

### Styles on objects

`lv_obj_set_style_bg_color`, `lv_obj_set_style_bg_opa`, `lv_obj_set_style_bg_grad_color`, `lv_obj_set_style_bg_grad_dir`, `lv_obj_set_style_border_color`, `lv_obj_set_style_border_width`, `lv_obj_set_style_border_opa`, `lv_obj_set_style_border_side`, `lv_obj_set_style_outline_color`, `lv_obj_set_style_outline_width`, `lv_obj_set_style_radius`, `lv_obj_set_style_clip_corner`, `lv_obj_set_style_pad_top`, `lv_obj_set_style_pad_bottom`, `lv_obj_set_style_pad_left`, `lv_obj_set_style_pad_right`, `lv_obj_set_style_pad_row`, `lv_obj_set_style_pad_column`, `lv_obj_set_style_width`, `lv_obj_set_style_height`, `lv_obj_set_style_text_color`, `lv_obj_set_style_text_opa`, `lv_obj_set_style_text_font`, `lv_obj_set_style_text_align`, `lv_obj_set_style_text_letter_space`, `lv_obj_set_style_text_line_space`, `lv_obj_set_style_opa`, `lv_obj_set_style_shadow_width`, `lv_obj_set_style_shadow_color`, `lv_obj_set_style_shadow_opa`, `lv_obj_set_style_line_color`, `lv_obj_set_style_line_width`, `lv_obj_set_style_line_rounded`, `lv_obj_set_style_arc_color`, `lv_obj_set_style_arc_width`, `lv_obj_set_style_arc_rounded`, `lv_obj_set_style_img_recolor`, `lv_obj_set_style_img_recolor_opa`, `lv_obj_set_style_translate_x`, `lv_obj_set_style_translate_y`, `lv_obj_set_style_transform_zoom`, `lv_obj_set_style_anim_time`

### Widgets

`lv_label_create`, `lv_label_set_text`, `lv_label_set_text_fmt`, `lv_label_set_text_static`, `lv_label_set_long_mode`, `lv_label_get_text`, `lv_btn_create`, `lv_bar_create`, `lv_bar_set_value`, `lv_bar_set_range`, `lv_arc_create`, `lv_arc_set_value`, `lv_arc_set_range`, `lv_arc_set_angles`, `lv_arc_set_bg_angles`, `lv_arc_set_rotation`, `lv_line_create`, `lv_line_set_points`, `lv_img_create`, `lv_img_set_src`, `lv_img_set_zoom`, `lv_img_set_antialias`, `lv_slider_create`, `lv_slider_set_value`, `lv_slider_set_range`, `lv_slider_get_value`, `lv_switch_create`, `lv_canvas_create`, `lv_canvas_set_buffer`, `lv_canvas_set_px_color`, `lv_canvas_fill_bg`

### Events, timers, animations

`lv_event_get_target`, `lv_event_get_current_target`, `lv_event_get_code`, `lv_event_get_user_data`, `lv_timer_create`, `lv_timer_del`, `lv_timer_pause`, `lv_timer_resume`, `lv_timer_set_period`, `lv_timer_reset`, `lv_timer_ready`, `lv_anim_init`, `lv_anim_start`, `lv_anim_del`, `lv_anim_path_linear`, `lv_anim_path_ease_in`, `lv_anim_path_ease_out`, `lv_anim_path_ease_in_out`, `lv_anim_path_overshoot`, `lv_anim_path_bounce`, `lv_anim_path_step`

### Drawing helpers

`lv_tick_get`, `lv_tick_elaps`, `lv_txt_get_size`, `lv_font_get_glyph_dsc_fmt_txt`, `lv_font_get_bitmap_fmt_txt`, `lv_disp_get_default`, `lv_disp_get_scr_act`, `lv_disp_get_layer_top`, `lv_trigo_sin`, `lv_sqrt`, `lv_rand`, `lv_mem_alloc`, `lv_mem_free`

### JSON (cJSON)

`cJSON_Parse`, `cJSON_ParseWithLength`, `cJSON_Delete`, `cJSON_GetObjectItemCaseSensitive`, `cJSON_GetArrayItem`, `cJSON_GetArraySize`, `cJSON_IsString`, `cJSON_IsNumber`, `cJSON_IsBool`, `cJSON_IsTrue`, `cJSON_IsObject`, `cJSON_IsArray`, `cJSON_GetStringValue`, `cJSON_GetNumberValue`

### C library

`memcpy`, `memmove`, `memset`, `memcmp`, `strlen`, `strnlen`, `strcmp`, `strncmp`, `strchr`, `strrchr`, `strstr`, `strncpy`, `strtol`, `strtoul`, `strtod`, `atoi`, `snprintf`, `vsnprintf`, `malloc`, `calloc`, `realloc`, `free`, `abs`, `qsort`, `time`, `localtime_r`, `gmtime_r`, `strftime`, `sinf`, `cosf`, `sqrtf`, `floorf`, `ceilf`, `roundf`, `fabsf`, `powf`, `fmodf`, `atan2f`

### Compiler helpers (64-bit and floating-point arithmetic the CPU does in software)

`__divdi3`, `__udivdi3`, `__moddi3`, `__umoddi3`, `__ashldi3`, `__ashrdi3`, `__lshrdi3`, `__muldi3`, `__divsf3`, `__adddf3`, `__subdf3`, `__muldf3`, `__divdf3`, `__floatsidf`, `__floatunsidf`, `__floatdidf`, `__fixdfsi`, `__fixunsdfsi`, `__fixdfdi`, `__extendsfdf2`, `__truncdfsf2`, `__eqdf2`, `__nedf2`, `__ltdf2`, `__ledf2`, `__gtdf2`, `__gedf2`, `__floatdisf`, `__fixsfdi`, `__floatundisf`

### Added in 1.1: ClawPal (clawpal_plugin.h)

`cp_location`, `cp_clock_24h`, `cp_json_number`, `cp_json_text`, `cp_json_bool`, `cp_json_count`

### Added in 1.1: C library, including what the compiler calls by itself (snprintf(b, n, "%s", "x") becomes strcpy)

`strcpy`, `strcat`, `strncat`, `stpcpy`, `memchr`, `strcspn`, `strspn`, `strpbrk`, `strtok_r`, `strcasecmp`, `strncasecmp`, `strtoll`, `strtoull`, `atol`, `atof`, `labs`, `bsearch`, `mktime`

### Added in 1.1: maths (math.h), single and double precision

`asinf`, `acosf`, `atanf`, `tanf`, `expf`, `logf`, `log10f`, `log2f`, `exp2f`, `fminf`, `fmaxf`, `truncf`, `hypotf`, `cbrtf`, `ldexpf`, `frexpf`, `copysignf`, `lroundf`, `sin`, `cos`, `tan`, `asin`, `acos`, `atan`, `atan2`, `sqrt`, `fabs`, `floor`, `ceil`, `round`, `trunc`, `pow`, `fmod`, `exp`, `log`, `log10`, `fmin`, `fmax`, `hypot`

### Added in 1.1: compiler helpers

`__floatundidf`, `__fixunsdfdi`, `__unorddf2`, `__negdf2`, `__fixunssfdi`, `__popcountsi2`
