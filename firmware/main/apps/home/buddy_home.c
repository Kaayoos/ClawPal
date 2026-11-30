#include "buddy_weather_units.h"
#include "buddy_theme.h"
#include "buddy_language_fonts.h"
#define BUDDY_LANGUAGE_LVGL
#include "buddy_language.h"
#include "buddy_home.h"
#include "board.h"
#include "buddy_app_icons.h"
#include "buddy_app.h"
#include "buddy_ui_kit.h"
#include "esp_app_desc.h"
#include "buddy_home_logos.h"
#include "buddy_clock_font.h"
#include "buddy_music_font.h"
#include "buddy_numeral_fonts.h"
#include "buddy_mascot.h"
#include "buddy_weather.h"
#include "esp_heap_caps.h"
#include "esp_random.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define HOME_BG BUDDY_COLOR_BG
#define HOME_INK BUDDY_COLOR_TEXT
#define HOME_SECONDARY BUDDY_COLOR_MUTED
#define HOME_ACCENT BUDDY_COLOR_ACCENT
#define HOME_SEAM BUDDY_COLOR_RULE
#define CRAB_SCALE (BOARD_DISPLAY_WIDTH>=800?6:BOARD_DISPLAY_HEIGHT<400?2:4)
#define HOME_CRAB_Y (BOARD_DISPLAY_WIDTH>=800?117:0)
#define CRAB_SIZE (48 * CRAB_SCALE)
#define CRAB_BYTES (64 + CRAB_SIZE * CRAB_SIZE / 2)
#define HOME_ACTIVITY_MS (15U * 60U * 1000U)

typedef struct { buddy_text_key_t lines[5]; uint8_t count; } home_quotes_t;
static const home_quotes_t quotes[BUDDY_MASCOT_STATE_COUNT] = {
    [BUDDY_MASCOT_TYPING] = {{BT_CLICK_CLACK_CRAB_BUSINESS, BT_CLAW_CLAW, BT_MAKING_THE_PIXELS_BEHAVE, BT_CRABBY_BUSINESS}, 4},
    [BUDDY_MASCOT_IDLE] = {{BT_JUST_CRABBIN_AROUND, BT_NO_THOUGHTS_ONLY_CRAB, BT_STANDING_BY_PROFESSIONALLY, BT_ENJOYING_A_BRIEF_MOMENT_OF_NOTHING}, 4},
    [BUDDY_MASCOT_SLEEPING] = {{BT_RECHARGING_THE_CLAWS, BT_SHHH_CRAB_IS_EEPING, BT_DREAMING_OF_WARMER_WATERS, BT_UNAVAILABLE_FOR_CRAB_REASONS, BT_JUST_FIVE_MORE_MINUTES}, 5},
    [BUDDY_MASCOT_CARRYING] = {{BT_TAKING_THIS_SOMEWHERE_SAFE, BT_CARRYING_YOUR_VERY_IMPORTANT_STUFF, BT_HEAVY_LIFTING_IN_PROGRESS, BT_DON_T_WORRY_I_VE_GOT_IT, BT_ONE_FILE_AT_A_TIME}, 5},
    [BUDDY_MASCOT_MUSIC] = {{BT_CURRENTLY_UNAVAILABLE_VIBING, BT_THIS_ONE_HAS_A_GOOD_BEAT, BT_MAXIMUM_CRAB_VIBES, BT_PRETENDING_THIS_IS_A_MUSIC_VIDEO, BT_DO_NOT_DISTURB_THE_GROOVE}, 5},
    [BUDDY_MASCOT_THINKING] = {{BT_CONSULTING_THE_CRAB_BRAIN, BT_HMM_CLAWSOME_QUESTION, BT_CONNECTING_A_FEW_TINY_DOTS, BT_THINKING_VERY_CRABFULLY, BT_THERE_S_AN_IDEA_IN_HERE_SOMEWHERE}, 5},
    [BUDDY_MASCOT_WORKING] = {{BT_ON_IT, BT_DOING_TINY_CRAB_THINGS, BT_GIVE_ME_A_SEC_I_M_COOKING, BT_BUSY_MAKING_SOMETHING_HAPPEN, BT_WORKING_MY_LITTLE_CLAWS_OFF}, 5},
};

static struct {
    lv_obj_t *page, *time, *date, *crab, *greeting, *wifi, *rows_end;
    lv_obj_t *statuses[BUDDY_APPS_MAX], *rows[BUDDY_APPS_MAX], *titles[BUDDY_APPS_MAX];
    /* Rows that draw something live (Weather's conditions) are redrawn with each refresh. */
    lv_obj_t *live_icons[4];
    unsigned live_count;
    /* Without a mascot the left side is a desk clock: the time, the day and month, and the week. */
    lv_obj_t *week, *week_days[7], *week_mark, *lines[BUDDY_APPS_MAX];
    int rows_top, week_today;
    lv_img_dsc_t frame;
    uint8_t *pixels;
    uint32_t reaction_tick, taps, activity_tick, frame_tick;
    buddy_mascot_state_t activity_state;
    const char *activity_caption, *music_caption;
    uint8_t last_quotes[BUDDY_MASCOT_STATE_COUNT];
    bool reacting, connected, wifi_ready, music_open, codex_working;
} home;

static lv_obj_t *plain(lv_obj_t *parent, int x, int y, int w, int h)
{
    lv_obj_t *obj = lv_obj_create(parent);
    lv_obj_remove_style_all(obj);
    lv_obj_set_pos(obj, x, y); lv_obj_set_size(obj, w, h);
    lv_obj_clear_flag(obj, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return obj;
}
static lv_obj_t *label(lv_obj_t *parent, const char *value, int x, int y, int w, const lv_font_t *font, uint32_t color)
{
    lv_obj_t *obj = lv_label_create(parent);
    lv_obj_set_pos(obj, x, y); lv_obj_set_width(obj, w);
    lv_obj_set_style_text_font(obj, font, 0); lv_obj_set_style_text_color(obj, lv_color_hex(color), 0);
    lv_label_set_long_mode(obj, LV_LABEL_LONG_DOT); lv_label_set_text(obj, value);
    lv_obj_clear_flag(obj, LV_OBJ_FLAG_CLICKABLE);
    return obj;
}
static void set_text(lv_obj_t *obj, const char *text)
{
    if (strcmp(lv_label_get_text(obj), text) != 0) lv_label_set_text(obj, text);
}
static const char *random_caption(buddy_mascot_state_t state)
{
    unsigned count = quotes[state].count;
    unsigned previous = home.last_quotes[state];
    unsigned next = esp_random() % (count - (previous < count ? 1U : 0U));
    if (previous < count && next >= previous) ++next;
    home.last_quotes[state] = next;
    return BT(quotes[state].lines[next]);
}
static void show_activity_caption(void)
{
    lv_obj_set_style_text_font(home.greeting, BOARD_DISPLAY_WIDTH<800?&buddy_language_font_16:&buddy_language_font_20, 0);
    set_text(home.greeting, buddy_retranslate(home.music_open ? home.music_caption : home.activity_caption));
}
static void choose_activity(void)
{
    if (home.music_open) {
        home.music_caption = random_caption(BUDDY_MASCOT_MUSIC);
    } else {
        static const buddy_mascot_state_t states[] = { BUDDY_MASCOT_TYPING, BUDDY_MASCOT_IDLE,
            BUDDY_MASCOT_SLEEPING, BUDDY_MASCOT_CARRYING, BUDDY_MASCOT_THINKING, BUDDY_MASCOT_WORKING };
        buddy_mascot_state_t candidates[8]; unsigned count = 0;
        for (unsigned i = 0; i < sizeof(states) / sizeof(states[0]); ++i)
            if (states[i] != home.activity_state) candidates[count++] = states[i];
        /* Actual recorded Codex work gives keyboard activity extra weight. */
        if (home.codex_working && home.activity_state != BUDDY_MASCOT_TYPING) {
            candidates[count++] = BUDDY_MASCOT_TYPING;
            candidates[count++] = BUDDY_MASCOT_TYPING;
        }
        home.activity_state = candidates[esp_random() % count];
        home.activity_caption = random_caption(home.activity_state);
        home.frame_tick = lv_tick_get();
    }
    home.activity_tick = lv_tick_get();
    if (!home.reacting) show_activity_caption();
}
static void move_crab(void *object, int32_t y) { lv_obj_set_y(object, (lv_coord_t)y); }
static void pet_crab(lv_event_t *event)
{
    (void)event;
    home.reacting = true; home.reaction_tick = lv_tick_get(); ++home.taps;
    const char *replies[] = { BT(BT_HEY_THAT_S_ME), BT(BT_A_LITTLE_CRAB_HELLO), BT(BT_YOU_MADE_MY_DAY) };
    lv_obj_set_style_text_font(home.greeting, BOARD_DISPLAY_WIDTH<800?&buddy_language_font_20:&buddy_language_font_24, 0);
    set_text(home.greeting, replies[(home.taps - 1) % 3]);
    lv_anim_del(home.crab, move_crab);
    lv_anim_t hop; lv_anim_init(&hop); lv_anim_set_var(&hop, home.crab);
    lv_anim_set_exec_cb(&hop, move_crab); lv_anim_set_values(&hop, HOME_CRAB_Y, HOME_CRAB_Y-8);
    lv_anim_set_time(&hop, 160); lv_anim_set_playback_time(&hop, 240);
    lv_anim_set_path_cb(&hop, lv_anim_path_ease_out); lv_anim_start(&hop);
    buddy_home_tick();
}

static void draw_wifi(lv_event_t *event)
{
    lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(event);
    lv_area_t bounds; lv_obj_get_coords(lv_event_get_target(event), &bounds);
    lv_point_t centre = {bounds.x1 + 18, bounds.y1 + 26};
    lv_draw_arc_dsc_t arc; lv_draw_arc_dsc_init(&arc);
    arc.color = lv_color_hex(home.wifi_ready ? HOME_ACCENT : HOME_SECONDARY); arc.width = 3; arc.rounded = 1;
    lv_draw_arc(ctx, &arc, &centre, 20, 225, 315);
    lv_draw_arc(ctx, &arc, &centre, 12, 225, 315);
    lv_draw_rect_dsc_t dot; lv_draw_rect_dsc_init(&dot); dot.bg_color = arc.color; dot.radius = LV_RADIUS_CIRCLE;
    lv_area_t point = {centre.x - 2, centre.y - 2, centre.x + 2, centre.y + 2}; lv_draw_rect(ctx, &dot, &point);
}

/* A Monday-first week justified across the given width: the first name starts on the clock's left
 * margin, the last ends on the right, and the gaps between names are equal. Today is in full ink
 * with an accent bar as wide as its name. */
static void place_week(int x, int y, int width, const lv_font_t *font)
{
    lv_obj_set_pos(home.week, x, y); lv_obj_set_size(home.week, width, font->line_height + 8);
    int widths[7], total = 0;
    for (unsigned i = 0; i < 7; ++i) {
        lv_point_t size; lv_txt_get_size(&size, lv_label_get_text(home.week_days[i]), font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        widths[i] = size.x; total += size.x;
    }
    int gap = (width - total) / 6, left = 0;
    for (int i = 0; i < 7; left += widths[i] + gap, ++i) {
        /* Sunday takes the rounding, so the strip always ends exactly on the right edge. */
        lv_obj_set_pos(home.week_days[i], i == 6 ? width - widths[i] : left, 0); lv_obj_set_width(home.week_days[i], widths[i]);
        lv_obj_set_style_text_font(home.week_days[i], font, 0);
    }
    lv_obj_set_y(home.week_mark, font->line_height + 4);
    home.week_today = -1;
}
static void create_week(int x, int y, int width)
{
    home.week = plain(home.page, 0, 0, 1, 1);
    for (unsigned i = 0; i < 7; ++i)
        home.week_days[i] = label(home.week, buddy_weekday((int)(i + 1) % 7), 0, 0, 40, &buddy_language_font_16, HOME_SECONDARY);
    home.week_mark = plain(home.week, 0, 0, 18, buddy_theme.square ? 4 : 2);
    lv_obj_set_style_bg_color(home.week_mark, lv_color_hex(HOME_ACCENT), 0); lv_obj_set_style_bg_opa(home.week_mark, LV_OPA_COVER, 0);
    place_week(x, y, width, &buddy_language_font_16);
    lv_obj_add_flag(home.week, LV_OBJ_FLAG_HIDDEN);
}

static void open_app(lv_event_t *event)
{
    buddy_ui_select_app((buddy_app_t)(uintptr_t)lv_event_get_user_data(event));
}

lv_obj_t *buddy_home_create(lv_obj_t *screen)
{
    /* The 320 x 240 screen has no room for the crab: both looks share the centred clock there. */
    const bool crab = buddy_theme_has_mascot() && BOARD_DISPLAY_HEIGHT >= 400;
    home.page = plain(screen, 0, 0, BOARD_DISPLAY_WIDTH, BOARD_DISPLAY_HEIGHT-44);
    lv_obj_set_style_bg_color(home.page, lv_color_hex(HOME_BG), 0); lv_obj_set_style_bg_opa(home.page, LV_OPA_COVER, 0);
    home.time = label(home.page, "--:--", 28, 28, 395, &buddy_clock_font, HOME_INK);
    lv_obj_set_style_text_align(home.time, LV_TEXT_ALIGN_CENTER, 0);
    home.date = label(home.page, BT(BT_WAITING_FOR_TIME), 32, 118, 387, &buddy_language_font_24, HOME_SECONDARY);
    lv_obj_set_style_text_align(home.date, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_t *pet = NULL;
    if (crab) {
        home.pixels = heap_caps_malloc(CRAB_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        home.frame = (lv_img_dsc_t){.header = {.cf = LV_IMG_CF_INDEXED_4BIT, .w = CRAB_SIZE, .h = CRAB_SIZE}, .data_size = CRAB_BYTES, .data = home.pixels};
        home.crab = lv_img_create(home.page); lv_obj_set_pos(home.crab, 78, 117); lv_img_set_antialias(home.crab, false);
        lv_obj_clear_flag(home.crab, LV_OBJ_FLAG_CLICKABLE);
        /* The generous pet target covers the visible crab, including transparent pixels. */
        pet = plain(home.page, 66, 180, 312, 211); lv_obj_add_flag(pet, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(pet, pet_crab, LV_EVENT_CLICKED, NULL);
    } else {
        /* The shortcuts already say what each app is doing, so this side keeps only the time:
         * large light numerals, the date, and a hairline that fills as the day goes by. */
        lv_obj_set_style_text_font(home.time, &buddy_numeral_font_128, 0);
        /* One left edge: the date as a heading, the time, then the week directly under the time and
         * as wide as it. The block sits in the middle of the column. */
        lv_obj_set_pos(home.time, 42, 169); lv_obj_set_width(home.time, 392); lv_obj_set_style_text_align(home.time, LV_TEXT_ALIGN_LEFT, 0);
        lv_obj_set_pos(home.date, 44, 125); lv_obj_set_width(home.date, 380); lv_obj_set_style_text_align(home.date, LV_TEXT_ALIGN_LEFT, 0);
        lv_obj_set_style_text_color(home.date, lv_color_hex(HOME_INK), 0);
        create_week(44, 275, 292);
    }
    memset(home.last_quotes, UINT8_MAX, sizeof(home.last_quotes));
    home.activity_state = BUDDY_MASCOT_IDLE;
    home.activity_tick = home.frame_tick = lv_tick_get();
    home.activity_caption = random_caption(home.activity_state);
    home.greeting = label(home.page, home.activity_caption, 20, 400, 415, &buddy_language_font_20, HOME_INK);
    lv_obj_set_height(home.greeting, 31);
    lv_obj_set_style_text_align(home.greeting, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_t *seam = plain(home.page, 441, 60, 1, 358);
    lv_obj_set_style_bg_color(seam, lv_color_hex(HOME_SEAM), 0); lv_obj_set_style_bg_opa(seam, LV_OPA_COVER, 0);
    /* Square looks set the shortcuts on solid blocks, so no seam is needed between the halves. */
    if (buddy_theme.square) lv_obj_add_flag(seam, LV_OBJ_FLAG_HIDDEN);
    /* Inside a case the Wi-Fi mark steps in from the frame. */
    home.wifi = buddy_theme_case() ? plain(home.page, 734, 14, 38, 32) : plain(home.page, 744, 9, 38, 32);
    lv_obj_add_event_cb(home.wifi, draw_wifi, LV_EVENT_DRAW_MAIN, NULL);
    /* The smallest screen uses slimmer rows so three shortcuts fit a view. */
    const bool tiny = BOARD_DISPLAY_HEIGHT < 400, square = buddy_theme.square;
    /* Square looks set each shortcut on a solid block, its icon inset from the block's edge. */
    const int inset = square ? (tiny ? 4 : 6) : 0;
    const int icon_box = tiny ? 44 : 66, text_x = (tiny ? 58 : 82) + inset;
    /* Blocks end on the page's usual right margin, clear of the case. */
    const int row_w = square ? 308 : 316, text_w = square ? row_w - text_x - inset : 234;
    /* A row for every other app that fits this screen, in the order of their numbers. */
    for (unsigned app = 0; app < BUDDY_APPS_MAX; ++app) {
        const buddy_app_def_t *def = buddy_apps_find(app);
        if (!def || (def->flags & BUDDY_APP_ALWAYS) || !buddy_apps_fits(def)) continue;
        lv_obj_t *row = plain(home.page, 464, 67, row_w, 78); home.rows[app] = row;
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE); lv_obj_set_style_radius(row, buddy_theme_round(10), 0);
        if (square) { lv_obj_set_style_bg_color(row, lv_color_hex(BUDDY_COLOR_SURFACE), 0); lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0); }
        lv_obj_set_style_bg_color(row, lv_color_hex(BUDDY_COLOR_PRESSED), LV_STATE_PRESSED); lv_obj_set_style_bg_opa(row, LV_OPA_COVER, LV_STATE_PRESSED);
        lv_obj_add_event_cb(row, open_app, LV_EVENT_CLICKED, (void *)(uintptr_t)app);
        lv_obj_t *icon = plain(row, inset, tiny ? 7 : 2, icon_box, icon_box);
        lv_obj_set_style_border_width(icon, square ? 0 : 1, 0); lv_obj_set_style_border_color(icon, lv_color_hex(HOME_SEAM), 0); lv_obj_set_style_radius(icon, buddy_theme_round(tiny ? 10 : 12), 0);
        if (def->home_icon) {
            lv_obj_t *live = def->home_icon(icon, icon_box);
            if (live && home.live_count < sizeof(home.live_icons) / sizeof(home.live_icons[0])) home.live_icons[home.live_count++] = live;
        } else if (tiny) buddy_app_icon_create(icon, (buddy_app_t)app, 6, 6, 32);
        else buddy_app_icon_create(icon,(buddy_app_t)app,5,5,56);
        home.titles[app] = label(row, buddy_app_title(def, false), text_x, tiny ? 6 : 4, text_w, &buddy_language_font_24, HOME_INK);
        home.statuses[app] = label(row, BT(BT_WAITING), text_x, tiny ? 32 : 38, text_w, &buddy_language_font_20, HOME_SECONDARY);
        lv_obj_set_height(home.statuses[app], tiny ? 20 : 27);
        if (!crab && !square) {
            /* Hairlines separate the shortcuts instead of the crab's open spacing. */
            lv_obj_add_flag(row, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
            home.lines[app] = plain(row, text_x, 0, 234, 1);
            lv_obj_set_style_bg_color(home.lines[app], lv_color_hex(HOME_SEAM), 0); lv_obj_set_style_bg_opa(home.lines[app], LV_OPA_COVER, 0);
            lv_obj_align(home.lines[app], LV_ALIGN_BOTTOM_LEFT, text_x, tiny ? 3 : 6);
        }
    }
    if(BOARD_DISPLAY_WIDTH<800){
        int w=BOARD_DISPLAY_WIDTH;bool tiny=BOARD_DISPLAY_HEIGHT<400;
        lv_obj_add_flag(home.page,LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_CLICKABLE);lv_obj_set_scroll_dir(home.page,LV_DIR_VER);
        lv_obj_set_style_bg_color(home.page,lv_color_hex(HOME_ACCENT),LV_PART_SCROLLBAR);lv_obj_set_style_width(home.page,3,LV_PART_SCROLLBAR);
        lv_obj_set_pos(home.time,12,30);lv_obj_set_width(home.time,260);lv_obj_set_style_text_font(home.time,&buddy_language_font_48,0);
        lv_obj_set_pos(home.date,12,96);lv_obj_set_width(home.date,260);lv_obj_set_style_text_font(home.date,&buddy_language_font_16,0);
        if(crab){lv_obj_set_pos(home.crab,w-CRAB_SIZE-12,HOME_CRAB_Y);lv_obj_set_pos(pet,w-CRAB_SIZE-12,0);lv_obj_set_size(pet,CRAB_SIZE,CRAB_SIZE);}
        else if(tiny){
            /* The first view is the clock alone, centred: the date, large numerals and the week.
             * The shortcuts wait one swipe below. */
            lv_obj_set_style_text_font(home.time,&buddy_clock_font,0);lv_obj_set_style_text_align(home.time,LV_TEXT_ALIGN_CENTER,0);
            lv_obj_set_pos(home.time,12,64);lv_obj_set_width(home.time,w-24);
            lv_obj_set_style_text_align(home.date,LV_TEXT_ALIGN_CENTER,0);lv_obj_set_pos(home.date,12,28);lv_obj_set_width(home.date,w-24);
            place_week(40,148,w-80,&buddy_language_font_14);
            home.rows_top=BOARD_DISPLAY_HEIGHT-44+4;}
        else{/* Square screens keep the full clock face. */
            lv_obj_set_style_text_font(home.time,&buddy_clock_font,0);
            lv_obj_set_pos(home.time,12,56);lv_obj_set_width(home.time,w-24);lv_obj_set_pos(home.date,12,18);lv_obj_set_style_text_font(home.date,&buddy_language_font_20,0);lv_obj_set_width(home.date,w-24);
            place_week(12,137,w-24,&buddy_language_font_16);
            home.rows_top=196;}
        lv_obj_set_pos(home.greeting,12,190);lv_obj_set_width(home.greeting,w-24);lv_obj_set_height(home.greeting,30);lv_obj_set_style_text_font(home.greeting,&buddy_language_font_16,0);
        lv_obj_add_flag(seam,LV_OBJ_FLAG_HIDDEN);lv_obj_add_flag(home.wifi,LV_OBJ_FLAG_HIDDEN);
        int text_w=tiny?w-24-text_x-8:w-110;
        for(unsigned app=0;app<BUDDY_APPS_MAX;++app)if(home.rows[app]){lv_obj_set_x(home.rows[app],12);lv_obj_set_width(home.rows[app],w-24);lv_obj_set_width(home.titles[app],text_w);lv_obj_set_style_text_font(home.titles[app],&buddy_language_font_20,0);lv_obj_set_width(home.statuses[app],text_w);lv_obj_set_style_text_font(home.statuses[app],tiny?&buddy_language_font_14:&buddy_language_font_16,0);if(home.lines[app])lv_obj_set_width(home.lines[app],w-24-text_x);}
        if(tiny){
            /* Scrolling settles on a shortcut row, or back on the clock: never half a row. The padding
             * lets the last three rows reach the top of the view, and the end mark gives even one
             * shortcut a whole view of its own. */
            for(uint32_t i=0;i<lv_obj_get_child_cnt(home.page);++i)lv_obj_clear_flag(lv_obj_get_child(home.page,i),LV_OBJ_FLAG_SNAPPABLE);
            lv_obj_t *start=plain(home.page,0,0,2,2);lv_obj_add_flag(start,LV_OBJ_FLAG_SNAPPABLE);
            home.rows_end=plain(home.page,0,home.rows_top+BOARD_DISPLAY_HEIGHT-44-2,2,2);lv_obj_clear_flag(home.rows_end,LV_OBJ_FLAG_SNAPPABLE);
            for(unsigned app=0;app<BUDDY_APPS_MAX;++app)if(home.rows[app])lv_obj_add_flag(home.rows[app],LV_OBJ_FLAG_SNAPPABLE);
            lv_obj_set_scroll_snap_y(home.page,LV_SCROLL_SNAP_START);lv_obj_set_style_pad_bottom(home.page,10,0);
        }
    }
    if (!crab) lv_obj_add_flag(home.greeting, LV_OBJ_FLAG_HIDDEN);
    buddy_theme_numerals(home.time);
    buddy_settings_t settings = buddy_settings_get(); buddy_home_apply_settings(&settings);
    buddy_home_tick();
    return home.page;
}

/* Local time, or false before the clock has been set. */
static bool local_now(struct tm *local)
{
    time_t now = time(NULL);
    if (now < 1700000000) return false;
    localtime_r(&now, local);
    return true;
}

/* Reads the shell's state and asks every app for its row's status. */
void buddy_home_refresh(void)
{
    if (!home.page) return;
    const buddy_app_env_t *env = buddy_ui_env();
    const bool connected = buddy_ui_pc_fresh();
    const buddy_stats_t *stats = env->have_stats ? env->stats : NULL;
    const bool wifi = env->connection == BUDDY_WIFI_READY || env->connection == BUDDY_PC_CONNECTED ||
        (env->connection == BUDDY_PC_OFFLINE && env->ip[0]);
    const char *time = env->time_text, *date = env->date_text;
    home.connected = connected;
    home.codex_working = connected && stats && ((stats->codex.activity.available &&
        !stats->codex.activity.stale && stats->codex.activity.working_count > 0) ||
        (stats->claude.activity.available && !stats->claude.activity.stale && stats->claude.activity.working_count > 0));
    bool music_open = connected && stats && stats->music.running;
    if (home.music_open != music_open) {
        home.music_open = music_open;
        home.activity_tick = home.frame_tick = lv_tick_get();
        if (music_open) home.music_caption = random_caption(BUDDY_MASCOT_MUSIC);
        if (!home.reacting) show_activity_caption();
    }
    if (home.wifi_ready != wifi) { home.wifi_ready = wifi; lv_obj_invalidate(home.wifi); }
    set_text(home.time, time); if (!home.week) set_text(home.date, date);
    char value[80];
    for (unsigned app = 0; app < BUDDY_APPS_MAX; ++app) {
        const buddy_app_def_t *def = home.statuses[app] ? buddy_apps_find(app) : NULL;
        if (def && def->status) set_text(home.statuses[app], def->status(value, sizeof(value), true));
        if (def && def->title) set_text(home.titles[app], def->title(false));
    }
    for (unsigned i = 0; i < home.live_count; ++i) lv_obj_invalidate(home.live_icons[i]);
    if (!home.week) return;
    /* The week strip names the day, so the date above it keeps only the day and month. */
    struct tm local;
    if (!local_now(&local)) {
        set_text(home.date, date); lv_obj_add_flag(home.week, LV_OBJ_FLAG_HIDDEN); home.week_today = -1;
        return;
    }
    /* There is room for the whole month; Polish uses its date form ("12 października"). */
    static const buddy_text_key_t months[] = { BT_MONTH_LONG_0, BT_MONTH_LONG_1, BT_MONTH_LONG_2, BT_MONTH_LONG_3,
        BT_MONTH_LONG_4, BT_MONTH_LONG_5, BT_MONTH_LONG_6, BT_MONTH_LONG_7, BT_MONTH_LONG_8, BT_MONTH_LONG_9,
        BT_MONTH_LONG_10, BT_MONTH_LONG_11 };
    snprintf(value, sizeof(value), BT(BT_DAY_MONTH), local.tm_mday, BT(months[local.tm_mon % 12]));
    if (!buddy_settings_get().use_24h) {
        size_t used = strlen(value);
        snprintf(value + used, sizeof(value) - used, " / %s", BT(local.tm_hour < 12 ? BT_AM : BT_PM));
    }
    set_text(home.date, value);
    lv_obj_clear_flag(home.week, LV_OBJ_FLAG_HIDDEN);
    int today = (local.tm_wday + 6) % 7;
    if (today == home.week_today) return;
    home.week_today = today;
    for (int i = 0; i < 7; ++i)
        lv_obj_set_style_text_color(home.week_days[i], lv_color_hex(i == today ? HOME_INK : HOME_SECONDARY), 0);
    lv_obj_update_layout(home.week);
    lv_obj_set_x(home.week_mark, lv_obj_get_x(home.week_days[today]));
    lv_obj_set_width(home.week_mark, lv_obj_get_width(home.week_days[today]));
}

void buddy_home_apply_settings(const buddy_settings_t *settings)
{
    if (!home.page) return;
    for (unsigned app = 0; app < BUDDY_APPS_MAX; ++app) if (home.rows[app]) lv_obj_add_flag(home.rows[app], LV_OBJ_FLAG_HIDDEN);
    lv_obj_t *last = NULL;
    const bool tiny = BOARD_DISPLAY_HEIGHT < 400;
    int shown = 0;
    for (unsigned i = 0; i < settings->home_count; ++i) {
        /* Keys of apps this display does not have are kept in settings but have no row. */
        const buddy_app_def_t *def = buddy_apps_find_key(settings->home_order[i]);
        if (!def || def->id >= BUDDY_APPS_MAX || !home.rows[def->id] || (def->flags & BUDDY_APP_ALWAYS) || !buddy_settings_app_on(settings, def->key)) continue;
        unsigned app = def->id;
        lv_obj_t *row = home.rows[app];
        /* The smallest screen packs the rows it shows, 64 px apart. */
        lv_obj_set_y(row,tiny?(home.rows_top?home.rows_top:132)+shown*64:BOARD_DISPLAY_WIDTH<800?(home.rows_top?home.rows_top:228)+(int)i*76:(settings->home_count > 4 ? 49 + (int)i * 76 : 67 + (int)i * 89));
        lv_obj_set_height(row, tiny ? 58 : settings->home_count > 4 ? 70 : 78);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_HIDDEN);
        if (home.lines[app]) { lv_obj_clear_flag(home.lines[app], LV_OBJ_FLAG_HIDDEN); last = home.lines[app]; }
        ++shown;
    }
    if (last) lv_obj_add_flag(last, LV_OBJ_FLAG_HIDDEN);
    /* A view holds three rows, so only the first row and rows with two more below them are places
     * to settle. Without shortcuts there is nothing below the clock to scroll to. */
    if (tiny) {
        if (home.rows_end) { if (shown) lv_obj_clear_flag(home.rows_end, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(home.rows_end, LV_OBJ_FLAG_HIDDEN); }
        for (unsigned app = 0; app < BUDDY_APPS_MAX; ++app) if (home.rows[app]) {
            int row = (lv_obj_get_y(home.rows[app]) - home.rows_top) / 64;
            if (!lv_obj_has_flag(home.rows[app], LV_OBJ_FLAG_HIDDEN) && (row == 0 || row <= shown - 3)) lv_obj_add_flag(home.rows[app], LV_OBJ_FLAG_SNAPPABLE);
            else lv_obj_clear_flag(home.rows[app], LV_OBJ_FLAG_SNAPPABLE);
        }
    }
}

void buddy_home_tick(void)
{
    if (!home.page || !home.crab || lv_obj_has_flag(home.page, LV_OBJ_FLAG_HIDDEN)) return;
    uint32_t elapsed = lv_tick_elaps(home.reaction_tick);
    if (home.reacting && elapsed >= 4800) {
        home.reacting = false;
        show_activity_caption();
    }
    if (!home.reacting && lv_tick_elaps(home.activity_tick) >= HOME_ACTIVITY_MS) choose_activity();
    unsigned frame = ((home.reacting ? elapsed : lv_tick_elaps(home.frame_tick)) / BUDDY_MASCOT_FRAME_MS) % BUDDY_MASCOT_FRAME_COUNT;
    buddy_mascot_state_t state = home.reacting ? BUDDY_MASCOT_HAPPY :
        home.music_open ? BUDDY_MASCOT_MUSIC : home.activity_state;
    /* Sleeping/thinking contain bubbles above the crab. Keep every supplied
     * frame below the date and above the caption without changing its pixels. */
    if (!home.reacting) {
        int y = BOARD_DISPLAY_WIDTH<800?HOME_CRAB_Y:(state == BUDDY_MASCOT_SLEEPING ? 135 : state == BUDDY_MASCOT_THINKING ? 129 : 117);
        if (lv_obj_get_y(home.crab) != y) lv_obj_set_y(home.crab, y);
    }
    const lv_img_dsc_t *source = &buddy_mascot_frames[state][frame];
    if (!home.pixels) { lv_img_set_src(home.crab, source); return; }
    memcpy(home.pixels, source->data, 64);
    for (unsigned y = 0; y < 48; ++y) {
        uint8_t *row = home.pixels + 64 + y * CRAB_SCALE * (CRAB_SIZE / 2);
        for (unsigned x = 0; x < 48; ++x) {
            unsigned pair = source->data[64 + y * 24 + x / 2];
            unsigned pixel = x % 2 ? pair & 15 : pair >> 4;
            for (unsigned s = 0; s < CRAB_SCALE / 2; ++s) row[x * (CRAB_SCALE / 2) + s] = (pixel << 4) | pixel;
        }
        for (unsigned s = 1; s < CRAB_SCALE; ++s) memcpy(row + s * (CRAB_SIZE / 2), row, CRAB_SIZE / 2);
    }
    lv_img_cache_invalidate_src(&home.frame); lv_img_set_src(home.crab, &home.frame); lv_obj_invalidate(home.crab);
}

/* ---- Home's entry: the shell's own home base, always on ---- */
static lv_obj_t *create(lv_obj_t *screen) { return buddy_home_create(screen); }
static void show(bool shown) { kit_visible(home.page, shown); }
static void settings(const buddy_settings_t *settings, bool enabled) { (void)enabled; buddy_home_apply_settings(settings); buddy_home_refresh(); }
static void weather_changed(const buddy_weather_t *weather) { (void)weather; buddy_home_refresh(); }
static void animate(void) { buddy_home_tick(); }
static const char *status(char *buffer, size_t size, bool home_row) { (void)buffer; (void)size; (void)home_row; return BT(BT_YOUR_APPS_AND_YOUR_CRAB); }
/* The shell's crab idles on Home; Home's own crab keeps its moods. */
static buddy_mascot_state_t mascot(void) { return BUDDY_MASCOT_IDLE; }
/* The firmware's version, only when asked to in the PC app. */
static unsigned footer(char *buffer, size_t size, bool chip)
{
    (void)chip;
    if (buddy_ui_env()->settings->show_version) snprintf(buffer, size, BT(BT_CLAWPAL_VERSION), esp_app_get_description()->version);
    return BUDDY_FOOTER_SHORT;
}

static void icon(buddy_icon_pen_t *pen)
{
    buddy_icon_line(pen, 12, 45, 50, 13); buddy_icon_line(pen, 50, 13, 88, 45); buddy_icon_line(pen, 23, 38, 23, 85); buddy_icon_line(pen, 77, 38, 77, 85);
    buddy_icon_line(pen, 23, 85, 77, 85); buddy_icon_line(pen, 43, 85, 43, 60); buddy_icon_line(pen, 43, 60, 59, 60); buddy_icon_line(pen, 59, 60, 59, 85);
}

const buddy_app_def_t buddy_home_app = {
    .id = BUDDY_APP_HOME, .key = "home",
    .name = BT_HOME, .short_name = BT_HOME, .description = BT_YOUR_BUDDY_AT_A_GLANCE,
    .sizes = BUDDY_APP_SIZE_ALL, .flags = BUDDY_APP_ALWAYS | BUDDY_APP_YIELDS | BUDDY_APP_OFFLINE,
    .icon = icon,
    .create = create, .show = show, .settings = settings, .time_changed = buddy_home_refresh, .weather_changed = weather_changed,
    .animate = animate, .status = status, .mascot = mascot, .footer = footer,
};
