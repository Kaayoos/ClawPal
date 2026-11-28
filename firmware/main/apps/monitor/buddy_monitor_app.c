/* PC Monitor: the paired PC's CPU, GPU, memory and network with a minute of history, the game
 * running and its frame rate, the connection's details, and the setup and offline screens. */
#include "buddy_app.h"
#include "buddy_ui_kit.h"
#include "buddy_theme.h"
#include "buddy_language_fonts.h"
#include "buddy_ui_motion.h"
#include "buddy_monitor_scene.h"
#include "buddy_monitor_app.h"
#include "board.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

#define C_BG       BUDDY_COLOR_BG
#define C_PRESSED  BUDDY_COLOR_PRESSED
#define C_TEXT     BUDDY_COLOR_TEXT
#define C_MUTED    BUDDY_COLOR_MUTED
#define C_RULE     BUDDY_COLOR_RULE
#define C_ACCENT   BUDDY_COLOR_ACCENT
#define C_WARNING  BUDDY_COLOR_WARNING
#define HISTORY_POINTS 60

/* A tappable CPU or GPU card: load, temperature and model name. The pixel PC beside the cards
 * shows them at work; a compact card writes the load as a percentage and leaves out the rest. */
typedef struct {
    lv_obj_t *button;
    lv_obj_t *name;
    bool compact;
    lv_obj_t *usage;
    lv_obj_t *usage_caption;
    lv_obj_t *temperature;
    lv_obj_t *temperature_caption;
    lv_obj_t *model;
} channel_t;

static struct {
    lv_obj_t *monitor_header, *monitor_title, *mascot, *host, *clock, *date, *dot, *status;
    /* Now playing, a tap away from Media, while the Monitor is open. */
    lv_obj_t *music_link, *music_link_title, *music_link_bars[3];
    lv_obj_t *overview, *details, *empty;
    lv_obj_t *game_panel, *game_title, *game_fps, *game_status;
    lv_obj_t *memory, *memory_percent, *vram, *vram_note;
    lv_obj_t *tiles[3], *tile_names[3], *memory_bar, *vram_bar, *net_captions[2], *chart_card, *chart_range, *game_fps_unit;
    lv_obj_t *rx, *tx;
    lv_obj_t *chart, *chart_title, *chart_time;
    lv_chart_series_t *cpu_series, *gpu_series;
    lv_obj_t *empty_title, *empty_body, *empty_network;
    lv_obj_t *detail_cpu, *detail_gpu, *detail_uptime;
    lv_obj_t *detail_ssid, *detail_ip, *detail_state, *detail_message;
    channel_t cpu, gpu;
    bool details_visible, gpu_selected, fresh_sample, music_link_shown;
} mo;

static void music_link_clicked(lv_event_t *event)
{
    (void)event;
    buddy_ui_select_app(BUDDY_APP_MUSIC);
}

static void refresh_game(void)
{
    if (!mo.game_panel) return;
    bool active = buddy_ui_pc_fresh() && buddy_ui_env()->stats->game.active;
    kit_visible(mo.game_panel, active);
    if (!active) return;
    kit_set_label(mo.game_title, buddy_ui_env()->stats->game.name);
    char fps[24];
    if (isfinite(buddy_ui_env()->stats->game.fps)) snprintf(fps, sizeof(fps), "%.0f", buddy_ui_env()->stats->game.fps);
    else snprintf(fps, sizeof(fps), "--");
    kit_set_label(mo.game_fps, fps);
    kit_set_label(mo.game_status, isfinite(buddy_ui_env()->stats->game.fps) ? BT(BT_GAME_ACTIVITY_LIVE_FRAME_RATE) :
        strcmp(buddy_ui_env()->stats->game.status, "measuring") == 0 ? BT(BT_GAME_ACTIVITY_MEASURING_FPS) : BT(BT_GAME_ACTIVITY_FPS_UNAVAILABLE));
}

static const char *connection_name(void)
{
    switch (buddy_ui_env()->connection) {
    case BUDDY_WIFI_CONNECTING: return BT(BT_JOINING_WI_FI);
    case BUDDY_WIFI_READY: return BT(BT_WAITING_FOR_PC);
    case BUDDY_PC_CONNECTED: return buddy_ui_env()->pc_away ? BT(BT_PC_AWAY) : BT(BT_CONNECTED);
    case BUDDY_PC_OFFLINE: return buddy_ui_env()->pc_away ? BT(BT_PC_AWAY) : BT(BT_PC_OFFLINE);
    case BUDDY_PROVISIONING: return BT(BT_SETUP_NEEDED);
    default: return BT(BT_CONNECTING);
    }
}

static void select_channel(bool gpu)
{
    mo.gpu_selected = gpu;
    /* The selected card wears an accent outline and drives the history chart. */
    lv_obj_set_style_border_opa(mo.cpu.button, gpu ? LV_OPA_TRANSP : LV_OPA_COVER, 0);
    lv_obj_set_style_border_opa(mo.gpu.button, gpu ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    lv_obj_set_style_text_color(mo.cpu.name, kit_color(gpu ? C_TEXT : C_ACCENT), 0);
    lv_obj_set_style_text_color(mo.gpu.name, kit_color(gpu ? C_ACCENT : C_TEXT), 0);
    lv_chart_hide_series(mo.chart, mo.cpu_series, gpu);
    lv_chart_hide_series(mo.chart, mo.gpu_series, !gpu);
    lv_label_set_text(mo.chart_title, gpu ? BT(BT_GPU_LOAD_60_SECONDS) : BT(BT_CPU_LOAD_60_SECONDS));
}

static void channel_clicked(lv_event_t *event)
{
    select_channel(lv_event_get_user_data(event) != NULL);
}

static void create_channel(channel_t *channel, const char *name, bool gpu)
{
    channel->button = kit_surface_card(mo.overview, 16);
    lv_obj_add_flag(channel->button, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(channel->button, kit_color(C_PRESSED), LV_STATE_PRESSED);
    lv_obj_set_style_border_color(channel->button, kit_color(C_ACCENT), 0);
    lv_obj_set_style_border_width(channel->button, buddy_theme.border_w, 0);
    lv_obj_set_style_border_opa(channel->button, LV_OPA_TRANSP, 0);
    /* Square looks mark the chosen card with an orange bar along its foot instead of an outline. */
    if (buddy_theme.square) lv_obj_set_style_border_side(channel->button, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_add_event_cb(channel->button, channel_clicked, LV_EVENT_CLICKED, gpu ? (void *)1 : NULL);
    channel->name = kit_text(channel->button, name, 0, 0, 100, &buddy_language_font_20, C_TEXT);
    channel->usage = kit_text(channel->button, "--", 0, 0, 100, &buddy_language_font_32, C_TEXT);
    channel->usage_caption = kit_text(channel->button, BT(BT_LOAD), 0, 0, 100, &buddy_language_font_14, C_MUTED);
    channel->temperature = kit_text(channel->button, "--", 0, 0, 100, &buddy_language_font_32, C_TEXT);
    channel->temperature_caption = kit_text(channel->button, BT(BT_TEMPERATURE), 0, 0, 100, &buddy_language_font_14, C_MUTED);
    channel->model = kit_text(channel->button, BT(BT_WAITING_FOR_SENSORS), 0, 0, 100, &buddy_language_font_14, C_MUTED);
}

/* Card interior: the name, then load and temperature side by side with their captions, and the
 * model along the foot when the card is tall enough (Details always names it). A card under
 * 110 pixels keeps the name and the two numbers only. */
static void channel_layout(channel_t *channel, int x, int y, int width, int height, const lv_font_t *font)
{
    lv_obj_set_pos(channel->button, x, y);
    lv_obj_set_size(channel->button, width, height);
    channel->compact = height < 110;
    int pad = channel->compact ? 12 : 16, column = (width - 2 * pad) / 2, number_h = lv_font_get_line_height(font);
    int number_y = channel->compact ? 32 : 44;
    lv_obj_set_pos(channel->name, pad, channel->compact ? 6 : 12);
    lv_obj_set_size(channel->name, width - 2 * pad, 26);
    lv_obj_t *numbers[] = { channel->usage, channel->temperature }, *captions[] = { channel->usage_caption, channel->temperature_caption };
    for (unsigned i = 0; i < 2; ++i) {
        lv_obj_set_style_text_font(numbers[i], font, 0);
        lv_obj_set_pos(numbers[i], pad + (int)i * column, number_y);
        lv_obj_set_size(numbers[i], column - 8, number_h);
        lv_obj_set_pos(captions[i], pad + (int)i * column, number_y + number_h);
        lv_obj_set_size(captions[i], column - 8, 20);
        kit_visible(captions[i], !channel->compact);
    }
    kit_visible(channel->model, height >= 140);
    lv_obj_set_pos(channel->model, pad, height - pad - 20);
    lv_obj_set_size(channel->model, width - 2 * pad, 20);
}

static lv_obj_t *meter_bar(lv_obj_t *parent)
{
    lv_obj_t *bar = kit_progress_bar(parent, 0, 0, 10);
    lv_obj_set_style_radius(bar, buddy_theme_round(LV_RADIUS_CIRCLE), LV_PART_MAIN);
    lv_obj_set_style_radius(bar, buddy_theme_round(LV_RADIUS_CIRCLE), LV_PART_INDICATOR);
    lv_bar_set_range(bar, 0, 100);
    return bar;
}

/* Memory, GPU memory and network tiles: name, reading, and a usage bar or rates. */
static void tile_layout(unsigned i, int x, int y, int width, int height)
{
    lv_obj_set_pos(mo.tiles[i], x, y);
    lv_obj_set_size(mo.tiles[i], width, height);
    lv_obj_set_pos(mo.tile_names[i], 14, 12);
    lv_obj_set_size(mo.tile_names[i], i == 2 ? width - 28 : width - 28 - 92, 20);
    if (i == 2) {
        int row = (height - 34 - 8) / 2;
        for (unsigned k = 0; k < 2; ++k) {
            lv_obj_t *value = k ? mo.tx : mo.rx;
            lv_obj_set_pos(mo.net_captions[k], 14, 38 + (int)k * row + 4);
            lv_obj_set_size(mo.net_captions[k], 80, 20);
            lv_obj_set_pos(value, 94, 38 + (int)k * row);
            lv_obj_set_size(value, width - 108, 26);
        }
        return;
    }
    lv_obj_t *note = i ? mo.vram_note : mo.memory_percent, *value = i ? mo.vram : mo.memory, *bar = i ? mo.vram_bar : mo.memory_bar;
    lv_obj_set_pos(note, width - 14 - 88, 12);
    lv_obj_set_size(note, 88, 20);
    lv_obj_set_pos(value, 14, 34);
    lv_obj_set_size(value, width - 28, 32);
    lv_obj_set_pos(bar, 14, height - 20);
    lv_obj_set_size(bar, width - 28, 6);
}

/* The history chart and the game panel share one card. */
static void chart_layout(int x, int y, int width, int height)
{
    lv_obj_t *cards[] = { mo.chart_card, mo.game_panel };
    for (unsigned i = 0; i < 2; ++i) {
        lv_obj_set_pos(cards[i], x, y);
        lv_obj_set_size(cards[i], width, height);
    }
    lv_obj_set_pos(mo.chart_title, 14, 10);
    lv_obj_set_size(mo.chart_title, width - 28 - 110, 20);
    lv_obj_set_pos(mo.chart_range, width - 14 - 110, 10);
    lv_obj_set_pos(mo.chart, 14, 34);
    lv_obj_set_size(mo.chart, width - 28, height - 44);
    lv_obj_set_pos(mo.game_title, 14, 10);
    lv_obj_set_size(mo.game_title, width - 28 - 150, 27);
    lv_obj_set_pos(mo.game_status, 14, height - 30);
    lv_obj_set_size(mo.game_status, width - 28 - 150, 20);
    lv_obj_set_pos(mo.game_fps, width - 14 - 150, (height - 70) / 2);
    lv_obj_set_pos(mo.game_fps_unit, width - 14 - 150, (height - 70) / 2 + 52);
}

static lv_coord_t history_value(float value)
{
    if (!isfinite(value) || value < 0) return LV_CHART_POINT_NONE;
    return (lv_coord_t)lroundf(fminf(value, 100));
}

static void create_details(lv_obj_t *screen)
{
    mo.details = kit_box(screen, 28, 105, 744, 314);
    kit_text(mo.details, BT(BT_YOUR_PC), 0, 0, 435, &buddy_language_font_24, C_TEXT);
    kit_text(mo.details, BT(BT_CPU), 0, 47, 430, &buddy_language_font_14, C_MUTED);
    mo.detail_cpu = kit_text(mo.details, BT(BT_WAITING_FOR_READINGS), 0, 69, 424, &buddy_language_font_16, C_TEXT);
    lv_obj_set_height(mo.detail_cpu, 43);
    kit_text(mo.details, BT(BT_GPU), 0, 126, 430, &buddy_language_font_14, C_MUTED);
    mo.detail_gpu = kit_text(mo.details, BT(BT_WAITING_FOR_READINGS), 0, 148, 424, &buddy_language_font_16, C_TEXT);
    lv_obj_set_height(mo.detail_gpu, 43);
    kit_text(mo.details, BT(BT_PC_UPTIME), 0, 207, 210, &buddy_language_font_14, C_MUTED);
    mo.detail_uptime = kit_text(mo.details, "--", 0, 232, 420, &buddy_language_font_24, C_TEXT);
    kit_rule(mo.details, 461, 0, 1, 295);
    kit_text(mo.details, BT(BT_CONNECTION), 490, 0, 254, &buddy_language_font_24, C_TEXT);
    kit_text(mo.details, BT(BT_WI_FI_NETWORK), 490, 47, 254, &buddy_language_font_14, C_MUTED);
    mo.detail_ssid = kit_text(mo.details, BT(BT_NOT_CONFIGURED), 490, 69, 254, &buddy_language_font_16, C_TEXT);
    lv_obj_set_height(mo.detail_ssid, 43);
    kit_text(mo.details, BT(BT_BUDDY_S_ADDRESS), 490, 126, 254, &buddy_language_font_14, C_MUTED);
    mo.detail_ip = kit_text(mo.details, BT(BT_NOT_ASSIGNED), 490, 148, 254, &buddy_language_font_16, C_TEXT);
    mo.detail_state = kit_text(mo.details, BT(BT_JOINING_WI_FI), 490, 204, 254, &buddy_language_font_20, C_WARNING);
    mo.detail_message = kit_text(mo.details, "", 490, 238, 254, &buddy_language_font_14, C_MUTED);
    lv_obj_set_height(mo.detail_message, 65);
}

static void channel_reading(channel_t *channel, float usage, float temperature, const char *name)
{
    char buf[32];
    if (isfinite(usage) && usage >= 0) snprintf(buf, sizeof(buf), channel->compact ? "%.0f%%" : "%.0f", fminf(usage, 100));
    else snprintf(buf, sizeof(buf), "--");
    lv_label_set_text(channel->usage, buf);
    lv_obj_set_style_text_color(channel->usage,
        kit_color(buddy_ui_env()->connection != BUDDY_PC_CONNECTED ? C_MUTED : isfinite(usage) && usage >= 90 ? C_WARNING : C_TEXT), 0);
    if (isfinite(temperature)) snprintf(buf, sizeof(buf), "%.0f\xC2\xB0" "C", temperature);
    else snprintf(buf, sizeof(buf), "--");
    lv_label_set_text(channel->temperature, buf);
    lv_obj_set_style_text_color(channel->temperature,
        kit_color(buddy_ui_env()->connection != BUDDY_PC_CONNECTED ? C_MUTED :
              isfinite(temperature) && temperature >= 85 ? C_WARNING : C_TEXT), 0);
    lv_label_set_text(channel->model, name && name[0] ? name : BT(BT_SENSOR_UNAVAILABLE));
}

static void memory_reading(lv_obj_t *label, float used, float total)
{
    char buf[64];
    if (isfinite(used) && used >= 0 && isfinite(total) && total > 0)
        snprintf(buf, sizeof(buf), BT(BT_1F_0F_GB), used / 1024.f, total / 1024.f);
    else snprintf(buf, sizeof(buf), "--");
    lv_label_set_text(label, buf);
}

static void network_reading(lv_obj_t *label, double bytes_per_second)
{
    char buf[40];
    if (!isfinite(bytes_per_second) || bytes_per_second < 0) snprintf(buf, sizeof(buf), "--");
    else if (bytes_per_second >= 1e9) snprintf(buf, sizeof(buf), BT(BT_1F_GB_S), bytes_per_second / 1e9);
    else if (bytes_per_second >= 1e6) snprintf(buf, sizeof(buf), BT(BT_1F_MB_S), bytes_per_second / 1e6);
    else if (bytes_per_second >= 1e3) snprintf(buf, sizeof(buf), BT(BT_0F_KB_S), bytes_per_second / 1e3);
    else snprintf(buf, sizeof(buf), "%.0f B/s", bytes_per_second);
    lv_label_set_text(label, buf);
}

static lv_obj_t *create(lv_obj_t *screen)
{
    mo.monitor_header = kit_box(screen, 0, 0, 800, 85);
    mo.mascot = lv_img_create(mo.monitor_header);
    lv_img_set_antialias(mo.mascot, false);
    lv_obj_set_pos(mo.mascot, 28, 17);
    lv_obj_clear_flag(mo.mascot, LV_OBJ_FLAG_CLICKABLE);
    mo.monitor_title = kit_text(mo.monitor_header, BT(BT_PC_MONITOR), 88, 20, 380, &buddy_language_font_24, C_TEXT);
    mo.host = kit_text(mo.monitor_header, BT(BT_CLAWPAL), 89, 53, 400, &buddy_language_font_14, C_MUTED);
    mo.music_link = kit_box(mo.monitor_header, 282, 13, 234, 58);
    lv_obj_add_flag(mo.music_link, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_bg_color(mo.music_link, kit_color(C_PRESSED), 0);
    lv_obj_set_style_bg_opa(mo.music_link, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(mo.music_link, kit_color(C_RULE), LV_STATE_PRESSED);
    lv_obj_set_style_radius(mo.music_link, buddy_theme_round(8), 0);
    lv_obj_add_event_cb(mo.music_link, music_link_clicked, LV_EVENT_CLICKED, NULL);
    kit_text(mo.music_link, BT(BT_NOW_PLAYING), 39, 6, 180, &buddy_language_font_14, C_ACCENT);
    mo.music_link_title = kit_text(mo.music_link, BT(BT_MUSIC), 12, 29, 210, &buddy_language_font_20, C_TEXT);
    lv_obj_set_height(mo.music_link_title, 26);
    for (unsigned i = 0; i < 3; ++i) {
        mo.music_link_bars[i] = kit_box(mo.music_link, 13 + (int)i * 7, 14, 3, 8);
        lv_obj_set_style_bg_color(mo.music_link_bars[i], kit_color(C_ACCENT), 0);
        lv_obj_set_style_bg_opa(mo.music_link_bars[i], LV_OPA_COVER, 0);
    }
    mo.clock = kit_text(mo.monitor_header, "--:--", 530, 18, 110, &buddy_language_font_24, C_TEXT);
    lv_obj_set_style_text_align(mo.clock, LV_TEXT_ALIGN_RIGHT, 0);
    mo.date = kit_text(mo.monitor_header, "", 654, 24, 118, &buddy_language_font_14, C_MUTED);
    lv_obj_set_style_text_align(mo.date, LV_TEXT_ALIGN_RIGHT, 0);
    mo.dot = kit_box(mo.monitor_header, 581, 58, 6, 6);
    lv_obj_set_style_radius(mo.dot, buddy_theme_round(LV_RADIUS_CIRCLE), 0);
    lv_obj_set_style_bg_opa(mo.dot, LV_OPA_COVER, 0);
    mo.status = kit_text(mo.monitor_header, BT(BT_JOINING_WI_FI), 598, 52, 174, &buddy_language_font_14, C_WARNING);
    lv_obj_set_style_text_align(mo.status, LV_TEXT_ALIGN_RIGHT, 0);
    kit_rule(mo.monitor_header, 28, 84, 744, 1);

    mo.overview = kit_box(screen, 28, 96, 744, 340);
    /* The pixel PC stands on the page in the top row's first slot, the CPU and GPU cards after it. */
    buddy_monitor_scene_create(mo.overview);
    buddy_monitor_scene_place(2, 2, 4);
    create_channel(&mo.cpu, BT(BT_CPU), false);
    create_channel(&mo.gpu, BT(BT_GPU), true);
    channel_layout(&mo.cpu, 160, 0, 286, 148, &buddy_language_font_32);
    channel_layout(&mo.gpu, 458, 0, 286, 148, &buddy_language_font_32);
    const char *tile_names[] = { BT(BT_MEMORY), BT(BT_GPU_MEMORY), BT(BT_NETWORK) };
    for (unsigned i = 0; i < 3; ++i) {
        mo.tiles[i] = kit_surface_card(mo.overview, 14);
        mo.tile_names[i] = kit_text(mo.tiles[i], tile_names[i], 0, 0, 100, &buddy_language_font_14, C_MUTED);
    }
    mo.memory = kit_text(mo.tiles[0], "--", 0, 0, 100, &buddy_language_font_24, C_TEXT);
    mo.memory_percent = kit_text(mo.tiles[0], BT(BT_WAITING_FOR_READINGS), 0, 0, 100, &buddy_language_font_14, C_MUTED);
    lv_obj_set_style_text_align(mo.memory_percent, LV_TEXT_ALIGN_RIGHT, 0);
    mo.memory_bar = meter_bar(mo.tiles[0]);
    mo.vram = kit_text(mo.tiles[1], "--", 0, 0, 100, &buddy_language_font_24, C_TEXT);
    mo.vram_note = kit_text(mo.tiles[1], BT(BT_WAITING_FOR_READINGS), 0, 0, 100, &buddy_language_font_14, C_MUTED);
    lv_obj_set_style_text_align(mo.vram_note, LV_TEXT_ALIGN_RIGHT, 0);
    mo.vram_bar = meter_bar(mo.tiles[1]);
    mo.net_captions[0] = kit_text(mo.tiles[2], BT(BT_DOWN), 0, 0, 80, &buddy_language_font_14, C_MUTED);
    mo.net_captions[1] = kit_text(mo.tiles[2], BT(BT_UP), 0, 0, 80, &buddy_language_font_14, C_MUTED);
    mo.rx = kit_text(mo.tiles[2], "--", 0, 0, 100, &buddy_language_font_20, C_TEXT);
    mo.tx = kit_text(mo.tiles[2], "--", 0, 0, 100, &buddy_language_font_20, C_TEXT);
    lv_obj_set_style_text_align(mo.rx, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_style_text_align(mo.tx, LV_TEXT_ALIGN_RIGHT, 0);
    for (unsigned i = 0; i < 3; ++i) tile_layout(i, (int)i * 252, 160, 240, 96);

    mo.chart_card = kit_surface_card(mo.overview, 14);
    mo.chart_title = kit_text(mo.chart_card, BT(BT_CPU_LOAD_60_SECONDS), 0, 0, 100, &buddy_language_font_14, C_MUTED);
    mo.chart_range = kit_text(mo.chart_card, "0 - 100%", 0, 0, 110, &buddy_language_font_14, C_MUTED);
    lv_obj_set_style_text_align(mo.chart_range, LV_TEXT_ALIGN_RIGHT, 0);
    mo.chart = lv_chart_create(mo.chart_card);
    lv_obj_remove_style_all(mo.chart);
    lv_chart_set_type(mo.chart, LV_CHART_TYPE_LINE);
    lv_chart_set_range(mo.chart, LV_CHART_AXIS_PRIMARY_Y, 0, 100);
    lv_chart_set_point_count(mo.chart, HISTORY_POINTS);
    lv_chart_set_div_line_count(mo.chart, 2, 0);
    lv_obj_set_style_line_color(mo.chart, kit_color(C_RULE), LV_PART_MAIN);
    lv_obj_set_style_line_width(mo.chart, 1, LV_PART_MAIN);
    lv_obj_set_style_line_width(mo.chart, buddy_theme.chart_w, LV_PART_ITEMS);
    lv_obj_set_style_size(mo.chart, 0, LV_PART_INDICATOR);
    lv_obj_clear_flag(mo.chart, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    mo.cpu_series = lv_chart_add_series(mo.chart, kit_color(C_ACCENT), LV_CHART_AXIS_PRIMARY_Y);
    mo.gpu_series = lv_chart_add_series(mo.chart, kit_color(C_ACCENT), LV_CHART_AXIS_PRIMARY_Y);
    lv_chart_set_all_value(mo.chart, mo.cpu_series, LV_CHART_POINT_NONE);
    lv_chart_set_all_value(mo.chart, mo.gpu_series, LV_CHART_POINT_NONE);

    mo.game_panel = kit_surface_card(mo.overview, 14);
    mo.game_title = kit_text(mo.game_panel, "", 0, 0, 100, &buddy_language_font_20, C_TEXT);
    mo.game_status = kit_text(mo.game_panel, "", 0, 0, 100, &buddy_language_font_14, C_MUTED);
    mo.game_fps = kit_text(mo.game_panel, "--", 0, 0, 150, &buddy_language_font_48, C_ACCENT);
    lv_obj_set_style_text_align(mo.game_fps, LV_TEXT_ALIGN_RIGHT, 0);
    mo.game_fps_unit = kit_text(mo.game_panel, BT(BT_FPS), 0, 0, 150, &buddy_language_font_14, C_MUTED);
    lv_obj_set_style_text_align(mo.game_fps_unit, LV_TEXT_ALIGN_RIGHT, 0);
    chart_layout(0, 268, 744, 72);
    kit_visible(mo.game_panel, false);

    create_details(screen);
    mo.empty = kit_box(screen, 28, 111, 744, 306);
    mo.empty_title = kit_text(mo.empty, BT(BT_JOINING_YOUR_WI_FI), 0, 42, 736, &buddy_language_font_32, C_TEXT);
    mo.empty_body = kit_text(mo.empty, "", 0, 100, 710, &buddy_language_font_20, C_MUTED);
    lv_label_set_long_mode(mo.empty_body, LV_LABEL_LONG_WRAP);
    lv_obj_set_height(mo.empty_body, 123);
    mo.empty_network = kit_text(mo.empty, "", 0, 248, 736, &buddy_language_font_16, C_ACCENT);

    return mo.monitor_header;
}

#if BOARD_DISPLAY_WIDTH < 800
/* PC Monitor: title and connection on one line, then one view each: the pixel PC beside short CPU
 * and GPU cards, both memories, network and the history chart. */
static void tiny_monitor(void){
    int w=BOARD_DISPLAY_WIDTH,body=BOARD_DISPLAY_HEIGHT-44,W=w-24,top=36,view=body-top,card=view-10;
    kit_visible(mo.mascot,false);kit_small_text(mo.monitor_title,12,8,w-160,22,&buddy_language_font_16);
    kit_small_text(mo.status,w-148,10,136,20,&buddy_language_font_14);lv_obj_set_style_text_align(mo.status,LV_TEXT_ALIGN_RIGHT,0);
    kit_place(mo.overview,12,top,W,view);kit_scrollable(mo.overview);lv_obj_set_style_pad_bottom(mo.overview,10,0);
    int art=BUDDY_MONITOR_SCENE_CELLS*2,cards_x=art+12,half=(card-8)/2;
    buddy_monitor_scene_place(0,(card-art)/2,2);
    channel_layout(&mo.cpu,cards_x,0,W-cards_x,half,&buddy_language_font_24);
    channel_layout(&mo.gpu,cards_x,half+8,W-cards_x,half,&buddy_language_font_24);
    int tile=(card-8)/2;
    tile_layout(0,0,view,W,tile);tile_layout(1,0,view+tile+8,W,tile);
    for(int i=0;i<2;++i){lv_obj_t *value=i?mo.vram:mo.memory,*bar=i?mo.vram_bar:mo.memory_bar;
        lv_obj_set_y(value,30);lv_obj_set_height(value,26);lv_obj_set_style_text_font(value,&buddy_language_font_20,0);lv_obj_set_y(bar,tile-12);}
    tile_layout(2,0,2*view,W,card);chart_layout(0,3*view,W,card);
    lv_obj_t *stops[]={mo.cpu.button,mo.tiles[0],mo.tiles[2],mo.chart_card,mo.game_panel};
    kit_snap_views(mo.overview,stops,sizeof(stops)/sizeof(stops[0]));
}
#endif

static void layout(void)
{
#if BOARD_DISPLAY_WIDTH < 800
    int w=BOARD_DISPLAY_WIDTH,h=BOARD_DISPLAY_HEIGHT,body=h-44;bool tiny=h<400;
    lv_obj_t *pages[]={mo.empty,mo.details};
    for(unsigned i=0;i<sizeof(pages)/sizeof(pages[0]);++i){kit_place(pages[i],0,0,w,body);kit_scrollable(pages[i]);kit_fit_labels(pages[i],w);}
    kit_place(mo.monitor_header,0,0,w,52);lv_obj_set_pos(mo.mascot,4,0);
    kit_small_text(mo.monitor_title,60,7,w-72,26,&buddy_language_font_20);kit_visible(mo.host,false);kit_visible(mo.date,false);kit_visible(mo.dot,false);
    kit_small_text(mo.clock,w-112,10,100,24,&buddy_language_font_20);kit_visible(mo.clock,false);
    kit_small_text(mo.status,60,32,w-72,18,&buddy_language_font_14);lv_obj_set_style_text_align(mo.status,LV_TEXT_ALIGN_LEFT,0);
    kit_place(mo.music_link,w-150,0,146,48);kit_small_text(mo.music_link_title,8,23,130,22,&buddy_language_font_14);
    kit_small_text(lv_obj_get_child(mo.music_link,0),8,3,130,20,&buddy_language_font_14);
    for(int i=0;i<3;++i)kit_visible(mo.music_link_bars[i],false);
    int content=tiny?36:56;
    if(tiny)tiny_monitor();
    else{
        kit_place(mo.overview,12,56,w-24,body-56);kit_scrollable(mo.overview);
        // The pixel PC stands beside the stacked CPU and GPU cards; memory tiles pair up below.
        int W=w-24,ch=120,tile=96,art=BUDDY_MONITOR_SCENE_CELLS*3,cards_x=art+12;
        buddy_monitor_scene_place(0,(2*ch+10-art)/2,3);
        channel_layout(&mo.cpu,cards_x,0,W-cards_x,ch,&buddy_language_font_24);
        channel_layout(&mo.gpu,cards_x,ch+10,W-cards_x,ch,&buddy_language_font_24);
        int ty=2*ch+20;
        tile_layout(0,0,ty,(W-10)/2,tile);tile_layout(1,(W-10)/2+10,ty,(W-10)/2,tile);tile_layout(2,0,ty+tile+10,W,tile);ty+=2*(tile+10);
        chart_layout(0,ty,W,110);
    }
    // Details and provisioning messages remain readable by vertical scrolling.
    kit_place(mo.details,12,content,w-24,body-content);
    for(uint32_t i=0;i<lv_obj_get_child_cnt(mo.details);++i){lv_obj_t *o=lv_obj_get_child(mo.details,i);if(lv_obj_get_x(o)>=490){lv_obj_set_x(o,0);lv_obj_set_y(o,lv_obj_get_y(o)+290);}}
    kit_fit_labels(mo.details,w-24);
    for(uint32_t i=0;i<lv_obj_get_child_cnt(mo.details);++i){lv_obj_t *o=lv_obj_get_child(mo.details,i);if(lv_obj_check_type(o,&lv_label_class)){lv_obj_set_style_text_font(o,&buddy_language_font_16,0);}}
    kit_place(mo.empty,12,content,w-24,body-content);kit_small_text(mo.empty_title,0,12,w-24,70,&buddy_language_font_24);kit_small_text(mo.empty_body,0,90,w-24,170,&buddy_language_font_16);kit_small_text(mo.empty_network,0,275,w-24,54,&buddy_language_font_14);
#endif
}

static void theme(void)
{
    buddy_theme_numerals(mo.cpu.usage);
    buddy_theme_numerals(mo.gpu.usage);
    if (!buddy_theme_has_mascot()) {
        /* Without a crab the title and the PC's name take its place. */
        const bool compact = BOARD_DISPLAY_WIDTH < 800, tiny = BOARD_DISPLAY_HEIGHT < 400;
        kit_visible(mo.mascot, false);
        lv_obj_set_x(mo.monitor_title, compact ? 12 : 28);
        lv_obj_set_x(mo.host, compact ? 12 : 29);
        if (compact && !tiny) lv_obj_set_x(mo.status, 12);
    }
    /* The square screen's now-playing chip sits in the header's corner; keep it inside the frame. */
    if (buddy_theme_case() && BOARD_DISPLAY_WIDTH < 800 && BOARD_DISPLAY_HEIGHT >= 400)
        lv_obj_set_pos(mo.music_link, BOARD_DISPLAY_WIDTH - 150 - buddy_theme_frame(), buddy_theme_frame());
    lv_obj_t *headings[] = { mo.monitor_title, mo.clock, mo.memory, mo.vram };
    for (unsigned i = 0; i < sizeof(headings) / sizeof(headings[0]); ++i) buddy_theme_heading(headings[i]);
    select_channel(false);
}

/* Now playing in the header: there is no room for it on the smallest screen. */
static void refresh_activity(void)
{
    if (!mo.music_link) return;
    refresh_game();
    const buddy_app_env_t *env = buddy_ui_env();
    bool show = BOARD_DISPLAY_HEIGHT >= 400 && env->active_app == BUDDY_APP_MONITOR && !env->menu_open && !env->startup && buddy_ui_pc_fresh() &&
        buddy_ui_app_enabled(BUDDY_APP_MUSIC) && env->stats->music.running && env->stats->music.available && env->stats->music.playing;
    if (show != mo.music_link_shown) {
        mo.music_link_shown = show;
        kit_visible(mo.music_link, show);
        lv_obj_set_width(mo.monitor_title, BOARD_DISPLAY_HEIGHT<400 ? BOARD_DISPLAY_WIDTH-160 :
            BOARD_DISPLAY_WIDTH<800 ? (show?BOARD_DISPLAY_WIDTH-218:BOARD_DISPLAY_WIDTH-24) : (show ? 176 : 380));
        lv_obj_set_width(mo.host, BOARD_DISPLAY_WIDTH<800?BOARD_DISPLAY_WIDTH-72:(show ? 176 : 400));
        if (show) buddy_ui_motion_enter(mo.music_link, 6, 180, 0);
        else buddy_ui_motion_cancel(mo.music_link);
    }
    if (show) kit_set_label(mo.music_link_title,
        env->stats->music.title[0] ? env->stats->music.title : BT(BT_MUSIC));
}

static void show(bool shown)
{
    const buddy_app_env_t *env = buddy_ui_env();
    const bool need_setup = env->connection == BUDDY_PROVISIONING;
    kit_visible(mo.monitor_header, shown);
    kit_visible(mo.overview, shown && !mo.details_visible && env->have_stats && !need_setup);
    kit_visible(mo.empty, shown && !mo.details_visible && (!env->have_stats || need_setup));
    kit_visible(mo.details, shown && mo.details_visible);
    refresh_activity();
}

static void settle(void)
{
    buddy_ui_motion_cancel(mo.overview);
    buddy_ui_motion_cancel(mo.details);
    buddy_ui_motion_cancel(mo.empty);
}

static void enter(void)
{
    const buddy_app_env_t *env = buddy_ui_env();
    buddy_ui_motion_enter(mo.details_visible ? mo.details :
        env->have_stats && env->connection != BUDDY_PROVISIONING ? mo.overview : mo.empty, 8, 200, 0);
}

/* Opening the Monitor, by hand or by itself, starts on the overview. */
static void opened(void) { mo.details_visible = false; }

static const char *footer_button(bool *on)
{
    *on = mo.details_visible;
    return mo.details_visible ? BT(BT_OVERVIEW) : BT(BT_DETAILS);
}

static void footer_clicked(void)
{
    if (buddy_ui_env()->connection == BUDDY_PROVISIONING) return;
    mo.details_visible = !mo.details_visible;
}

/* How old the last reading is while the PC reconnects, unless the timer pill has the footer. */
static unsigned footer(char *buffer, size_t size, bool chip)
{
    const buddy_app_env_t *env = buddy_ui_env();
    if (!env->have_stats || env->connection == BUDDY_PC_CONNECTED) return 0;
    if (!chip && env->connection != BUDDY_PROVISIONING) {
        const unsigned age = lv_tick_elaps(env->last_stats_tick) / 1000;
        if (age < 60) snprintf(buffer, size, BT(BT_LAST_READING_U_S_AGO_RECONNECTING), age);
        else snprintf(buffer, size, BT(BT_LAST_READING_U_MIN_AGO_RECONNECTING), age / 60);
    }
    return BUDDY_FOOTER_WARNING;
}

static void refresh(void)
{
    const buddy_app_env_t *env = buddy_ui_env();
    const bool connected = env->connection == BUDDY_PC_CONNECTED;
    const uint32_t ink = connected ? C_ACCENT : C_WARNING;
    lv_label_set_text(mo.status, connection_name());
    lv_obj_set_style_text_color(mo.status, kit_color(ink), 0);
    lv_obj_set_style_bg_color(mo.dot, kit_color(ink), 0);
    lv_label_set_text(mo.detail_ssid, env->ssid[0] ? env->ssid : BT(BT_NOT_CONFIGURED));
    lv_label_set_text(mo.detail_ip, env->ip[0] ? env->ip : BT(BT_NOT_ASSIGNED));
    lv_label_set_text(mo.detail_state, connection_name());
    lv_obj_set_style_text_color(mo.detail_state, kit_color(ink), 0);
    lv_label_set_text(mo.detail_message, buddy_retranslate_copy(env->message));

    switch (env->connection) {
    case BUDDY_PROVISIONING:
        lv_label_set_text(mo.empty_title, BT(BT_LET_S_CONNECT_YOUR_BUDDY));
        lv_label_set_text(mo.empty_body, env->message[0] ? buddy_retranslate_copy(env->message) :
            BT(BT_FINISH_WI_FI_SETUP_USING_CLAWPAL_ON_YOUR_PC));
        break;
    case BUDDY_WIFI_CONNECTING:
        lv_label_set_text(mo.empty_title, BT(BT_JOINING_YOUR_WI_FI));
        lv_label_set_text(mo.empty_body, env->message[0] ? buddy_retranslate_copy(env->message) :
            BT(BT_BUDDY_IS_RECONNECTING_TO_YOUR_SAVED_NETWORK_YOUR_PC));
        break;
    case BUDDY_PC_CONNECTED:
        lv_label_set_text(mo.empty_title, BT(BT_CONNECTED_TO_YOUR_PC));
        lv_label_set_text(mo.empty_body, BT(BT_WAITING_FOR_THE_FIRST_SENSOR_READING));
        break;
    default:
        if (env->pc_away) {
            lv_label_set_text(mo.empty_title, BT(BT_YOUR_PC_IS_LOCKED_OR_ASLEEP));
            lv_label_set_text(mo.empty_body, BT(BT_CLAWPAL_PICKS_UP_AGAIN_WHEN_YOU_RE_BACK));
            break;
        }
        lv_label_set_text(mo.empty_title, BT(BT_READY_WHEN_YOUR_PC_IS));
        lv_label_set_text(mo.empty_body, env->message[0] ? buddy_retranslate_copy(env->message) :
            BT(BT_KEEP_CLAWPAL_RUNNING_IN_YOUR_PC_S_TRAY_BOTH));
        break;
    }
    char network[152];
    if (env->ssid[0] && env->ip[0]) snprintf(network, sizeof(network), "%s  /  %s", env->ssid, env->ip);
    else snprintf(network, sizeof(network), "%s", env->ssid[0] ? env->ssid : BT(BT_WI_FI_NOT_CONFIGURED));
    lv_label_set_text(mo.empty_network, network);

    const uint32_t value_ink = connected ? C_TEXT : C_MUTED;
    lv_obj_t *values[] = {mo.cpu.usage, mo.gpu.usage, mo.cpu.temperature,
        mo.gpu.temperature, mo.memory, mo.vram, mo.rx, mo.tx};
    for (unsigned i = 0; i < sizeof(values) / sizeof(values[0]); ++i)
        lv_obj_set_style_text_color(values[i], kit_color(value_ink), 0);
    buddy_monitor_scene_update(NULL, connected);
}

static void connection(buddy_connection_state_t state)
{
    if (state == BUDDY_PROVISIONING) mo.details_visible = false;
    if (state != BUDDY_PC_CONNECTED) mo.fresh_sample = false;
}

static void update(const buddy_stats_t *stats)
{
    const buddy_app_env_t *env = buddy_ui_env();
    mo.fresh_sample = true;
    lv_label_set_text(mo.host, stats->hostname[0] ? stats->hostname : BT(BT_PAIRED_PC));
    channel_reading(&mo.cpu, stats->cpu_usage, stats->cpu_temperature, stats->cpu_name);
    channel_reading(&mo.gpu, stats->gpu_usage, stats->gpu_temperature, stats->gpu_name);
    buddy_monitor_scene_update(stats, env->connection == BUDDY_PC_CONNECTED);
    memory_reading(mo.memory, stats->memory_used_mb, stats->memory_total_mb);
    memory_reading(mo.vram, stats->vram_used_mb, stats->vram_total_mb);
    char buf[64];
    if (isfinite(stats->memory_usage) && stats->memory_usage >= 0)
        snprintf(buf, sizeof(buf), BT(BT_0F_IN_USE), fminf(stats->memory_usage, 100));
    else snprintf(buf, sizeof(buf), BT(BT_SENSOR_UNAVAILABLE));
    lv_label_set_text(mo.memory_percent, buf);
    lv_bar_set_value(mo.memory_bar, isfinite(stats->memory_usage) ? (int)fminf(fmaxf(stats->memory_usage, 0), 100) : 0, LV_ANIM_OFF);
    lv_bar_set_value(mo.vram_bar, isfinite(stats->vram_used_mb) && isfinite(stats->vram_total_mb) && stats->vram_total_mb > 0 ?
        (int)fminf(100.f, stats->vram_used_mb / stats->vram_total_mb * 100) : 0, LV_ANIM_OFF);
    if (isfinite(stats->vram_used_mb) && isfinite(stats->vram_total_mb) && stats->vram_total_mb > 0)
        snprintf(buf, sizeof(buf), BT(BT_0F_IN_USE), fminf(100.f, stats->vram_used_mb / stats->vram_total_mb * 100));
    else snprintf(buf, sizeof(buf), BT(BT_SENSOR_UNAVAILABLE));
    lv_label_set_text(mo.vram_note, buf);
    network_reading(mo.rx, stats->network_rx_bps);
    network_reading(mo.tx, stats->network_tx_bps);
    lv_label_set_text(mo.detail_cpu, stats->cpu_name[0] ? stats->cpu_name : BT(BT_SENSOR_UNAVAILABLE));
    lv_label_set_text(mo.detail_gpu, stats->gpu_name[0] ? stats->gpu_name : BT(BT_SENSOR_UNAVAILABLE));
    const unsigned days = (unsigned)(stats->uptime_s / 86400);
    const unsigned hours = (unsigned)(stats->uptime_s / 3600 % 24);
    const unsigned minutes = (unsigned)(stats->uptime_s / 60 % 60);
    if (days) snprintf(buf, sizeof(buf), BT(BT_U_D_U_H_U_MIN), days, hours, minutes);
    else snprintf(buf, sizeof(buf), BT(BT_U_H_U_MIN), hours, minutes);
    lv_label_set_text(mo.detail_uptime, buf);
}

/* The history chart takes one point a second: the newest frame's load, or a gap. */
static void second(void)
{
    const buddy_app_env_t *env = buddy_ui_env();
    const bool fresh = env->have_stats && mo.fresh_sample && env->connection == BUDDY_PC_CONNECTED;
    lv_chart_set_next_value(mo.chart, mo.cpu_series,
                           fresh ? history_value(env->stats->cpu_usage) : LV_CHART_POINT_NONE);
    lv_chart_set_next_value(mo.chart, mo.gpu_series,
                           fresh ? history_value(env->stats->gpu_usage) : LV_CHART_POINT_NONE);
    mo.fresh_sample = false;
}

static void time_changed(void)
{
    const buddy_app_env_t *env = buddy_ui_env();
    lv_label_set_text(mo.clock, env->time_text);
    lv_label_set_text(mo.date, env->date_text);
}

/* Playback indicators beside now playing, not measured audio levels. */
static void animate(void)
{
    refresh_activity();
    static const uint8_t heights[] = { 4, 7, 10, 13, 10, 7 };
    unsigned beat = (lv_tick_get() / 160U) % 6U;
    if (mo.music_link_shown) {
        for (unsigned i = 0; i < 3; ++i) {
            unsigned height = heights[(beat + i * 2) % 6];
            lv_obj_set_height(mo.music_link_bars[i], height);
            lv_obj_set_y(mo.music_link_bars[i], 22 - (int)height);
        }
    }
}

static const char *status(char *buffer, size_t size, bool home)
{
    const buddy_app_env_t *env = buddy_ui_env();
    if (home) {
        bool wifi = env->connection == BUDDY_WIFI_READY || env->connection == BUDDY_PC_CONNECTED ||
            (env->connection == BUDDY_PC_OFFLINE && env->ip[0]);
        return buddy_ui_pc_fresh() ? BT(BT_ONLINE) : wifi ? BT(BT_PC_OFFLINE) : BT(BT_CONNECTING_5F04AE);
    }
    if (buddy_ui_pc_fresh() && isfinite(env->stats->cpu_usage) && isfinite(env->stats->gpu_usage))
        snprintf(buffer, size, BT(BT_CPU_0F_GPU_0F_LINES), env->stats->cpu_usage, env->stats->gpu_usage);
    else snprintf(buffer, size, "%s", connection_name());
    return buffer;
}

static void small_crab(const lv_img_dsc_t *frame) { lv_img_set_src(mo.mascot, frame); }

/* The crab hops in at the foot of the page as the Monitor opens. */
static bool hop(lv_obj_t **actor, int *rest_y, buddy_mascot_state_t *state)
{
    (void)rest_y;
    *actor = NULL;
    *state = BUDDY_MASCOT_HAPPY;
    return true;
}

bool buddy_monitor_app_game(float *fps)
{
    const buddy_app_env_t *env = buddy_ui_env();
    bool active = buddy_ui_pc_fresh() && env->stats->game.active;
    *fps = active ? env->stats->game.fps : NAN;
    return active;
}

static void monitor_icon(buddy_icon_pen_t *pen)
{
    buddy_icon_box(pen, 12, 17, 76, 51, 3);
    buddy_icon_line(pen, 50, 70, 50, 84);
    buddy_icon_line(pen, 31, 86, 69, 86);
}

const buddy_app_def_t buddy_monitor_app = {
    .id = BUDDY_APP_MONITOR, .key = "pc_monitor",
    .name = BT_PC_MONITOR, .short_name = BT_PC_MONITOR_SHORT, .description = BT_YOUR_PC_S_ACTIVITY_AT_A_GLANCE,
    .sizes = BUDDY_APP_SIZE_ALL, .flags = BUDDY_APP_YIELDS | BUDDY_APP_OFFLINE | BUDDY_APP_SETUP,
    .icon = monitor_icon,
    .create = create, .layout = layout, .theme = theme,
    .show = show, .enter = enter, .settle = settle, .opened = opened,
    .update = update, .connection = connection, .refresh = refresh, .second = second, .time_changed = time_changed,
    .animate = animate, .status = status, .small_crab = small_crab, .hop = hop,
    .footer = footer, .footer_button = footer_button, .footer_clicked = footer_clicked,
};
