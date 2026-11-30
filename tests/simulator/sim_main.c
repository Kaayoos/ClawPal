/* ClawPal display interaction regression simulator.
 *
 * Runs the unmodified firmware UI sources (firmware/main/ui, assets, language)
 * against the vendored LVGL 8.4 with the firmware's own sdkconfig LVGL options
 * and RGB565 colour depth. Only hardware/network services are stubbed. Each
 * scene scripts telemetry, settings and touches on a deterministic clock and
 * records 60 fps frames as raw RGB565 for scripts/convert_frames.py.
 *
 * All data shown is anonymous demonstration data. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lvgl.h"
#include "board.h"
#include "esp_app_desc.h"
#include "esp_random.h"
#include "buddy_ui.h"
#include "buddy_theme.h"
#include "buddy_settings.h"
#include "buddy_weather.h"
#include "buddy_shortcuts_page.h"
#include "buddy_audio_page.h"
#include "buddy_shortcut_data.h"
#include "buddy_pins_page.h"
#include "buddy_pin_jpeg.h"
#define BUDDY_LANGUAGE_LVGL
#include "buddy_language.h"
#include "sim_scene.h"

#define W BOARD_DISPLAY_WIDTH
#define H BOARD_DISPLAY_HEIGHT

/* ---------- Stubbed platform services ---------- */
static uint32_t rng = 0x9E3779B9u;
uint32_t esp_random(void) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }
static const esp_app_desc_t app_desc = { .version = "0.9.0" };
const esp_app_desc_t *esp_app_get_description(void) { return &app_desc; }
esp_err_t board_set_backlight(bool enabled) { (void)enabled; return ESP_OK; }

static buddy_settings_t settings;
buddy_settings_t buddy_settings_get(void) { return settings; }

/* Copied from firmware/main/weather/buddy_weather_parse.c (which needs cJSON). */
const char *buddy_weather_description(int code, bool is_day)
{
    switch (code) {
    case 0: return is_day ? BT(BT_SUNNY) : BT(BT_CLEAR);
    case 1: return BT(BT_MOSTLY_CLEAR);
    case 2: return BT(BT_PARTLY_CLOUDY);
    case 3: return BT(BT_CLOUDY);
    case 45: case 48: return BT(BT_FOG);
    case 51: case 53: case 55: return BT(BT_DRIZZLE);
    case 56: case 57: return BT(BT_FREEZING_DRIZZLE);
    case 61: case 63: case 65: return BT(BT_RAIN);
    case 66: case 67: return BT(BT_FREEZING_RAIN);
    case 71: case 73: case 75: case 77: return BT(BT_SNOW);
    case 80: case 81: case 82: return BT(BT_SHOWERS);
    case 85: case 86: return BT(BT_SNOW_SHOWERS);
    case 95: case 97: return BT(BT_THUNDERSTORM);
    case 96: case 99: return BT(BT_THUNDER_HAIL);
    default: return NULL;
    }
}
/* Same behaviour as buddy_weather.c for a named location. */
static char weather_city[64];
const char *buddy_weather_city(void)
{
    snprintf(weather_city, sizeof(weather_city), "%s", strcmp(settings.city, "Weather") == 0 ? BT(BT_WEATHER) : settings.city);
    return weather_city;
}

/* ---------- Deterministic clock ---------- */
/* Monday 12 October 2026, 10:24:00 display-local time (local time == UTC here). */
static const int64_t FILM_EPOCH = 1791800640;
static uint32_t now_ms;              /* simulated milliseconds since boot */
static int64_t clock_offset_s;       /* lets a scene move the wall clock */
time_t sim_time(time_t *out)
{
    time_t value = (time_t)(FILM_EPOCH + clock_offset_s + (int64_t)now_ms / 1000);
    if (out) *out = value;
    return value;
}

/* ---------- Display / input ---------- */
static uint16_t framebuffer[W * H];
static lv_color_t draw_buffer[W * H];
static lv_disp_drv_t disp_drv;
static lv_disp_draw_buf_t disp_buf;
static lv_disp_t *display;
static lv_indev_state_t touch_state = LV_INDEV_STATE_RELEASED;
static int touch_x, touch_y;

static void flush(lv_disp_drv_t *drv, const lv_area_t *area, lv_color_t *colors)
{
    int width = area->x2 - area->x1 + 1;
    if(area->x1<0||area->y1<0||area->x2>=W||area->y2>=H){fprintf(stderr,"Framebuffer bounds exceeded\n");exit(25);}
    for (int y = area->y1; y <= area->y2; ++y)
        memcpy(&framebuffer[y * W + area->x1], &colors[(y - area->y1) * width], (size_t)width * 2);
    lv_disp_flush_ready(drv);
}
static void touch_read(lv_indev_drv_t *drv, lv_indev_data_t *data)
{
    (void)drv;
    data->point.x = (lv_coord_t)touch_x;
    data->point.y = (lv_coord_t)touch_y;
    data->state = touch_state;
}

/* ---------- Recording ---------- */
static FILE *recording;
static FILE *events;
static int frame_index;
static double frame_clock;           /* fractional ms accumulator for 60 fps */
static char out_dir[512];
/* The look under test: argv[2] names a theme and argv[3] an accent, as the settings JSON does;
 * argv[4] "noframe" leaves a cased look's case (frame and rail) off. */
static uint8_t sim_theme, sim_accent;
static bool sim_hide_frame;

static void step(uint32_t ms)
{
    while (ms--) {
        lv_tick_inc(1);
        ++now_ms;
        lv_timer_handler();
    }
}
static void capture(void)
{
    lv_refr_now(display);
    fwrite(framebuffer, 2, W * H, recording);
    ++frame_index;
}
/* Advance time by ms with millisecond accuracy. While recording, capture
 * every 1/60 s boundary that is crossed. */
static double sim_clock;             /* exact ms since recording start */
static void advance_to(double target)
{
    uint32_t whole = (uint32_t)(llround(target) - llround(sim_clock));
    step(whole);
    sim_clock = target;
}
static void wait_ms(double ms)
{
    if (!recording) { step((uint32_t)llround(ms)); return; }
    double target = sim_clock + ms;
    for (;;) {
        double next = frame_clock + 1000.0 / 60.0;
        if (next > target + 1e-6) break;
        advance_to(next);
        frame_clock = next;
        capture();
    }
    advance_to(target);
}
static void update_clock(void);
static void record_start(void)
{
    /* Every scene's wall clock reads 10:24 when its recording begins. */
    clock_offset_s = -(int64_t)(now_ms / 1000) + 3;
    update_clock();
    char path[600];
    snprintf(path, sizeof(path), "%s/frames.rgb565", out_dir);
    recording = fopen(path, "wb");
    snprintf(path, sizeof(path), "%s/events.txt", out_dir);
    events = fopen(path, "w");
    frame_index = 0;
    frame_clock = 0;
    sim_clock = 0;
    capture();                        /* frame 0 == record start */
}
static void record_stop(void)
{
    if (recording) fclose(recording);
    if (events) { fprintf(events, "frames %d\n", frame_index); fclose(events); }
    recording = NULL; events = NULL;
}
static double rec_time(void) { return sim_clock / 1000.0; }

/* A touch: press, hold, release. Logged for the touch-ring overlay. */
static void tap(int x, int y, double hold_ms)
{
    touch_x = x; touch_y = y; touch_state = LV_INDEV_STATE_PRESSED;
    if (events) fprintf(events, "tap %.4f %d %d %.1f\n", rec_time(), x, y, hold_ms);
    wait_ms(hold_ms);
    touch_state = LV_INDEV_STATE_RELEASED;
    wait_ms(1);
}
static void mark(const char *name) { if (events) fprintf(events, "mark %.4f %s\n", rec_time(), name); }

/* ---------- Demonstration data ---------- */
static buddy_stats_t stats;
static buddy_weather_t weather;
static uint64_t sequence;

/* Settings by the apps' old numbers: a bit per app on, Home's shortcuts by number. */
static void sim_apps(unsigned enabled, const uint8_t *order, unsigned count)
{
    static const char *const keys[] = { "pc_monitor", "clock", "music", "timer", "codex", "home", "weather", "claude", "shortcuts", "audio", "printer", "pins" };
    settings.apps_off[0] = 0;
    for (unsigned app = 0; app < 12; ++app)
        if (!(enabled & (1U << app))) {
            if (settings.apps_off[0]) strcat(settings.apps_off, ",");
            strcat(settings.apps_off, keys[app]);
        }
    settings.home_count = (uint8_t)count;
    for (unsigned i = 0; i < count; ++i) snprintf(settings.home_order[i], sizeof(settings.home_order[i]), "%s", keys[order[i]]);
}

static void base_settings(const uint8_t *order, unsigned count)
{
    memset(&settings, 0, sizeof(settings));
    settings.revision = 1;
    sim_apps(1023, order, count);
    settings.use_24h = true;
    settings.weather_enabled = true;
    settings.weather_fahrenheit = false;
    settings.dim_behavior = 1; settings.dim_brightness = 40; settings.dim_after_seconds = 60;
    settings.night_enabled = true; settings.night_start = 1; settings.night_end = 10;
    snprintf(settings.offline_app, sizeof(settings.offline_app), "clock");
    settings.theme = sim_theme; settings.accent = sim_accent; settings.hide_frame = sim_hide_frame;
    snprintf(settings.language, sizeof(settings.language), "en");
    snprintf(settings.city, sizeof(settings.city), "Warsaw");
    snprintf(settings.timezone, sizeof(settings.timezone), "UTC0");
    settings.latitude = 52.2297; settings.longitude = 21.0122;
}

static void base_weather(void)
{
    memset(&weather, 0, sizeof(weather));
    weather.available = true; weather.is_day = true;
    weather.code = 61; weather.temperature_c = 12.0f; weather.feels_like_c = 10.0f;
    weather.humidity_percent = 86; weather.wind_kmh = 14; weather.precipitation_mm = 0.6f;
    weather.age_s = 240; weather.region_utc_offset = 0;
    weather.hourly_count = 25;
    static const int codes[25] = { 61, 61, 80, 3, 2, 2, 1, 0, 0, 1, 2, 3, 3, 2, 1, 1, 0, 0, 2, 3, 3, 61, 61, 3, 2 };
    static const float temps[25] = { 12, 12, 13, 14, 15, 15, 16, 16, 15, 14, 13, 12, 11, 11, 10, 10, 9, 9, 9, 9, 9, 10, 10, 11, 12 };
    static const float rain[25] = { 80, 70, 55, 30, 15, 10, 5, 5, 5, 5, 10, 15, 20, 15, 10, 5, 5, 5, 10, 25, 40, 60, 55, 30, 15 };
    int64_t hour0 = (FILM_EPOCH / 3600) * 3600;     /* 10:00 boundary */
    for (int i = 0; i < 25; ++i) {
        weather.hours[i].timestamp = hour0 + (int64_t)i * 3600;
        weather.hours[i].code = codes[i]; weather.hours[i].temperature_c = temps[i];
        weather.hours[i].precipitation_probability = rain[i];
        int hour = (int)((weather.hours[i].timestamp % 86400) / 3600);
        weather.hours[i].is_day = hour >= 7 && hour < 18;
    }
    weather.daily_count = 5;
    static const int dcodes[5] = { 61, 2, 0, 3, 80 };
    static const float hi[5] = { 16, 17, 18, 14, 13 }, lo[5] = { 9, 8, 9, 10, 8 }, dp[5] = { 80, 20, 5, 35, 65 };
    int64_t day0 = (FILM_EPOCH / 86400) * 86400;
    for (int i = 0; i < 5; ++i) {
        weather.days[i].timestamp = day0 + (int64_t)i * 86400;
        weather.days[i].code = dcodes[i]; weather.days[i].high_c = hi[i]; weather.days[i].low_c = lo[i];
        weather.days[i].precipitation_probability = dp[i];
    }
}

/* The Audio mixer as the companion reports it: the output first, apps in the order they
 * started playing, the microphone last. Colour indexes follow shortcuts.json. */
static void mixer_channel(unsigned id, unsigned kind, const char *name, unsigned volume, bool muted, unsigned color)
{
    buddy_mixer_channel_t *c = &stats.mixer.channels[stats.mixer.count++];
    *c = (buddy_mixer_channel_t){ .id = (uint8_t)id, .kind = (uint8_t)kind, .volume = (uint8_t)volume, .muted = muted, .color = (uint8_t)color };
    snprintf(c->name, sizeof(c->name), "%s", name);
}
static void base_mixer(unsigned count)
{
    memset(&stats.mixer, 0, sizeof(stats.mixer));
    stats.mixer.present = true;
    mixer_channel(0, BUDDY_MIXER_OUTPUT, "", 62, false, 0);
    mixer_channel(3, BUDDY_MIXER_APP, "Spotify", 38, false, 4);
    mixer_channel(4, BUDDY_MIXER_APP, "Google Chrome", 80, false, 3);
    mixer_channel(5, BUDDY_MIXER_APP, "Discord", 45, true, 7);
    if (count > 5) mixer_channel(6, BUDDY_MIXER_APP, "Steam", 100, false, 6);
    if (count > 6) mixer_channel(2, BUDDY_MIXER_SYSTEM, "", 24, false, 9);
    if (count > 7) mixer_channel(7, BUDDY_MIXER_APP, "Firefox", 55, false, 2);
    mixer_channel(1, BUDDY_MIXER_MIC, "", 70, false, 5);
}

static void base_stats(void)
{
    memset(&stats, 0, sizeof(stats));
    snprintf(stats.hostname, sizeof(stats.hostname), "studio-pc");
    snprintf(stats.cpu_name, sizeof(stats.cpu_name), "AMD Ryzen 7 7700");
    snprintf(stats.gpu_name, sizeof(stats.gpu_name), "AMD Radeon RX 9060 XT");
    stats.cpu_usage = 31; stats.cpu_temperature = 58; stats.gpu_usage = 42; stats.gpu_temperature = 61;
    stats.memory_usage = 37; stats.memory_used_mb = 11.8f * 1024; stats.memory_total_mb = 32 * 1024;
    stats.vram_used_mb = 5.2f * 1024; stats.vram_total_mb = 16 * 1024;
    stats.network_rx_bps = 2.4e6; stats.network_tx_bps = 186e3;
    stats.uptime_s = 3 * 3600 + 12 * 60;
    stats.auto_open_apps = false;
    stats.auto_open_music = stats.auto_open_codex = stats.auto_open_claude = stats.auto_open_printer = false;
    stats.game.fps = NAN;
    /* Codex: reported account usage windows only. */
    buddy_codex_t *codex = &stats.codex;
    codex->running = true; codex->available = true; snprintf(codex->status, sizeof(codex->status), "live");
    codex->age_s = 20;
    codex->primary = (buddy_codex_window_t){ .available = true, .remaining_percent = 72.0f, .window_minutes = 300,
        .resets_at = (uint32_t)(FILM_EPOCH + 2 * 3600 + 41 * 60) };
    codex->secondary = (buddy_codex_window_t){ .available = true, .remaining_percent = 88.5f, .window_minutes = 10080,
        .resets_at = (uint32_t)(FILM_EPOCH + 3 * 86400 - 2 * 3600 - 24 * 60) };
    /* Claude Code: status-line quota windows plus recorded local sessions. */
    buddy_codex_t *claude = &stats.claude;
    claude->running = true; claude->available = true; snprintf(claude->status, sizeof(claude->status), "ready");
    claude->age_s = 12;
    claude->primary = (buddy_codex_window_t){ .available = true, .remaining_percent = 64.0f, .window_minutes = 300,
        .resets_at = (uint32_t)(FILM_EPOCH + 3 * 3600 + 6 * 60) };
    claude->secondary = (buddy_codex_window_t){ .available = true, .remaining_percent = 81.0f, .window_minutes = 10080,
        .resets_at = (uint32_t)(FILM_EPOCH + 4 * 86400 + 7 * 3600 - 24 * 60) };
    buddy_codex_activity_t *a = &claude->activity;
    a->available = true; a->stale = false; snprintf(a->status, sizeof(a->status), "local");
    a->working_count = 0; a->total_count = 3; a->item_count = 3;
    a->items[0] = (buddy_codex_task_t){ "Polish the weather screen", "clawpal", "completed", 95 };
    a->items[1] = (buddy_codex_task_t){ "Add timer tests", "clawpal", "waiting", 40 };
    a->items[2] = (buddy_codex_task_t){ "Tidy settings sync", "companion", "completed", 1260 };
    /* Spotify metadata: fictional track. */
    buddy_music_t *m = &stats.music;
    m->running = false;
    base_mixer(5);
}

static void music_playing(const char *title, const char *artist, const char *album, uint32_t position, uint32_t duration)
{
    buddy_music_t *m = &stats.music;
    m->running = m->available = m->playing = true;
    m->can_play_pause = m->can_next = m->can_previous = true;
    m->can_shuffle = m->can_repeat = m->can_seek = m->can_volume = true;
    m->shuffle = true; m->repeat = 2; m->volume = 64; m->art_color = 0x3FA9F5;
    snprintf(m->title, sizeof(m->title), "%s", title);
    snprintf(m->artist, sizeof(m->artist), "%s", artist);
    snprintf(m->album, sizeof(m->album), "%s", album);
    m->position_s = position; m->duration_s = duration;
    m->control_ok = true;
    snprintf(m->source, sizeof(m->source), "Spotify");
}

/* A fictional 160x160 cover: a diagonal sunset gradient, as the companion would send it. */
static uint8_t *sample_cover(void)
{
    uint8_t *pixels = malloc(160 * 160 * 2);
    if (!pixels) exit(1);
    for (int y = 0; y < 160; ++y) for (int x = 0; x < 160; ++x) {
        unsigned r = 255 - y / 2, g = 90 + (x + y) / 4, b = 60 + x / 2;
        uint16_t c = (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | b >> 3);
        pixels[(y * 160 + x) * 2] = (uint8_t)c; pixels[(y * 160 + x) * 2 + 1] = (uint8_t)(c >> 8);
    }
    return pixels;
}

/* Telemetry varies gently each second, like the companion's one-second frames. */
static double wobble(double t, double a, double b, double c) { return sin(t * a) * b + sin(t * c + 1.3) * b * 0.6; }
static void send_stats(void)
{
    double t = now_ms / 1000.0;
    double burst = fmax(0, sin(t * 0.21)) * 26 + fmax(0, sin(t * 0.57 + 2)) * 12;
    stats.cpu_usage = (float)fmin(96, fmax(4, 22 + burst + wobble(t, 1.37, 5, 2.21)));
    stats.gpu_usage = (float)fmin(98, fmax(3, 44 + wobble(t, 0.23, 14, 0.91)));
    stats.cpu_temperature = (float)(56 + stats.cpu_usage * 0.12);
    stats.gpu_temperature = (float)(58 + stats.gpu_usage * 0.10);
    stats.memory_usage = (float)(37 + wobble(t, 0.05, 0.6, 0.11));
    stats.memory_used_mb = stats.memory_usage / 100.f * stats.memory_total_mb;
    stats.network_rx_bps = 2.4e6 + wobble(t, 0.9, 6e5, 1.7);
    stats.network_tx_bps = 186e3 + wobble(t, 0.7, 4e4, 1.3);
    stats.uptime_s = 3 * 3600 + 12 * 60 + (uint64_t)t;
    stats.sequence = ++sequence;
    stats.timestamp_ms = (int64_t)(FILM_EPOCH * 1000 + now_ms);
    buddy_ui_update_stats(&stats);
}
static void update_clock(void)
{
    time_t now = sim_time(NULL);
    struct tm local; localtime_r(&now, &local);
    char clock_text[16], date_text[96];
    strftime(clock_text, sizeof(clock_text), settings.use_24h ? "%H:%M" : "%I:%M", &local);
    if (!settings.use_24h && clock_text[0] == '0') memmove(clock_text, clock_text + 1, strlen(clock_text));
    buddy_date(date_text, sizeof(date_text), &local, settings.use_24h);
    buddy_ui_set_clock(clock_text, date_text, false);
}

static int music_command_pending, music_sends;
static char music_last_action[16];
static uint32_t music_last_value, pin_removed, pin_cleared;
static bool music_control(const char *action, uint32_t value)
{
    ++music_sends;
    if (strcmp(action, "pin_remove") == 0) pin_removed = value;
    if (strcmp(action, "pin_clear") == 0) ++pin_cleared;
    if (events) fprintf(events, "music %.4f %s %lu\n", rec_time(), action, (unsigned long)value);
    music_command_pending = strcmp(action, "next") == 0 ? 2 : strcmp(action, "previous") == 0 ? 3 : 1;
    snprintf(music_last_action, sizeof(music_last_action), "%s", action);
    music_last_value = value;
    return true;
}
/* The companion answers by advancing control_id, as Connection.cs does. */
static void music_reply(void)
{
    ++stats.music.control_id;
    stats.music.control_ok = true;
    music_command_pending = 0;
}

/* Shortcuts: the PC sends the deck's look; telemetry names its revision and lit toggles. */
static buddy_shortcut_deck_t sim_deck;
static unsigned color_id(const char *name)
{
    for (unsigned i = 0; i < BUDDY_SHORTCUT_COLOR_COUNT; ++i) if (!strcmp(buddy_shortcut_color_ids[i], name)) return i;
    return 0;
}
static void deck_tile(unsigned slot, unsigned icon, const char *color, const char *label, const char *label_on, bool toggle, bool locked, bool repeat)
{
    buddy_shortcut_tile_t *tile = &sim_deck.tiles[slot];
    *tile = (buddy_shortcut_tile_t){ .used = true, .toggle = toggle, .locked_ok = locked, .repeat = repeat, .icon = (uint8_t)icon, .color = (uint8_t)color_id(color) };
    snprintf(tile->label, sizeof(tile->label), "%s", label);
    snprintf(tile->label_on, sizeof(tile->label_on), "%s", label_on);
}
static void send_deck(uint32_t rev, uint8_t size)
{
    sim_deck.rev = rev; sim_deck.size = size;
    stats.shortcuts = (buddy_shortcuts_state_t){ .present = true, .rev = rev };
    buddy_shortcuts_page_set_deck(&sim_deck);
}
/* The starter deck the companion installs, with its labels in the display's language. */
static void starter_deck(uint32_t rev, uint8_t size)
{
    memset(&sim_deck, 0, sizeof(sim_deck));
    deck_tile(0, BUDDY_SHORTCUT_ICON_MIC, "red", BT(BT_MUTE_MIC), BT(BT_MIC_MUTED), true, true, false);
    deck_tile(1, BUDDY_SHORTCUT_ICON_SPEAKER, "amber", BT(BT_MUTE_SOUND), BT(BT_SOUND_MUTED), true, true, false);
    deck_tile(2, BUDDY_SHORTCUT_ICON_VOLUME_DOWN, "accent", BT(BT_VOLUME_DOWN), "", false, true, true);
    deck_tile(3, BUDDY_SHORTCUT_ICON_VOLUME_UP, "accent", BT(BT_VOLUME_UP), "", false, true, true);
    deck_tile(4, BUDDY_SHORTCUT_ICON_PLAY_PAUSE, "green", BT(BT_PLAY_PAUSE), "", false, true, false);
    deck_tile(5, BUDDY_SHORTCUT_ICON_NEXT, "green", BT(BT_NEXT), "", false, true, false);
    deck_tile(6, BUDDY_SHORTCUT_ICON_LOCK, "blue", BT(BT_LOCK_PC), "", false, true, false);
    deck_tile(7, BUDDY_SHORTCUT_ICON_SCREENSHOT, "violet", BT(BT_SCREENSHOT), "", false, false, false);
    send_deck(rev, size);
}
/* A rounded, two-tone square standing in for an app's own icon. */
static uint8_t *sample_icon(void)
{
    uint8_t *pixels = malloc(BUDDY_SHORTCUT_ICON_BYTES);
    for (int y = 0; y < BUDDY_SHORTCUT_ICON_SIZE; ++y) for (int x = 0; x < BUDDY_SHORTCUT_ICON_SIZE; ++x) {
        int dx = x < 10 ? 10 - x : x > 37 ? x - 37 : 0, dy = y < 10 ? 10 - y : y > 37 ? y - 37 : 0;
        bool inside = x >= 2 && x < 46 && y >= 2 && y < 46 && dx * dx + dy * dy <= 64;
        uint16_t c = y < 26 ? 0x2D7F : 0x1C5A;
        if (x > 15 && x < 33 && y > 13 && y < 35) c = 0xFFFF;
        uint8_t *p = pixels + (y * BUDDY_SHORTCUT_ICON_SIZE + x) * 3;
        p[0] = (uint8_t)c; p[1] = (uint8_t)(c >> 8); p[2] = inside ? 255 : 0;
    }
    return pixels;
}

/* Stand-ins for the program icons the PC sends with each Audio channel: a disc, a rounded
 * square or a ring in an app-like colour, with a light mark. Fictional, not real logos. */
static uint16_t rgb565(uint32_t c) { return (uint16_t)(((c >> 19) & 31) << 11 | ((c >> 10) & 63) << 5 | ((c >> 3) & 31)); }
static uint8_t *mock_app_icon(unsigned shape, uint32_t fill, uint32_t mark)
{
    uint8_t *pixels = malloc(BUDDY_SHORTCUT_ICON_BYTES);
    if (!pixels) exit(1);
    for (int y = 0; y < BUDDY_SHORTCUT_ICON_SIZE; ++y) for (int x = 0; x < BUDDY_SHORTCUT_ICON_SIZE; ++x) {
        int dx = x - 24, dy = y - 24, r2 = dx * dx + dy * dy;
        int cx = x < 12 ? 12 - x : x > 35 ? x - 35 : 0, cy = y < 12 ? 12 - y : y > 35 ? y - 35 : 0;
        bool inside = shape == 1 ? x >= 2 && x < 46 && y >= 2 && y < 46 && cx * cx + cy * cy <= 100 : r2 <= 22 * 22;
        bool marked = shape == 0 ? (dy == -6 || dy == 0 || dy == 6) && dx > -12 && dx < 12 - (dy + 6) / 2 :
            shape == 1 ? (dx * dx + (dy + 2) * (dy + 2) <= 49 && dy < 4) || (dy >= 5 && dy <= 8 && dx > -11 && dx < 11) :
            r2 <= 10 * 10 && r2 >= 6 * 6;
        uint16_t c = rgb565(marked ? mark : fill);
        uint8_t *p = pixels + (y * BUDDY_SHORTCUT_ICON_SIZE + x) * 3;
        p[0] = (uint8_t)c; p[1] = (uint8_t)(c >> 8); p[2] = inside ? 255 : 0;
    }
    return pixels;
}
static void mixer_icons(void)
{
    buddy_audio_page_set_icon(3, mock_app_icon(0, 0x1ED760, 0x101010));
    buddy_audio_page_set_icon(4, mock_app_icon(2, 0xF2B233, 0x2F7DE1));
    buddy_audio_page_set_icon(5, mock_app_icon(1, 0x5865F2, 0xFFFFFF));
    buddy_audio_page_set_icon(6, mock_app_icon(1, 0x1B2838, 0x66C0F4));
    buddy_audio_page_set_icon(7, mock_app_icon(2, 0xFF7139, 0x7542E5));
}

/* Feed telemetry and the clock like main.c while time passes. */
static double since_stats;
static void live(double ms)
{
    double left = ms;
    while (left > 0) {
        double chunk = fmin(left, 1000.0 - since_stats);
        wait_ms(chunk);
        since_stats += chunk; left -= chunk;
        if (since_stats >= 999.999) {
            since_stats = 0;
            if (stats.music.playing && stats.music.position_s < stats.music.duration_s) ++stats.music.position_s;
            send_stats();
            update_clock();
        }
    }
}

static void boot(const uint8_t *order, unsigned count)
{
    lv_init();
    lv_disp_draw_buf_init(&disp_buf, draw_buffer, NULL, W * H);
    lv_disp_drv_init(&disp_drv);
    disp_drv.hor_res = W; disp_drv.ver_res = H;
    disp_drv.flush_cb = flush; disp_drv.draw_buf = &disp_buf;
    display = lv_disp_drv_register(&disp_drv);
    /* 60 Hz sampling for the film; the UI's own timers and animations are unchanged. */
    lv_timer_set_period(display->refr_timer, 16);
    static lv_indev_drv_t indev;
    lv_indev_drv_init(&indev);
    indev.type = LV_INDEV_TYPE_POINTER; indev.read_cb = touch_read;
    lv_indev_t *pointer = lv_indev_drv_register(&indev);
    lv_timer_set_period(pointer->driver->read_timer, 8);

    base_settings(order, count);
    base_weather();
    base_stats();
    buddy_language_set("en");
    buddy_ui_init();
    buddy_ui_apply_settings(&settings);
    buddy_ui_set_music_control_callback(music_control);
    buddy_ui_set_weather(&weather);
    update_clock();
    buddy_ui_set_connection(BUDDY_WIFI_READY, "Home Wi-Fi", "192.168.1.40", "");
    step(1200);
    buddy_ui_set_connection(BUDDY_PC_CONNECTED, "Home Wi-Fi", "192.168.1.40", "");
    /* Fill the 60-second CPU history and let the boot splash finish. */
    live(66000);
    /* Pin the wall clock so every scene reads 10:24 when recording starts. */
    clock_offset_s = -(int64_t)(now_ms / 1000) + 3;
    update_clock();
}


/* Themes without a mascot must not show a crab anywhere; every crab frame is 4-bit indexed. */
static bool shows_crab(lv_obj_t *root){
    if(lv_obj_has_flag(root,LV_OBJ_FLAG_HIDDEN))return false;
    if(lv_obj_check_type(root,&lv_img_class)){const void *src=lv_img_get_src(root);
        if(src&&lv_img_src_get_type(src)==LV_IMG_SRC_VARIABLE&&((const lv_img_dsc_t *)src)->header.cf==LV_IMG_CF_INDEXED_4BIT)return true;}
    for(uint32_t i=0;i<lv_obj_get_child_cnt(root);++i)if(shows_crab(lv_obj_get_child(root,i)))return true;return false;
}
static void save_frame(const char *name){
    lv_refr_now(display);
    if(!buddy_theme_has_mascot()&&(shows_crab(lv_scr_act())||shows_crab(lv_layer_top()))){fprintf(stderr,"A crab is visible in %s\n",name);exit(47);}char path[700];snprintf(path,sizeof(path),"%s/%s.ppm",out_dir,name);FILE *file=fopen(path,"wb");if(!file){perror(path);exit(1);}fprintf(file,"P6\n%d %d\n255\n",W,H);
    for(unsigned i=0;i<W*H;++i){uint16_t c=framebuffer[i];uint8_t rgb[]={((c>>11)&31)*255/31,((c>>5)&63)*255/63,(c&31)*255/31};fwrite(rgb,1,3,file);}fclose(file);
}
static lv_obj_t *find_label(lv_obj_t *root,const char *text){
    if(lv_obj_has_flag(root,LV_OBJ_FLAG_HIDDEN))return NULL;
    if(lv_obj_check_type(root,&lv_label_class)&&!strcmp(lv_label_get_text(root),text))return root;
    for(uint32_t i=0;i<lv_obj_get_child_cnt(root);++i){lv_obj_t *found=find_label(lv_obj_get_child(root,i),text);if(found)return found;}return NULL;
}
static void tap_label(const char *text){
    lv_obj_t *label=find_label(lv_scr_act(),text);if(!label){fprintf(stderr,"Missing control %s\n",text);exit(20);}
    lv_obj_t *button=lv_obj_get_parent(label);lv_area_t area;lv_obj_get_coords(button,&area);
    int x=(area.x1+area.x2)/2,y=(area.y1+area.y2)/2;
    if(x<0||x>=W||y<0||y>=H-44){fprintf(stderr,"Unreachable control %s at %d,%d\n",text,x,y);exit(21);}tap(x,y,90);live(180);
}
/* The tile after the one labelled text: the smallest screen shortens long names with dots. */
static void tap_tile_after(const char *text){
    lv_obj_t *label=find_label(lv_scr_act(),text);if(!label){fprintf(stderr,"Missing control %s\n",text);exit(20);}
    lv_obj_t *tile=lv_obj_get_parent(label),*next=lv_obj_get_child(lv_obj_get_parent(tile),(int32_t)lv_obj_get_index(tile)+1);
    if(!next){fprintf(stderr,"No tile after %s\n",text);exit(20);}
    lv_area_t area;lv_obj_get_coords(next,&area);int x=(area.x1+area.x2)/2,y=(area.y1+area.y2)/2;
    if(x<0||x>=W||y<0||y>=H-44){fprintf(stderr,"Unreachable tile after %s at %d,%d\n",text,x,y);exit(21);}tap(x,y,90);live(180);
}
/* Full-screen overlays cover the app footer, so their controls may sit at the bottom edge. */
static void tap_overlay_label(const char *text){
    lv_obj_t *label=find_label(lv_scr_act(),text);if(!label){fprintf(stderr,"Missing control %s\n",text);exit(20);}
    lv_obj_t *button=lv_obj_get_parent(label);lv_area_t area;lv_obj_get_coords(button,&area);
    int x=(area.x1+area.x2)/2,y=(area.y1+area.y2)/2;
    if(x<0||x>=W||y<0||y>=H){fprintf(stderr,"Unreachable control %s at %d,%d\n",text,x,y);exit(21);}tap(x,y,90);live(180);
}
static lv_obj_t *find_slider(lv_obj_t *root,int *index){
    if(lv_obj_has_flag(root,LV_OBJ_FLAG_HIDDEN))return NULL;
    if(lv_obj_check_type(root,&lv_slider_class)&&(*index)--==0)return root;
    for(uint32_t i=0;i<lv_obj_get_child_cnt(root);++i){lv_obj_t *found=find_slider(lv_obj_get_child(root,i),index);if(found)return found;}return NULL;
}
static lv_obj_t *visible_slider(int index){return find_slider(lv_scr_act(),&index);}
/* Press on the track, slide across in small steps and lift, like a finger. */
static void drag_slider(lv_obj_t *slider,int from,int to){
    lv_area_t area;lv_obj_get_coords(slider,&area);int y=(area.y1+area.y2)/2,width=area.x2-area.x1;
    int x0=area.x1+width*from/100,x1=area.x1+width*to/100;
    if(y<0||y>=H-44){fprintf(stderr,"Unreachable slider at %d\n",y);exit(21);}
    touch_x=x0;touch_y=y;touch_state=LV_INDEV_STATE_PRESSED;if(events)fprintf(events,"tap %.4f %d %d 220.0\n",rec_time(),x0,y);wait_ms(40);
    for(int s=1;s<=10;++s){touch_x=x0+(x1-x0)*s/10;wait_ms(16);}
    touch_state=LV_INDEV_STATE_RELEASED;wait_ms(20);live(180);
}
static int confirm_answers;static buddy_confirm_action_t confirm_last;static bool confirm_approved;
static void confirm_result(buddy_confirm_action_t action,bool approved){++confirm_answers;confirm_last=action;confirm_approved=approved;}
static void scroll_page(void){
    touch_x=W/2;touch_y=H-62;touch_state=LV_INDEV_STATE_PRESSED;step(60);
    for(int y=H-62;y>30;y-=6){touch_y=y;step(12);}touch_state=LV_INDEV_STATE_RELEASED;step(600);
}
/* ---------- The Printer app (run with `clawpal_sim <dir> <theme> - printer`) ---------- */
/* Two fictional printers as the companion reports them, busiest first. */
static void printer_set(unsigned slot, uint8_t id, const char *name, buddy_print_state_t state, buddy_print_reason_t reason,
                        unsigned progress, uint32_t remaining, uint32_t layer, uint32_t layers, const char *file,
                        float nozzle, float nozzle_target, float bed, float bed_target, const char *error)
{
    buddy_printer_t *p = &stats.printers.items[slot];
    *p = (buddy_printer_t){ .id = id, .state = (uint8_t)state, .reason = (uint8_t)reason, .progress = (uint8_t)progress,
        .remaining_s = remaining, .layer = layer, .layers = layers, .nozzle = nozzle, .nozzle_target = nozzle_target, .bed = bed, .bed_target = bed_target };
    snprintf(p->name, sizeof(p->name), "%s", name);
    snprintf(p->file, sizeof(p->file), "%s", file);
    snprintf(p->error, sizeof(p->error), "%s", error);
    if (stats.printers.count <= slot) stats.printers.count = (uint8_t)(slot + 1);
}
static void printers_idle(void)
{
    stats.printers = (buddy_printers_t){ .present = true, .alerts = true };
    printer_set(0, 1, "Bambu P1S", BUDDY_PRINT_IDLE, 0, 0, 0, 0, 0, "", 26, 0, 24, 0, "");
    printer_set(1, 2, "Voron 2.4", BUDDY_PRINT_IDLE, 0, 0, 0, 0, 0, "", 24, 0, 23, 0, "");
}
static void bambu(buddy_print_state_t state, buddy_print_reason_t reason, unsigned progress, uint32_t remaining, uint32_t layer, const char *error)
{
    printer_set(0, 1, "Bambu P1S", state, reason, progress, remaining, layer, 284, "Desk organizer - PLA Basic",
                state == BUDDY_PRINT_PRINTING || state == BUDDY_PRINT_PREPARING ? 219.6f : 152.0f, state == BUDDY_PRINT_PRINTING || state == BUDDY_PRINT_PREPARING ? 220 : 0,
                state == BUDDY_PRINT_FINISHED || state == BUDDY_PRINT_FAILED ? 41.0f : 55.0f, state == BUDDY_PRINT_FINISHED || state == BUDDY_PRINT_FAILED ? 0 : 55, error);
}

static int printer_scenes(void)
{
    static const uint8_t order[]={0,2,4,7,10};
    sim_apps(2047,order,5);buddy_ui_apply_settings(&settings);
    // Agents idle and nobody waiting, so only the printer can open an app by itself.
    stats.codex.running=stats.claude.running=false;stats.claude.activity.items[1].state[0]=0;snprintf(stats.claude.activity.items[1].state,16,"completed");
    stats.auto_open_apps=stats.auto_open_printer=true;printers_idle();send_stats();live(1500);
    if(buddy_ui_get_state().active_app==BUDDY_APP_PRINTER)return 70;
    // A print starts: the Printer app opens by itself, with the ring, the file and when it will be done.
    bambu(BUDDY_PRINT_PREPARING,0,0,0,0,"");send_stats();live(1400);
    if(buddy_ui_get_state().active_app!=BUDDY_APP_PRINTER||!buddy_ui_get_state().printer_automatic)return 71;save_frame("printer-preparing");
    bambu(BUDDY_PRINT_PRINTING,0,42,6180,118,"");send_stats();live(600);
    if(!find_label(lv_scr_act(),"42")||!find_label(lv_scr_act(),"%")||!find_label(lv_scr_act(),"118")||!find_label(lv_scr_act(),"/ 284"))return 72;save_frame("printer");
    // The switch steps to the next printer and back; the small screen taps the heading instead.
    tap_label(H<400?"Bambu P1S":"Voron 2.4");if(!find_label(lv_scr_act(),"Voron 2.4"))return 73;save_frame("printer-second");tap_label(H<400?"Voron 2.4":"Bambu P1S");
    if(!find_label(lv_scr_act(),"Bambu P1S"))return 74;
    // The Apps menu gains the Printer tile once the PC reports a printer; Home can carry it too.
    tap(46,H-22,90);live(500);if(!buddy_ui_get_state().menu_open)return 75;save_frame("printer-apps");
    lv_obj_t *tile=find_label(lv_scr_act(),BT(BT_PRINTER));if(!tile)return 76;lv_obj_scroll_to_view_recursive(lv_obj_get_parent(tile),LV_ANIM_OFF);live(200);save_frame("printer-apps-scrolled");
    tap_label(BT(BT_PRINTER));live(300);if(buddy_ui_get_state().active_app!=BUDDY_APP_PRINTER||buddy_ui_get_state().menu_open)return 77;
    buddy_ui_select_app(BUDDY_APP_HOME);live(600);save_frame("printer-home");
    // Filament runs out: the alert covers Home. Close leaves it alone and sends nothing.
    music_last_action[0]=0;
    bambu(BUDDY_PRINT_PAUSED,BUDDY_PRINT_REASON_FILAMENT,57,4400,162,"0700_2000_0002_0001");send_stats();live(400);
    if(buddy_ui_get_state().printer_alert!=3||!find_label(lv_scr_act(),BT(BT_PRINT_PAUSED_TITLE)))return 78;save_frame("printer-alert-paused");
    tap_overlay_label(BT(BT_CLOSE));if(buddy_ui_get_state().printer_alert||music_last_action[0])return 79;
    // It carries on and finishes: Show printer opens the app on that printer.
    bambu(BUDDY_PRINT_PRINTING,0,58,4300,163,"");send_stats();live(1200);
    bambu(BUDDY_PRINT_FINISHED,0,100,0,284,"");send_stats();live(400);
    if(buddy_ui_get_state().printer_alert!=1||!find_label(lv_scr_act(),BT(BT_PRINT_FINISHED_TITLE)))return 80;save_frame("printer-alert-finished");
    tap_overlay_label(BT(BT_PRINT_SHOW_PRINTER));if(buddy_ui_get_state().printer_alert||buddy_ui_get_state().active_app!=BUDDY_APP_PRINTER||music_last_action[0])return 81;
    live(400);save_frame("printer-finished");
    // The next print fails with an error code.
    bambu(BUDDY_PRINT_PRINTING,0,12,9000,30,"");send_stats();live(1200);
    bambu(BUDDY_PRINT_FAILED,BUDDY_PRINT_REASON_ERROR,13,0,31,"0300_4000_0002_0001");send_stats();live(400);
    if(buddy_ui_get_state().printer_alert!=2||!find_label(lv_scr_act(),"0300_4000_0002_0001"))return 82;save_frame("printer-alert-failed");
    tap_overlay_label(BT(BT_CLOSE));if(buddy_ui_get_state().printer_alert)return 83;live(300);save_frame("printer-failed");
    // A print someone cancels at the printer stays quiet.
    bambu(BUDDY_PRINT_PRINTING,0,20,8000,50,"");send_stats();live(1200);
    bambu(BUDDY_PRINT_FAILED,BUDDY_PRINT_REASON_USER,20,0,50,"");send_stats();live(400);if(buddy_ui_get_state().printer_alert)return 84;
    // Unreachable, then none set up on the PC.
    bambu(BUDDY_PRINT_OFFLINE,0,0,0,0,"");stats.printers.items[0].nozzle=stats.printers.items[0].bed=NAN;send_stats();live(400);save_frame("printer-offline");
    stats.printers.count=0;send_stats();live(400);if(!find_label(lv_scr_act(),BT(BT_PRINT_NO_PRINTERS_TITLE)))return 85;save_frame("printer-empty");
    buddy_ui_set_connection(BUDDY_PC_OFFLINE,"Home Wi-Fi","192.168.1.40","");live(400);save_frame("printer-pc-offline");
    printf("PASS %dx%d: printer app, automatic opening, printer switching, apps tile, paused, finished and failed alerts, offline and empty states\n",W,H);
    return 0;
}

/* PC Monitor's pixel PC with fixed readings: flat out, a step later, idle, and the PC offline. */
static void monitor_reading(float cpu,float cpu_t,float gpu,float gpu_t,float memory,float vram,double rx){
    send_stats();buddy_stats_t fixed=stats;
    fixed.cpu_usage=cpu;fixed.cpu_temperature=cpu_t;fixed.gpu_usage=gpu;fixed.gpu_temperature=gpu_t;
    fixed.memory_usage=memory;fixed.memory_used_mb=memory/100.f*fixed.memory_total_mb;
    fixed.vram_used_mb=vram/100.f*fixed.vram_total_mb;fixed.network_rx_bps=rx;fixed.network_tx_bps=rx/10;
    buddy_ui_update_stats(&fixed);
}
/* ---------- The Pins app (run with `clawpal_sim <dir> <theme> - pins`) ---------- */
/* Fictional pictures drawn by make-pin-pictures.ps1, read from beside this file. */
static uint8_t *pin_jpeg(const char *name, size_t *size)
{
    const char *file = __FILE__, *slash = strrchr(file, '/'), *back = strrchr(file, '\\');
    if (back > slash) slash = back;
    char path[700];
    snprintf(path, sizeof(path), "%.*s/pins/%s", slash ? (int)(slash - file) : 1, slash ? file : ".", name);
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); exit(1); }
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *data = malloc((size_t)n);
    if (!data || fread(data, 1, (size_t)n, f) != (size_t)n) exit(1);
    fclose(f);
    *size = (size_t)n;
    return data;
}
/* As POST /pin does: check the JPEG, then hand it to the page. */
static int pin_put(uint8_t id, const char *name)
{
    size_t size; uint8_t *jpeg = pin_jpeg(name, &size); uint16_t w, h;
    if (!buddy_pin_jpeg_info(jpeg, size, &w, &h) || !buddy_pin_size_fits(w, h, W, H)) { fprintf(stderr, "%s is not a pin picture\n", name); return 1; }
    return buddy_pins_page_put(id, jpeg, size) ? 0 : 1;
}
static void pin_set(unsigned slot, uint8_t id, const char *name)
{
    buddy_pin_t *p = &stats.pins.items[slot];
    *p = (buddy_pin_t){ .id = id };
    snprintf(p->name, sizeof(p->name), "%s", name);
    if (stats.pins.count <= slot) stats.pins.count = (uint8_t)(slot + 1);
}
/* A pin's name in the heading, which a narrow screen may end with dots. */
static bool shows_title_in(lv_obj_t *root, const char *name)
{
    if (lv_obj_has_flag(root, LV_OBJ_FLAG_HIDDEN)) return false;
    if (lv_obj_check_type(root, &lv_label_class)) {
        const char *text = lv_label_get_text(root); size_t n = strlen(text);
        if (!strcmp(text, name) || (n > 3 && !strcmp(text + n - 3, "...") && !strncmp(text, name, n - 3))) return true;
    }
    for (uint32_t i = 0; i < lv_obj_get_child_cnt(root); ++i) if (shows_title_in(lv_obj_get_child(root, i), name)) return true;
    return false;
}
static bool shows_title(const char *name) { return shows_title_in(lv_scr_act(), name); }
/* The picture's viewport: the first child of the page's well, the wide child with arrows in it. */
static lv_obj_t *pin_viewport(void)
{
    lv_obj_t *trash = find_label(lv_scr_act(), LV_SYMBOL_TRASH);
    if (!trash) return NULL;
    lv_obj_t *page = lv_obj_get_parent(lv_obj_get_parent(trash));
    for (uint32_t i = 0; i < lv_obj_get_child_cnt(page); ++i) {
        lv_obj_t *child = lv_obj_get_child(page, i);
        if (!lv_obj_has_flag(child, LV_OBJ_FLAG_HIDDEN) && lv_obj_get_width(child) > W / 2 && lv_obj_get_height(child) > H / 3 &&
            lv_obj_get_child_cnt(child) > 2) return lv_obj_get_child(child, 0);
    }
    return NULL;
}
/* A finger across the picture: a move every touch read, as a finger gives; a read without
 * movement restarts LVGL's gesture. */
static void pin_swipe(int from_x, int to_x)
{
    lv_obj_t *viewport = pin_viewport(); lv_area_t a; lv_obj_get_coords(viewport, &a);
    int y = (a.y1 + a.y2) / 2;
    touch_x = from_x; touch_y = y; touch_state = LV_INDEV_STATE_PRESSED;
    if (events) fprintf(events, "tap %.4f %d %d 160.0\n", rec_time(), from_x, y);
    wait_ms(30);
    for (int s = 1; s <= 16; ++s) { touch_x = from_x + (to_x - from_x) * s / 16; wait_ms(8); }
    touch_state = LV_INDEV_STATE_RELEASED; wait_ms(20); live(300);
}
static int pins_scenes(void)
{
    static const uint8_t order[] = {0,2,4,7,11};
    sim_apps(4095, order, 5); buddy_ui_apply_settings(&settings);
    // Agents idle and nobody waiting, so nothing else opens by itself.
    stats.codex.running = stats.claude.running = false; stats.claude.activity.items[1].state[0] = 0; snprintf(stats.claude.activity.items[1].state, 16, "completed");
    stats.auto_open_pins = true;
    stats.pins = (buddy_pins_t){ .present = true }; snprintf(stats.pins.hotkey, sizeof(stats.pins.hotkey), "Win+Alt+P");
    send_stats(); live(600);
    // Nothing pinned yet: the page explains the PC's shortcut.
    if (!buddy_ui_select_app(BUDDY_APP_PINS)) return 101;
    live(600); if (!find_label(lv_scr_act(), BT(BT_PINS_EMPTY_TITLE))) return 102; save_frame("pins-empty");
    // A pin arrives while the app is open; with one pin there is no Remove all and no dots.
    pin_set(0, 41, "Harbor CI - Google Chrome"); send_stats(); if (pin_put(41, W < 480 ? "dashboard-small.jpg" : "dashboard.jpg")) return 103;
    live(600); if (!shows_title("Harbor CI - Google Chrome") || find_label(lv_scr_act(), BT(BT_PINS_REMOVE_ALL))) return 104;
    save_frame("pins-one");
    // A tap shows it pixel for pixel, and a drag pans it.
    lv_obj_t *viewport = pin_viewport(); if (!viewport) return 106;
    lv_area_t a; lv_obj_get_coords(viewport, &a); tap((a.x1 + a.x2) / 2, (a.y1 + a.y2) / 2, 80); live(400);
    if (!find_label(lv_scr_act(), "1:1")) return 107;
    viewport = pin_viewport();
    lv_coord_t before = lv_obj_get_scroll_x(viewport);
    pin_swipe((a.x1 + a.x2) / 2 + 60, (a.x1 + a.x2) / 2 - 60);
    if (lv_obj_get_scroll_x(viewport) <= before) return 108;
    save_frame("pins-full");
    tap((a.x1 + a.x2) / 2, (a.y1 + a.y2) / 2, 80); live(400); if (find_label(lv_scr_act(), "1:1")) return 109;
    // Away on Home, a pin made now opens the app by itself, on that pin.
    buddy_ui_select_app(BUDDY_APP_HOME); live(600);
    pin_set(1, 42, "#launch-room - Team Chat"); send_stats(); if (pin_put(42, W < 480 ? "chat-small.jpg" : "chat.jpg")) return 110; live(600);
    if (buddy_ui_get_state().active_app != BUDDY_APP_PINS || !shows_title("#launch-room - Team Chat") || !find_label(lv_scr_act(), BT(BT_PINS_REMOVE_ALL))) return 111;
    save_frame("pins-two");
    // A small selection grows to fill the well.
    pin_set(2, 43, "Focus timer"); send_stats(); if (pin_put(43, "timer.jpg")) return 112; live(600);
    if (!shows_title("Focus timer")) return 113;
    save_frame("pins-small");
    // The arrows step through pins, wrapping round; a swipe does too.
    tap_label(LV_SYMBOL_LEFT); if (!shows_title("#launch-room - Team Chat")) return 114;
    lv_obj_get_coords(pin_viewport(), &a); pin_swipe(a.x1 + (a.x2 - a.x1) * 3 / 4, a.x1 + (a.x2 - a.x1) / 4);
    if (!shows_title("Focus timer")) return 115;
    tap_label(LV_SYMBOL_RIGHT); if (!shows_title("Harbor CI - Google Chrome")) return 116;
    tap_label(LV_SYMBOL_LEFT);
    // Remove asks first, tells the PC and leaves at once.
    tap_label(LV_SYMBOL_TRASH); if (!find_label(lv_scr_act(), BT(BT_PIN_REMOVE_TITLE))) return 117; save_frame("pins-remove");
    tap_overlay_label(BT(BT_PIN_REMOVE)); live(600);
    if (pin_removed != 43 || shows_title("Focus timer") || !shows_title("#launch-room - Team Chat")) return 118;
    stats.pins.count = 2; send_stats(); live(400);
    // Remove all asks once, tells the PC and empties the page; Keep leaves everything.
    tap_label(BT(BT_PINS_REMOVE_ALL)); if (!find_label(lv_scr_act(), BT(BT_PINS_REMOVE_ALL_TITLE))) return 119; save_frame("pins-remove-all");
    tap_overlay_label(BT(BT_PIN_KEEP)); live(300); if (pin_cleared || !shows_title("#launch-room - Team Chat")) return 120;
    tap_label(BT(BT_PINS_REMOVE_ALL)); tap_overlay_label(BT(BT_PIN_REMOVE)); live(600);
    if (pin_cleared != 1 || !find_label(lv_scr_act(), BT(BT_PINS_EMPTY_TITLE))) return 121;
    // The PC still lists them until it hears; they stay gone here, and come back only as new pins.
    send_stats(); live(400); if (!find_label(lv_scr_act(), BT(BT_PINS_EMPTY_TITLE))) return 122;
    stats.pins.count = 0; send_stats(); live(400);
    pin_set(0, 44, "Harbor CI - Google Chrome"); send_stats(); if (pin_put(44, W < 480 ? "dashboard-small.jpg" : "dashboard.jpg")) return 123; live(600);
    if (!shows_title("Harbor CI - Google Chrome")) return 124;
    // The Apps menu carries the tile; Home can too.
    tap(46, H - 22, 90); live(500); if (!buddy_ui_get_state().menu_open) return 125;
    lv_obj_t *tile = find_label(lv_scr_act(), BT(BT_PINS)); if (!tile) return 126;
    lv_obj_scroll_to_view_recursive(lv_obj_get_parent(tile), LV_ANIM_OFF); live(200); save_frame("pins-apps");
    buddy_ui_select_app(BUDDY_APP_HOME); live(600); save_frame("pins-home");
    buddy_ui_select_app(BUDDY_APP_PINS); live(600);
    buddy_ui_set_connection(BUDDY_PC_OFFLINE, "Home Wi-Fi", "192.168.1.40", ""); live(400);
    if (!find_label(lv_scr_act(), BT(BT_PINS_OFFLINE_TITLE))) return 127; save_frame("pins-offline");
    printf("PASS %dx%d: pins app, empty state, one pin, 1:1 and panning, auto-open, small, arrows, swipe, remove, remove all, apps tile, offline\n", W, H);
    return 0;
}

static int monitor_scenes(void)
{
    // Nobody waiting, so no overlay covers the page; wait_ms keeps the simulated feed from replacing the readings.
    stats.codex.running=stats.claude.running=false;snprintf(stats.claude.activity.items[1].state,16,"completed");send_stats();live(1000);
    if(!buddy_ui_select_app(BUDDY_APP_MONITOR)||buddy_ui_get_state().needs_you)return 90;
    monitor_reading(100,93,99,88,91,97,3e7);wait_ms(3000);
    if(!find_label(lv_scr_act(),"93\xC2\xB0" "C")||!find_label(lv_scr_act(),"88\xC2\xB0" "C"))return 91;save_frame("monitor-busy");
    wait_ms(140);save_frame("monitor-busy-next");
    monitor_reading(2,38,1,33,18,4,300);wait_ms(700);save_frame("monitor-idle");
    buddy_ui_set_connection(BUDDY_PC_OFFLINE,"Home Wi-Fi","192.168.1.40","");wait_ms(400);save_frame("monitor-offline");
    printf("PASS %dx%d: monitor pixel PC busy, idle and offline\n",W,H);
    return 0;
}

/* Synced lyrics as POST /lyrics delivers them: a fictional song written for these frames. A NULL
 * line stands for one the PC found the fonts can't draw. */
static buddy_lyrics_t *sim_lyrics(uint32_t id,bool synced,const uint32_t *times,const char *const *lines,unsigned count){
    buddy_lyrics_t *lyrics=calloc(1,sizeof(*lyrics));if(!lyrics)exit(1);
    lyrics->id=id;lyrics->synced=synced;
    for(unsigned i=0;i<count;++i){const char *text=lines[i]?lines[i]:"";size_t size=strlen(text);
        lyrics->lines[i]=(buddy_lyric_line_t){synced?times[i]:0,lyrics->used,lines[i]==NULL};
        memcpy(lyrics->text+lyrics->used,text,size+1);lyrics->used+=(uint32_t)size+1;++lyrics->count;}
    return lyrics;
}
static uint32_t lyric_anchor;
/* A reference point: the song is at position now on the display's clock, as the PC would send it. */
static bool lyric_auto;
static void lyrics_at(uint8_t status,uint32_t id,uint32_t position,bool playing){
    stats.music.lyrics=(buddy_lyrics_sync_t){.present=true,.playing=playing,.auto_open=lyric_auto,.status=status,.id=id,.anchor=++lyric_anchor,
        .position_ms=position,.at_ms=lv_tick_get()};
    stats.music.playing=playing;send_stats();
}
/* A visible label starting with the line's first words: small screens end long lines with dots. */
static lv_obj_t *find_prefix(lv_obj_t *root,const char *text){
    if(lv_obj_has_flag(root,LV_OBJ_FLAG_HIDDEN))return NULL;
    size_t n=strlen(text)<14?strlen(text):14;
    if(lv_obj_check_type(root,&lv_label_class)&&strlen(lv_label_get_text(root))>=n&&!strncmp(lv_label_get_text(root),text,n)&&(n||!lv_label_get_text(root)[0]))return root;
    for(uint32_t i=0;i<lv_obj_get_child_cnt(root);++i){lv_obj_t *found=find_prefix(lv_obj_get_child(root,i),text);if(found)return found;}return NULL;
}
static bool shows_line(const char *text){return find_prefix(lv_scr_act(),text)!=NULL;}
/* The lit line: the reel shows the lines around it too, dimmed. */
static bool sings(const char *text){
    lv_obj_t *label=find_prefix(lv_scr_act(),text);
    return label&&lv_obj_get_style_text_color(label,LV_PART_MAIN).full==lv_color_hex(BUDDY_COLOR_TEXT).full&&
        lv_obj_get_style_text_opa(label,LV_PART_MAIN)==LV_OPA_COVER;
}
/* `clawpal_sim <dir> <theme> - lyrics`: the Media app's Lyrics view, on its own so the main run's frames keep their timing. */
static int lyrics_scenes(void){
    static const uint32_t times[]={12000,16500,21000,24000,28500,33000,37000};
    static const char *const words[]={"Headlights on the harbour road","The radio hums a golden glow","",
        "We chase the last light down the coast, past every lamp along the sea wall","Till the evening lets us go",NULL,"Golden hour, drive me home"};
    if(!buddy_ui_select_app(BUDDY_APP_MUSIC))return 70;live(1400);
    // Offered while the PC has lyrics on: the button appears, nothing else moves until it is tapped.
    lyrics_at(BUDDY_LYRICS_LOADING,0,0,true);stats.music.lyrics.anchor=0;send_stats();live(400);
    if(!shows_line(BT(BT_LYRICS)))return 71;save_frame("lyrics-offered");
    tap_label(BT(BT_LYRICS));if(!shows_line(BT(BT_LOOKING_FOR_LYRICS)))return 72;
    // The credit sits in the footer; smaller screens keep only the transport beside the lines.
    if(!shows_line(BT(BT_LYRICS_CREDIT)))return 86;
    if(W<800&&visible_slider(0))return 87;
    if(W>=800&&!visible_slider(0))return 88;
    save_frame("lyrics-loading");
    // Synced: the display counts on from the reference point by itself; each line lights 150 ms early.
    buddy_ui_set_lyrics(sim_lyrics(501,true,times,words,7));
    lyrics_at(BUDDY_LYRICS_SYNCED,501,15000,true);live(1300);
    if(!sings(words[0])||!shows_line(words[1]))return 73;
    // The next line slides up into place: caught mid-slide, then settled.
    live(150);if(!sings(words[1]))return 74;
    save_frame("lyrics-sliding");
    live(300);save_frame("lyrics-synced");
    // No telemetry for a while: the lines keep time on the display's own clock.
    live(7400);if(!sings(words[3]))return 75;save_frame("lyrics-long-line");
    // A seek is a new reference point: the new line lights at once; an unreadable line is a note.
    lyrics_at(BUDDY_LYRICS_SYNCED,501,33400,true);live(400);if(!sings(LV_SYMBOL_AUDIO)||!shows_line(words[6]))return 76;save_frame("lyrics-note");
    // Paused, the line stays put however long the pause.
    lyrics_at(BUDDY_LYRICS_SYNCED,501,25000,false);live(4000);if(!sings(words[3]))return 77;save_frame("lyrics-paused");
    // Before the first line, a note and the line to come.
    lyrics_at(BUDDY_LYRICS_SYNCED,501,2000,true);live(400);if(!sings(LV_SYMBOL_AUDIO)||!shows_line(words[0]))return 78;save_frame("lyrics-intro");
    // Plain lyrics scroll as one column.
    static const char *const verses[]={"Salt on the window, sun on the dash","Counting the bridges as they flash","",
        "Every mile a little slower","Every song a little louder","","Golden hour, golden hour","Drive me home before it's over",
        "","Harbour lights are coming on","Hold the note until it's gone"};
    buddy_ui_set_lyrics(sim_lyrics(502,false,NULL,verses,11));lyrics_at(BUDDY_LYRICS_PLAIN,502,40000,true);live(400);
    if(H>=400&&!shows_line(BT(BT_LYRICS_NOT_SYNCED)))return 79;save_frame("lyrics-plain");
    // A swipe on the lyrics scrolls them; at their end it carries on into the page on small screens.
    {lv_obj_t *first=find_prefix(lv_scr_act(),verses[0]);
     if(!first){fprintf(stderr,"Plain lyrics are not shown\n");return 84;}
     lv_obj_t *panel=lv_obj_get_parent(first);lv_area_t a;lv_obj_get_coords(panel,&a);
     int x=(a.x1+a.x2)/2,top=a.y1+8,bottom=a.y2-8;if(bottom>H-52)bottom=H-52;
     touch_x=x;touch_y=bottom;touch_state=LV_INDEV_STATE_PRESSED;step(60);
     for(int y=bottom;y>top;y-=4){touch_y=y;step(12);}touch_state=LV_INDEV_STATE_RELEASED;step(600);
     if(lv_obj_get_scroll_y(panel)<=0)return 85;save_frame("lyrics-plain-scrolled");}
    lyrics_at(BUDDY_LYRICS_NONE,0,0,true);live(300);if(!shows_line(BT(BT_NO_LYRICS_FOUND)))return 80;save_frame("lyrics-none");
    lyrics_at(BUDDY_LYRICS_UNSUPPORTED,0,0,true);live(300);if(!shows_line(BT(BT_LYRICS_UNSUPPORTED)))return 81;save_frame("lyrics-unsupported");
    // Closing brings the cover back; switching lyrics off takes the button away too.
    lyrics_at(BUDDY_LYRICS_SYNCED,501,17000,true);live(300);
    lv_obj_t *button=find_label(lv_scr_act(),BT(BT_LYRICS));if(button)lv_obj_scroll_to_view_recursive(button,LV_ANIM_OFF);
    tap_label(BT(BT_LYRICS));if(shows_line(words[1])||shows_line(BT(BT_LYRICS_CREDIT)))return 82;
    if(!visible_slider(0))return 89;save_frame("lyrics-closed");
    // Auto-open: a new song whose lyrics arrive opens them by itself; a song without closes them.
    lyric_auto=true;snprintf(stats.music.title,sizeof(stats.music.title),"Coastline Night Run");
    lyrics_at(BUDDY_LYRICS_LOADING,0,0,true);live(300);if(shows_line(BT(BT_LYRICS_CREDIT)))return 90;
    buddy_ui_set_lyrics(sim_lyrics(503,true,times,words,7));lyrics_at(BUDDY_LYRICS_SYNCED,503,13000,true);live(500);
    if(!shows_line(BT(BT_LYRICS_CREDIT))||!sings(words[0]))return 91;save_frame("lyrics-auto-open");
    snprintf(stats.music.title,sizeof(stats.music.title),"Harbour Interlude");
    lyrics_at(BUDDY_LYRICS_NONE,0,0,true);live(400);if(shows_line(BT(BT_LYRICS_CREDIT)))return 92;save_frame("lyrics-auto-closed");
    // The same song's lyrics found and then lost (an older PC app saw two lengths for one song):
    // auto-open never leaves "No lyrics found" up, and doesn't flap when they come back.
    snprintf(stats.music.title,sizeof(stats.music.title),"Ca\xc5\x82" "e lata");
    buddy_ui_set_lyrics(sim_lyrics(505,true,times,words,7));lyrics_at(BUDDY_LYRICS_SYNCED,505,13000,true);live(400);
    if(!shows_line(BT(BT_LYRICS_CREDIT)))return 95;
    lyrics_at(BUDDY_LYRICS_NONE,0,0,true);live(400);if(shows_line(BT(BT_LYRICS_CREDIT))||shows_line(BT(BT_NO_LYRICS_FOUND)))return 96;
    lyrics_at(BUDDY_LYRICS_SYNCED,505,15000,true);live(400);if(shows_line(BT(BT_LYRICS_CREDIT)))return 97;
    // A tap decides for the rest of the song: closed by hand, the next lyrics for it don't reopen.
    snprintf(stats.music.title,sizeof(stats.music.title),"Lighthouse Waltz");
    buddy_ui_set_lyrics(sim_lyrics(504,true,times,words,7));lyrics_at(BUDDY_LYRICS_SYNCED,504,13000,true);live(400);
    if(!shows_line(BT(BT_LYRICS_CREDIT)))return 93;
    tap_label(BT(BT_LYRICS));lyrics_at(BUDDY_LYRICS_SYNCED,504,14000,true);live(400);if(shows_line(BT(BT_LYRICS_CREDIT)))return 94;
    lyric_auto=false;
    memset(&stats.music.lyrics,0,sizeof(stats.music.lyrics));send_stats();live(400);if(shows_line(BT(BT_LYRICS)))return 83;save_frame("lyrics-off");
    return 0;
}
/* What app scenes in scenes/ may use (sim_scene.h). */
buddy_stats_t *sim_stats(void){return &stats;}
void sim_send(void){send_stats();}
void sim_live(double ms){live(ms);}
void sim_save(const char *name){save_frame(name);}
bool sim_shows(const char *text){return find_label(lv_scr_act(),text)!=NULL;}
static bool find_part(lv_obj_t *root,const char *text){
    if(lv_obj_has_flag(root,LV_OBJ_FLAG_HIDDEN))return false;
    if(lv_obj_check_type(root,&lv_label_class)&&strstr(lv_label_get_text(root),text))return true;
    for(uint32_t i=0;i<lv_obj_get_child_cnt(root);++i)if(find_part(lv_obj_get_child(root,i),text))return true;return false;
}
bool sim_shows_part(const char *text){return find_part(lv_scr_act(),text);}
void sim_tap(const char *text){tap_label(text);}
void sim_tap_overlay(const char *text){tap_overlay_label(text);}
void sim_set_location(const char *name,double latitude,double longitude){snprintf(settings.city,sizeof(settings.city),"%s",name?name:"");settings.latitude=latitude;settings.longitude=longitude;buddy_ui_apply_settings(&settings);live(100);}
void sim_set_clock_24h(bool on){settings.use_24h=on;buddy_ui_apply_settings(&settings);live(100);}
void sim_open_menu(void){buddy_ui_select_app(BUDDY_APP_HOME);live(600);tap(46,H-22,90);live(500);}
void sim_scroll(void){scroll_page();}
int sim_width(void){return W;}
bool sim_open(const char *key){
    const buddy_app_def_t *app=buddy_apps_find_key(key);
    if(!app||!buddy_ui_select_app((buddy_app_t)app->id))return false;
    live(1400);return buddy_ui_get_state().active_app==app->id;
}

int main(int argc,char **argv){
    if(argc<2)return 2;snprintf(out_dir,sizeof(out_dir),"%s",argv[1]);
    for(unsigned i=0;argc>2&&i<BUDDY_THEME_COUNT;++i)if(!strcmp(argv[2],buddy_theme_ids[i]))sim_theme=(uint8_t)i;
    for(unsigned i=0;argc>3&&i<BUDDY_ACCENT_COUNT;++i)if(!strcmp(argv[3],buddy_accent_ids[i]))sim_accent=(uint8_t)i;
    sim_hide_frame=argc>4&&!strcmp(argv[4],"noframe");
    static const uint8_t order[]={0,2,4,7,6};boot(order,5);
    if(argc>4&&!strcmp(argv[4],"printer"))return printer_scenes();
    if(argc>4&&!strcmp(argv[4],"pins"))return pins_scenes();
    if(argc>4&&!strcmp(argv[4],"monitor"))return monitor_scenes();
    // An app's own scenes: scenes/<key>.c.
    if(argc>5&&!strcmp(argv[4],"app")){
        // Nobody waiting, so no alert covers the app.
        stats.codex.running=stats.claude.running=false;snprintf(stats.claude.activity.items[1].state,16,"completed");send_stats();live(1000);
        if(buddy_ui_get_state().needs_you)return 79;
        return sim_app_scene(argv[5]);}
    music_playing("Golden Hour Drive","Neon Harbor","Coastline Sessions",71,204);send_stats();
    // A task waiting for an answer covers every app; Show on PC asks the companion to bring it forward.
    live(400);if(!buddy_ui_get_state().needs_you||!find_label(lv_scr_act(),BT(BT_CLAUDE_CODE_NEEDS_YOU)))return 40;
    if(argc>4&&!strcmp(argv[4],"lyrics")){tap_overlay_label(BT(BT_SHOW_ON_PC));music_reply();live(1000);return lyrics_scenes();}
    save_frame("needs-you");
    tap_overlay_label(BT(BT_SHOW_ON_PC));if(strcmp(music_last_action,"focus")||music_last_value!=BUDDY_APP_CLAUDE||buddy_ui_get_state().needs_you)return 41;
    music_reply();live(1000);if(buddy_ui_get_state().needs_you)return 42;
    starter_deck(7,8);send_stats();
    const char *names[]={"monitor","clock","music","timer","codex","home","weather","claude","shortcuts","audio","printer","pins"};
    _Static_assert(sizeof(names)/sizeof(names[0])==BUDDY_APP_COUNT,"a frame name for every app");
    for(int app=0;app<BUDDY_APP_COUNT;++app){
        // The Printer app has its own run (argument "printer"), so these frames stay comparable with older builds.
        if(app==BUDDY_APP_PRINTER||app==BUDDY_APP_PINS)continue;
        if(!buddy_ui_select_app((buddy_app_t)app))return 3;live(1400);if(buddy_ui_get_state().active_app!=(unsigned)app)return 4;
        save_frame(names[app]);
        if(W<800){for(int i=0;i<4;++i)scroll_page();char name[60];snprintf(name,sizeof(name),"%s-scrolled",names[app]);save_frame(name);}
        if(app==BUDDY_APP_TIMER){
            // Start sits beside the ring on the first view; scroll back to it.
            lv_obj_t *start=find_label(lv_scr_act(),BT(BT_START));if(start)lv_obj_scroll_to_y(lv_obj_get_parent(lv_obj_get_parent(start)),0,LV_ANIM_OFF);
            tap_label(BT(BT_START));if(!buddy_ui_get_state().timer_running)return 22;live(72000);save_frame("timer-running");
            lv_obj_t *pause=find_label(lv_scr_act(),BT(BT_PAUSE));if(pause)lv_obj_scroll_to_view_recursive(pause,LV_ANIM_OFF);tap_label(BT(BT_PAUSE));if(buddy_ui_get_state().timer_running)return 23;}
        if(app==BUDDY_APP_MUSIC){
            tap_label(LV_SYMBOL_NEXT);if(music_command_pending!=2)return 24;music_reply();live(1000);
            lv_obj_t *seek=visible_slider(0),*volume=visible_slider(1);if(!seek||!volume)return 25;
            drag_slider(seek,10,50);if(strcmp(music_last_action,"seek")||abs((int)music_last_value-(int)stats.music.duration_s/2)>8)return 26;
            stats.music.position_s=music_last_value;music_reply();live(1000);
            // A slider released while another command is in flight sends once Spotify answers.
            tap_label(LV_SYMBOL_SHUFFLE);if(strcmp(music_last_action,"shuffle"))return 27;
            drag_slider(volume,64,25);if(strcmp(music_last_action,"shuffle"))return 28;
            stats.music.shuffle=false;music_reply();live(1000);if(strcmp(music_last_action,"volume")||abs((int)music_last_value-25)>4)return 29;
            stats.music.volume=music_last_value;music_reply();live(1000);
            tap_label(LV_SYMBOL_LOOP);if(strcmp(music_last_action,"repeat"))return 30;stats.music.repeat=1;music_reply();live(1000);
            save_frame("music-controls");
            // Any Windows player fills the page; an uploaded cover replaces the crab while its ID matches.
            buddy_ui_set_album_art(77,160,sample_cover());snprintf(stats.music.source,sizeof(stats.music.source),"Apple Music");stats.music.art_id=77;
            send_stats();live(400);if(!find_label(lv_scr_act(),"Apple Music"))return 38;save_frame("music-cover");
            stats.music.art_id=78;send_stats();live(400);save_frame("music-cover-pending");
            snprintf(stats.music.source,sizeof(stats.music.source),"Spotify");stats.music.art_id=0;send_stats();
            buddy_music_t current=stats.music;
            snprintf(stats.music.title,sizeof(stats.music.title),"Midnight Ferry to the Lighthouse Islands (Extended Harbour Mix)");
            send_stats();live(400);save_frame("music-long");stats.music=current;send_stats();
            stats.music.playing=false;stats.music.art_color=0;send_stats();live(400);save_frame("music-paused");
            buddy_music_t playing=stats.music;memset(&stats.music,0,sizeof(stats.music));send_stats();live(400);save_frame("music-idle");
            stats.music=playing;stats.music.playing=true;stats.music.art_color=0x3FA9F5;send_stats();
        }
        if(app==BUDDY_APP_WEATHER){
            // Forecast tabs page with arrows; every size reaches all three views.
            const char *views[]={BT(BT_24_HOURS),BT(BT_5_DAYS),BT(BT_NOW)},*frames[]={"weather-hours","weather-days",NULL};
            for(int v=0;v<3;++v){lv_obj_t *tab=find_label(lv_scr_act(),views[v]);if(!tab)return 35;lv_obj_scroll_to_view_recursive(tab,LV_ANIM_OFF);live(100);
                tap_label(views[v]);live(300);if(frames[v])save_frame(frames[v]);
                if(v==0){lv_obj_t *next=find_label(lv_scr_act(),LV_SYMBOL_RIGHT);if(!next)return 36;lv_obj_scroll_to_view_recursive(next,LV_ANIM_OFF);live(100);
                    tap_label(LV_SYMBOL_RIGHT);if(!find_label(lv_scr_act(),LV_SYMBOL_LEFT))return 37;save_frame("weather-hours-next");}}
        }
        if(app==BUDDY_APP_SHORTCUTS){
            lv_obj_t *page=lv_obj_get_parent(lv_obj_get_parent(find_label(lv_scr_act(),BT(BT_MUTE_MIC))));lv_obj_scroll_to_y(page,0,LV_ANIM_OFF);live(100);
            // A tap names the tile and the deck it came from; the reply lights the toggle.
            music_last_action[0]=0;tap_label(BT(BT_MUTE_MIC));if(strcmp(music_last_action,"shortcut")||music_last_value!=(7U<<5|0U))return 53;
            stats.shortcuts.on=1;music_reply();send_stats();live(250);save_frame("shortcuts-done");
            live(1500);if(!find_label(lv_scr_act(),BT(BT_MIC_MUTED)))return 54;save_frame("shortcuts-mic-muted");
            // Holding a volume tile repeats while the PC keeps answering; letting go adds no extra step.
            lv_obj_t *up=lv_obj_get_parent(find_label(lv_scr_act(),BT(BT_VOLUME_UP)));lv_area_t a;lv_obj_get_coords(up,&a);
            int before=music_sends;touch_x=(a.x1+a.x2)/2;touch_y=(a.y1+a.y2)/2;touch_state=LV_INDEV_STATE_PRESSED;
            for(int i=0;i<8;++i){step(150);if(music_command_pending){music_reply();send_stats();}}
            touch_state=LV_INDEV_STATE_RELEASED;step(50);if(music_command_pending){music_reply();send_stats();}
            int held=music_sends-before;step(300);
            if(held<3||music_sends-before!=held||music_last_value!=(7U<<5|3U))return 55;live(1200);
            // A failure flashes the tile and says why.
            // On the smallest screen these tiles sit on the second view, one swipe down.
            if(H<400){lv_obj_scroll_to_y(page,H-44,LV_ANIM_OFF);live(100);}
            tap_label(BT(BT_LOCK_PC));if(music_last_value!=(7U<<5|6U))return 56;
            ++stats.music.control_id;stats.music.control_ok=false;snprintf(stats.music.control_error,sizeof(stats.music.control_error),"failed");
            music_command_pending=0;send_stats();live(250);if(!find_label(lv_scr_act(),BT(BT_COULDN_T_RUN_THAT_SHORTCUT)))return 57;save_frame("shortcuts-failed");
            stats.music.control_error[0]=0;live(3500);
            // While the PC is locked only the sound and media tiles stay live.
            stats.away=true;send_stats();live(400);save_frame("shortcuts-locked");
            if(H<400){lv_obj_scroll_to_y(page,H-44,LV_ANIM_OFF);live(100);}
            int sends=music_sends;tap_tile_after(BT(BT_LOCK_PC));if(music_sends!=sends||!find_label(lv_scr_act(),BT(BT_PC_IS_LOCKED)))return 58;
            stats.away=false;send_stats();live(3500);
            // Every deck size keeps the whole grid in view, or in whole views on the smallest screen.
            starter_deck(8,6);send_stats();live(400);save_frame("shortcuts-6");
            starter_deck(9,8);send_stats();live(400);save_frame("shortcuts-8");
            starter_deck(10,16);
            deck_tile(8,BUDDY_SHORTCUT_ICON_APP,"accent","Notes","",false,false,false);sim_deck.tiles[8].app_icon=true;
            deck_tile(9,BUDDY_SHORTCUT_ICON_GLOBE,"teal","Forecast site","",false,false,false);
            deck_tile(10,BUDDY_SHORTCUT_ICON_FOLDER,"amber","Projects","",false,false,false);
            deck_tile(11,BUDDY_SHORTCUT_ICON_KEYBOARD,"pink","Push to talk","",false,false,false);
            deck_tile(12,BUDDY_SHORTCUT_ICON_TASK_MANAGER,"grey","Task Manager","",false,false,false);
            deck_tile(13,BUDDY_SHORTCUT_ICON_DESKTOP,"blue","Show desktop","",false,false,false);
            deck_tile(15,BUDDY_SHORTCUT_ICON_STAR,"orange","","",false,false,false);
            send_deck(10,16);if(!buddy_shortcuts_page_set_icon(10,8,sample_icon())||buddy_shortcuts_page_set_icon(9,8,sample_icon()))return 59;
            send_stats();live(400);save_frame("shortcuts-16");
            if(W<800){for(int i=0;i<2;++i)scroll_page();save_frame("shortcuts-16-scrolled");lv_obj_scroll_to_y(page,0,LV_ANIM_OFF);}
            // Before a deck arrives, with an older PC app, and with nothing set up.
            stats.shortcuts.present=false;send_stats();live(400);save_frame("shortcuts-old-pc");
            memset(&sim_deck,0,sizeof(sim_deck));send_deck(11,12);send_stats();live(400);
            if(!find_label(lv_scr_act(),BT(BT_ADD_SHORTCUTS_IN_CLAWPAL_ON_YOUR_PC)))return 60;save_frame("shortcuts-empty");
            starter_deck(12,8);send_stats();live(400);
        }
        if(app==BUDDY_APP_AUDIO){
            // The generic swipe above moved a fader on the smaller screens; let its hold run out.
            base_mixer(5);send_stats();live(2400);send_stats();live(400);
            if(!buddy_audio_page_set_icon(3,sample_icon()))return 61;mixer_icons();live(100);save_frame("audio");
            // A finger dragged up a fader raises that app alone; the page sends the newest level.
            lv_obj_t *level=find_label(lv_scr_act(),"80%");if(!level)return 69;
            lv_obj_t *strip=lv_obj_get_parent(level);
            lv_area_t a;lv_obj_get_coords(strip,&a);int x=(a.x1+a.x2)/2,y=(a.y1+a.y2)/2;
            music_last_action[0]=0;touch_x=x;touch_y=y;touch_state=LV_INDEV_STATE_PRESSED;step(60);
            for(int i=1;i<=12;++i){touch_y=y-i*4;step(16);}
            touch_state=LV_INDEV_STATE_RELEASED;step(200);
            if(strcmp(music_last_action,"mixer_volume")||(music_last_value>>7)!=4U||(music_last_value&127U)<=80U)return 62;
            unsigned raised=music_last_value&127U;char shown[8];snprintf(shown,sizeof(shown),"%u%%",raised);
            // Telemetry still reporting the old level does not pull the fader back while it is held.
            send_stats();live(300);if(!find_label(lv_scr_act(),shown))return 63;save_frame("audio-dragged");
            stats.mixer.channels[2].volume=(uint8_t)raised;send_stats();live(2200);if(!find_label(lv_scr_act(),shown))return 64;
            // Mute sits under each fader; Discord is muted, so its button unmutes it.
            lv_obj_t *muted=find_label(lv_scr_act(),BT(BT_MUTED));if(!muted)return 65;
            lv_obj_t *discord=lv_obj_get_parent(muted);lv_obj_t *button=lv_obj_get_child(discord,(int32_t)lv_obj_get_child_cnt(discord)-1);
            lv_obj_get_coords(button,&a);music_last_action[0]=0;tap((a.x1+a.x2)/2,(a.y1+a.y2)/2,90);live(200);
            if(strcmp(music_last_action,"mixer_mute")||music_last_value!=(5U<<1))return 66;
            stats.mixer.channels[3].muted=false;send_stats();live(2400);
            stats.mixer.channels[0].muted=true;send_stats();live(400);save_frame("audio-muted");
            if(strcmp(buddy_audio_page_status(),BT(BT_SOUND_MUTED)))return 67;
            stats.mixer.channels[0].muted=false;
            // More channels than fit leave the next strip peeking in; the row scrolls sideways.
            base_mixer(8);send_stats();live(500);save_frame("audio-many");
            lv_obj_t *row=lv_obj_get_parent(lv_obj_get_parent(find_label(lv_scr_act(),"62%")));
            lv_obj_scroll_to_x(row,LV_COORD_MAX,LV_ANIM_OFF);live(300);save_frame("audio-many-scrolled");lv_obj_scroll_to_x(row,0,LV_ANIM_OFF);
            // Nothing playing: the output and the microphone alone, centred.
            base_mixer(5);stats.mixer.count=1;mixer_channel(1,BUDDY_MIXER_MIC,"",70,false,5);send_stats();live(500);save_frame("audio-two");
            stats.mixer.present=false;send_stats();live(400);if(!find_label(lv_scr_act(),BT(BT_UPDATE_CLAWPAL_ON_YOUR_PC)))return 68;save_frame("audio-old-pc");
            base_mixer(5);send_stats();live(400);
        }
        if(app==BUDDY_APP_CLAUDE){
            // A nearly spent window turns amber and projects when it runs out.
            buddy_codex_t saved=stats.claude;stats.claude.primary.remaining_percent=12.0f;send_stats();live(400);save_frame("claude-low");
            stats.claude=saved;stats.claude.activity.items[0]=(buddy_codex_task_t){ "Polish the weather screen", "clawpal", "working", 12 };
            stats.claude.activity.working_count=1;send_stats();live(400);
            lv_obj_t *tab=find_label(lv_scr_act(),BT(BT_TASKS));if(!tab)return 31;lv_obj_scroll_to_view_recursive(tab,LV_ANIM_OFF);live(100);
            tap_label(BT(BT_TASKS));if(!find_label(lv_scr_act(),BT(BT_LOCAL_SNAPSHOT)))return 33;save_frame("claude-tasks");
            lv_obj_t *usage=find_label(lv_scr_act(),BT(BT_USAGE));if(!usage)return 32;lv_obj_scroll_to_view_recursive(usage,LV_ANIM_OFF);live(100);
            tap_label(BT(BT_USAGE));if(find_label(lv_scr_act(),BT(BT_LOCAL_SNAPSHOT)))return 34;
            stats.claude=saved;send_stats();live(200);
        }
    }
    buddy_ui_select_app(BUDDY_APP_HOME);live(600);tap(46,H-22,90);live(500);if(!buddy_ui_get_state().menu_open)return 5;save_frame("apps");
    if(W<800){for(int i=0;i<4;++i)scroll_page();save_frame("apps-scrolled");}
    tap(46,H-22,90);live(400);if(buddy_ui_get_state().menu_open)return 6;
    // A swipe across the grid opens nothing; a tap on a tile opens its app.
    tap(46,H-22,90);live(500);scroll_page();if(!buddy_ui_get_state().menu_open||buddy_ui_get_state().active_app!=BUDDY_APP_HOME)return 50;
    lv_obj_t *tile=find_label(lv_scr_act(),BT(BT_WEATHER));if(!tile)return 51;lv_obj_scroll_to_view_recursive(tile,LV_ANIM_OFF);live(100);
    tap_label(BT(BT_WEATHER));live(400);if(buddy_ui_get_state().menu_open||buddy_ui_get_state().active_app!=BUDDY_APP_WEATHER)return 52;
    buddy_ui_select_app(BUDDY_APP_HOME);live(600);
    // Remote firmware and Wi-Fi changes wait for a tap on the display; silence counts as a denial.
    buddy_ui_set_confirm_callback(confirm_result);
    buddy_ui_request_confirmation(BUDDY_CONFIRM_FIRMWARE,"0.10.2");live(300);buddy_ui_request_confirmation(BUDDY_CONFIRM_FIRMWARE,"0.10.2");live(300);
    if(!find_label(lv_scr_act(),BT(BT_CONFIRM_FIRMWARE_TITLE))||confirm_answers)return 8;save_frame("confirm-firmware");
    tap_overlay_label(BT(BT_CONFIRM_ALLOW));if(confirm_answers!=1||confirm_last!=BUDDY_CONFIRM_FIRMWARE||!confirm_approved)return 9;
    if(find_label(lv_scr_act(),BT(BT_CONFIRM_FIRMWARE_TITLE)))return 10;
    // The approved update shows the carrying crab walking the track, then the check and restart.
    buddy_ui_set_install(BUDDY_INSTALL_RECEIVING,0,2232320);live(300);
    if(buddy_ui_get_state().install_stage!=BUDDY_INSTALL_RECEIVING||!find_label(lv_scr_act(),BT(BT_INSTALLING_UPDATE))||!find_label(lv_scr_act(),"0.10.2"))return 13;
    buddy_ui_set_install(BUDDY_INSTALL_RECEIVING,1004544,2232320);live(300);if(!find_label(lv_scr_act(),"45%"))return 14;save_frame("install-progress");
    buddy_ui_set_install(BUDDY_INSTALL_CHECKING,2232320,2232320);live(300);save_frame("install-checking");
    // A failed install explains itself, then gets out of the way; the old firmware keeps running.
    buddy_ui_set_install(BUDDY_INSTALL_FAILED,2232320,2232320);live(300);if(!find_label(lv_scr_act(),BT(BT_UPDATE_STOPPED)))return 15;save_frame("install-failed");
    live(13000);if(buddy_ui_get_state().install_stage!=BUDDY_INSTALL_NONE||find_label(lv_scr_act(),BT(BT_UPDATE_STOPPED)))return 16;
    buddy_ui_set_install(BUDDY_INSTALL_RESTARTING,2232320,2232320);live(300);save_frame("install-restarting");
    buddy_ui_set_install(BUDDY_INSTALL_NONE,0,0);live(200);if(find_label(lv_scr_act(),BT(BT_INSTALLING_UPDATE)))return 17;
    buddy_ui_request_confirmation(BUDDY_CONFIRM_WIFI,"Home Wi-Fi 5G");live(300);save_frame("confirm-wifi");
    tap_overlay_label(BT(BT_CONFIRM_DENY));if(confirm_answers!=2||confirm_last!=BUDDY_CONFIRM_WIFI||confirm_approved)return 11;
    buddy_ui_request_confirmation(BUDDY_CONFIRM_WIFI,"Home Wi-Fi 5G");wait_ms(61000);
    if(confirm_answers!=3||confirm_approved||find_label(lv_scr_act(),BT(BT_CONFIRM_WIFI_TITLE)))return 12;
    // A new waiting task alerts again; Not now closes it without asking the PC for anything.
    stats.claude.activity.items[1]=(buddy_codex_task_t){ "Ship the release", "clawpal", "waiting", 5 };send_stats();live(400);
    if(!buddy_ui_get_state().needs_you)return 43;music_last_action[0]=0;
    tap_overlay_label(BT(BT_NOT_NOW));if(buddy_ui_get_state().needs_you||music_last_action[0])return 44;
    // A locked or sleeping PC naps the crab and, after the usual delay, falls back like an offline one.
    stats.away=true;send_stats();live(31000);
    if(!buddy_ui_get_state().pc_away||buddy_ui_get_state().active_app!=BUDDY_APP_CLOCK)return 45;save_frame("pc-away");
    stats.away=false;send_stats();live(1500);if(buddy_ui_get_state().pc_away||buddy_ui_get_state().active_app==BUDDY_APP_CLOCK)return 46;
    // All size classes retain the same offline fallback and wake/dim policy.
    buddy_ui_set_connection(BUDDY_PC_OFFLINE,"Home Wi-Fi","192.168.1.40","");wait_ms(61000);update_clock();
    if(buddy_ui_get_state().active_app!=BUDDY_APP_CLOCK)return 7;
    // A new look fades every surface out under a short note before the restart.
    if(!buddy_ui_restart_safe())return 48;buddy_ui_begin_restart();live(BUDDY_UI_RESTART_FADE_MS+100);
    if(!find_label(lv_layer_top(),BT(BT_APPLYING_YOUR_NEW_LOOK)))return 49;save_frame("restart");
    printf("PASS %dx%d: all apps, footer navigation, remote-change confirmation, install progress, needs-you alert, album cover, away and offline fallback\n",W,H);return 0;
}
