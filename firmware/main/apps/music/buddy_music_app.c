/* Media: what any Windows player is playing, with its controls, the cover, Spotify's logo when
 * Spotify plays, and synced lyrics when the PC finds them. */
#include "buddy_app.h"
#include "buddy_ui_kit.h"
#include "buddy_theme.h"
#include "buddy_language_fonts.h"
#include "buddy_music_font.h"
#include "buddy_ui_motion.h"
#include "buddy_app_icons.h"
#include "buddy_home_logos.h"
#include "buddy_lyrics_view.h"
#include "buddy_music_app.h"
#include "board.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define C_BG       BUDDY_COLOR_BG
#define C_PRESSED  BUDDY_COLOR_PRESSED
#define C_TEXT     BUDDY_COLOR_TEXT
#define C_MUTED    BUDDY_COLOR_MUTED
#define C_RULE     BUDDY_COLOR_RULE
#define C_ACCENT   BUDDY_COLOR_ACCENT
#define C_WARNING  BUDDY_COLOR_WARNING
#define MUSIC_COMMAND_TIMEOUT_MS 5000U
#define MUSIC_SENDING_DELAY_MS 700U
#define MUSIC_HOLD_MS 3000U

/* Player controls in transport order; the two sliders follow the buttons. */
enum {
    MUSIC_SHUFFLE_BUTTON, MUSIC_PREVIOUS_BUTTON, MUSIC_PLAY_BUTTON, MUSIC_NEXT_BUTTON, MUSIC_REPEAT_BUTTON, MUSIC_MUTE_BUTTON,
    MUSIC_BUTTON_COUNT, MUSIC_SEEK_CONTROL = MUSIC_BUTTON_COUNT, MUSIC_VOLUME_CONTROL, MUSIC_CONTROL_COUNT
};

static struct {
    lv_obj_t *page, *logo, *heading, *status, *eq, *eq_bars[3];
    lv_obj_t *cover, *rings[2], *buddy, *meta, *title, *artist, *album;
    lv_obj_t *progress, *elapsed, *duration, *feedback;
    lv_obj_t *buttons[MUSIC_BUTTON_COUNT], *button_labels[MUSIC_BUTTON_COUNT];
    lv_obj_t *toggle_dots[2], *repeat_one, *volume, *volume_label;
    /* The Lyrics button, offered while the PC has synced lyrics switched on. */
    lv_obj_t *lyrics_button, *lyrics_caption;
    lv_coord_t status_x, heading_w;
    bool lyrics_offered, focus, lyrics_auto_opened;
    uint32_t lyrics_song; /* the song whose lyrics auto-open last decided for, or a tap did */
    bool command_pending;
    uint32_t command_tick, command_control_id;
    /* Slider gestures and the values shown until Spotify reports them back. */
    bool feedback_error, seeking, volume_dragging, seek_hold, volume_hold;
    uint32_t accent, seek_target, volume_target, seek_tick, volume_tick;
    uint32_t title_lines, deferred_value;
    unsigned deferred; /* Slider control + 1 waiting for the pending command, or 0. */
    /* The companion's last uploaded cover, shown while telemetry names the same ID. */
    lv_obj_t *art;
    lv_img_dsc_t art_frame;
    uint8_t *art_pixels;
    uint32_t art_id;
} mu;

static void refresh_music(void);
static void music_lyrics_style(void);
static void music_focus_layout(bool focus);
static void set_music_feedback(const char *message, bool error);
static void set_spotify(bool spotify);


/* Whether Spotify offers a control right now, ignoring any command in flight. */
static bool music_control_available(unsigned control)
{
    const buddy_music_t *music = &buddy_ui_env()->stats->music;
    if (!buddy_ui_pc_fresh() || !music->running || !music->available) return false;
    switch (control) {
    case MUSIC_SHUFFLE_BUTTON: return music->can_shuffle;
    case MUSIC_PREVIOUS_BUTTON: return music->can_previous;
    case MUSIC_PLAY_BUTTON: return music->can_play_pause;
    case MUSIC_NEXT_BUTTON: return music->can_next;
    case MUSIC_REPEAT_BUTTON: return music->can_repeat;
    case MUSIC_SEEK_CONTROL: return music->can_seek && music->duration_s;
    case MUSIC_MUTE_BUTTON: case MUSIC_VOLUME_CONTROL: return music->can_volume;
    default: return false;
    }
}

static bool music_can_control(unsigned control)
{
    return music_control_available(control) && buddy_ui_env()->send && !mu.command_pending;
}

static void playback_time(char *buffer, size_t size, uint32_t seconds)
{
    snprintf(buffer, size, "%lu:%02lu", (unsigned long)(seconds / 60), (unsigned long)(seconds % 60));
}

static void set_music_feedback(const char *message, bool error)
{
    if (!mu.feedback) return;
    mu.feedback_error = error && message[0];
    lv_obj_set_style_text_color(mu.feedback, kit_color(error ? C_WARNING : C_MUTED), 0);
    kit_set_label(mu.feedback, message);
}

/* One command is in flight at a time. A slider moved meanwhile keeps only its
 * newest value and sends it once Spotify answers; taps are simply ignored. */
static void music_send(unsigned control, uint32_t value)
{
    static const char *const actions[MUSIC_CONTROL_COUNT] = { "shuffle", "previous", "play_pause", "next", "repeat", "mute", "seek", "volume" };
    if (control >= MUSIC_CONTROL_COUNT || !music_control_available(control) || !buddy_ui_env()->send) return;
    if (mu.command_pending) {
        if (control >= MUSIC_BUTTON_COUNT) {
            mu.deferred = control + 1U;
            mu.deferred_value = value;
        }
        return;
    }
    if (buddy_ui_env()->send(actions[control], value)) {
        mu.command_pending = true;
        mu.command_tick = lv_tick_get();
        mu.command_control_id = buddy_ui_env()->stats->music.control_id;
        set_music_feedback("", false);
    } else {
        set_music_feedback(BT(BT_COULDN_T_SEND_TRY_AGAIN), true);
    }
}

/* The cover, play button and meters take the album's color when the PC sends one. */
static void apply_music_accent(uint32_t accent)
{
    mu.accent = accent;
    lv_color_t ink = kit_color(accent);
    lv_obj_set_style_bg_color(mu.cover, lv_color_mix(ink, kit_color(C_BG), 118), 0);
    lv_obj_set_style_bg_grad_color(mu.cover, lv_color_mix(ink, kit_color(C_BG), 34), 0);
    for (unsigned i = 0; i < 2; ++i) lv_obj_set_style_border_color(mu.rings[i], ink, 0);
    lv_obj_set_style_bg_color(mu.buttons[MUSIC_PLAY_BUTTON], ink, 0);
    lv_obj_set_style_bg_color(mu.buttons[MUSIC_PLAY_BUTTON], lv_color_darken(ink, LV_OPA_30), LV_STATE_PRESSED);
    lv_obj_set_style_bg_color(mu.progress, ink, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(mu.volume, ink, LV_PART_INDICATOR);
    for (unsigned i = 0; i < 3; ++i) lv_obj_set_style_bg_color(mu.eq_bars[i], ink, 0);
    for (unsigned i = 0; i < 2; ++i) lv_obj_set_style_bg_color(mu.toggle_dots[i], ink, 0);
    lv_obj_set_style_bg_color(mu.repeat_one, ink, 0);
    music_lyrics_style();
}

/* Titles wrap up to the layout's line limit; artist and album follow directly.
 * Measure the source text: LONG_DOT rewrites the label's own copy with dots. */
static void music_layout_meta(const char *title)
{
    lv_coord_t width = lv_obj_get_width(mu.meta);
    const lv_font_t *title_font = lv_obj_get_style_text_font(mu.title, 0);
    lv_coord_t line = lv_font_get_line_height(title_font);
    lv_point_t size;
    lv_txt_get_size(&size, title, title_font, 0, 5, width, LV_TEXT_FLAG_NONE);
    uint32_t lines = (uint32_t)((size.y + 5) / (line + 5));
    if (lines < 1) lines = 1;
    if (lines > mu.title_lines) lines = mu.title_lines;
    lv_coord_t title_height = (lv_coord_t)(lines * line + (lines - 1) * 5);
    lv_coord_t artist_height = lv_font_get_line_height(lv_obj_get_style_text_font(mu.artist, 0));
    lv_coord_t album_height = lv_font_get_line_height(lv_obj_get_style_text_font(mu.album, 0));
    lv_obj_set_size(mu.title, width, title_height);
    lv_obj_set_pos(mu.artist, 0, title_height + 8);
    lv_obj_set_size(mu.artist, width, artist_height);
    lv_obj_set_pos(mu.album, 0, title_height + 12 + artist_height);
    lv_obj_set_size(mu.album, width, album_height);
}

/* The equalizer sits just left of the right-aligned status text. */
static void music_place_eq(void)
{
    const char *status = lv_label_get_text(mu.status);
    const lv_font_t *font = lv_obj_get_style_text_font(mu.status, 0);
    lv_coord_t box = lv_obj_get_width(mu.status);
    lv_coord_t width = lv_txt_get_width(status, (uint32_t)strlen(status), font, 0, LV_TEXT_FLAG_NONE);
    if (width > box) width = box;
    lv_obj_set_pos(mu.eq, lv_obj_get_x(mu.status) + box - width - 24,
                   lv_obj_get_y(mu.status) + (lv_font_get_line_height(font) - 14) / 2);
}

static void music_volume_text(uint32_t volume)
{
    char buffer[8];
    snprintf(buffer, sizeof(buffer), "%lu%%", (unsigned long)volume);
    kit_set_label(mu.volume_label, buffer);
}

/* The Lyrics button: quiet on the page, filled with the track's colour while lyrics are open. */
static void music_lyrics_style(void)
{
    if (!mu.lyrics_button) return;
    bool open = buddy_lyrics_view_is_open();
    lv_obj_set_style_bg_color(mu.lyrics_button, kit_color(open ? mu.accent : BUDDY_COLOR_SURFACE), 0);
    lv_obj_set_style_text_color(mu.lyrics_caption, kit_color(open ? C_BG : C_TEXT), 0);
}

/* Lyrics take the place of the cover and the track's details. The wide screen keeps every
 * control; the smaller ones keep only the transport, so the lines have the page. */
static void music_lyrics_open(bool open)
{
    buddy_lyrics_view_set_open(open);
    kit_visible(mu.meta, !open);
    /* The smallest screen has no cover to bring back. */
    if (BOARD_DISPLAY_HEIGHT >= 400) kit_visible(mu.cover, !open);
    bool focus = open && BOARD_DISPLAY_WIDTH < 800;
    if (focus != mu.focus) {
        mu.focus = focus;
        music_focus_layout(focus);
    }
    music_lyrics_style();
    /* The footer carries the lyrics' credit while they are open. */
    buddy_ui_refresh_footer();
}

/* A song is known by its title and artist; lyrics found later for the same song keep its choice. */
static uint32_t music_song_key(const buddy_music_t *music)
{
    uint32_t hash = 2166136261U;
    for (const char *p = music->title; *p; ++p) hash = (hash ^ (uint8_t)*p) * 16777619U;
    hash = (hash ^ 0x1FU) * 16777619U;
    for (const char *p = music->artist; *p; ++p) hash = (hash ^ (uint8_t)*p) * 16777619U;
    return hash ? hash : 1U;
}

/* With auto-open on in the PC app, a new song's lyrics open by themselves once they arrive, and
 * close again whenever the song turns out to have none, if they opened that way: auto-open
 * never leaves "No lyrics found" on screen. A tap decides for the rest of the song, and a song
 * opens by itself at most once, so lyrics that come and go can't make the view flap. */
static void music_lyrics_auto(const buddy_music_t *music)
{
    uint32_t song = music_song_key(music);
    bool open = buddy_lyrics_view_is_open();
    const uint8_t status = music->lyrics.status;
    bool none = status == BUDDY_LYRICS_NONE || status == BUDDY_LYRICS_INSTRUMENTAL || status == BUDDY_LYRICS_UNSUPPORTED;
    if (buddy_lyrics_view_ready() && song != mu.lyrics_song) {
        mu.lyrics_song = song;
        if (!open) { music_lyrics_open(true); mu.lyrics_auto_opened = true; }
    } else if (none && open && mu.lyrics_auto_opened) {
        mu.lyrics_song = song;
        mu.lyrics_auto_opened = false;
        music_lyrics_open(false);
    }
}

/* Offering lyrics makes room for the button: the status moves to its left and the heading
 * gives way. Without lyrics nothing on the page moves at all. */
static void music_lyrics_offer(bool offered)
{
    mu.lyrics_offered = offered;
    kit_visible(mu.lyrics_button, offered);
    lv_obj_update_layout(mu.page);
    if (offered) {
        mu.status_x = lv_obj_get_x(mu.status);
        mu.heading_w = lv_obj_get_width(mu.heading);
        lv_coord_t x = lv_obj_get_x(mu.lyrics_button) - 8 - lv_obj_get_width(mu.status);
        lv_obj_set_x(mu.status, x);
        /* The wide heading moves right when the Spotify logo appears; leave room for that. */
        lv_coord_t room = x - lv_obj_get_x(mu.heading) - 8 - (BOARD_DISPLAY_WIDTH >= 800 ? 56 : 0);
        lv_obj_set_width(mu.heading, LV_MIN(mu.heading_w, LV_MAX(40, room)));
    } else {
        lv_obj_set_x(mu.status, mu.status_x);
        lv_obj_set_width(mu.heading, mu.heading_w);
        if (buddy_lyrics_view_is_open()) music_lyrics_open(false);
    }
}

static void music_lyrics_clicked(lv_event_t *event)
{
    (void)event;
    if (!mu.lyrics_offered) return;
    mu.lyrics_song = music_song_key(&buddy_ui_env()->stats->music);
    mu.lyrics_auto_opened = false;
    music_lyrics_open(!buddy_lyrics_view_is_open());
    refresh_music();
}

static void refresh_music(void)
{
    if (!mu.page) return;
    const buddy_music_t *music = &buddy_ui_env()->stats->music;
    bool connected = buddy_ui_pc_fresh(), live = connected && music->running && music->available;
    uint32_t accent = live && music->art_color ? music->art_color : C_ACCENT;
    if (accent != mu.accent) apply_music_accent(accent);
    /* Lyrics are offered only while the PC has them switched on and a track is live. */
    bool offered = live && music->lyrics.present && mu.lyrics_button;
    if (offered != mu.lyrics_offered) music_lyrics_offer(offered);
    if (offered) buddy_lyrics_view_update(&music->lyrics, music->title, music->artist);
    if (offered && music->lyrics.auto_open) music_lyrics_auto(music);
    /* Any Windows player can fill this page; only Spotify gets its logo. */
    bool spotify = strcmp(music->source, "Spotify") == 0;
    set_spotify(live && spotify);
    kit_set_label(mu.heading, live && music->source[0] ? music->source : BT(BT_MUSIC));
    if (BOARD_DISPLAY_WIDTH >= 800) {
        kit_visible(mu.logo, live && spotify);
        lv_obj_set_x(mu.heading, live && spotify ? 84 : 28);
    }
    bool cover = live && music->art_id && music->art_id == mu.art_id && mu.art_pixels;
    kit_visible(mu.art, cover);
    kit_visible(mu.buddy, !cover);
    for (unsigned i = 0; i < 2; ++i) kit_visible(mu.rings[i], !cover);
    if (cover) {
        lv_img_set_zoom(mu.art, (uint16_t)(lv_obj_get_width(mu.cover) * 256 / mu.art_frame.header.w));
        lv_obj_center(mu.art);
    }
    const char *status = !connected ? BT(BT_PC_OFFLINE) : !music->running ? BT(BT_NOT_RUNNING) :
                         !music->available ? BT(BT_WAITING_FOR_PLAYBACK) : music->playing ? BT(BT_PLAYING) : BT(BT_PAUSED);
    kit_set_label(mu.status, status);
    lv_obj_set_style_text_color(mu.status, kit_color(!connected ? C_WARNING : live && music->playing ? accent : C_MUTED), 0);
    kit_visible(mu.eq, live && music->playing);
    music_place_eq();
    const char *title = music->available ? (music->title[0] ? music->title : BT(BT_UNTITLED_TRACK)) :
        !connected ? BT(BT_WAITING_FOR_YOUR_PC) : music->running ? BT(BT_WAITING_FOR_PLAYBACK) : BT(BT_OPEN_SPOTIFY_ON_YOUR_PC);
    music_layout_meta(title);
    kit_set_label(mu.title, title);
    if (music->available) {
        kit_set_label(mu.artist, music->artist);
        kit_set_label(mu.album, music->album);
    } else {
        kit_set_label(mu.artist, !connected ? BT(BT_PLAYBACK_RETURNS_WHEN_YOUR_PC_RECONNECTS) :
            music->running ? BT(BT_START_A_TRACK_IN_SPOTIFY) : BT(BT_YOUR_MUSIC_WILL_APPEAR_HERE_AUTOMATICALLY));
        kit_set_label(mu.album, "");
    }
    lv_obj_set_style_text_color(mu.artist, kit_color(music->available ? C_TEXT : C_MUTED), 0);

    char buffer[24];
    uint32_t duration = live ? music->duration_s : 0, position = music->position_s;
    if (duration && position > duration) position = duration;
    /* After a seek, show the chosen spot until Spotify reports it (or gives up). */
    if (mu.seek_hold) {
        uint32_t gap = position > mu.seek_target ? position - mu.seek_target : mu.seek_target - position;
        if (!live || gap <= 2 || lv_tick_elaps(mu.seek_tick) >= MUSIC_HOLD_MS) mu.seek_hold = false;
        else position = mu.seek_target;
    }
    if (!mu.seeking) {
        lv_slider_set_range(mu.progress, 0, duration ? (int32_t)duration : 1);
        lv_slider_set_value(mu.progress, duration ? (int32_t)position : 0, LV_ANIM_OFF);
        if (connected && music->available) playback_time(buffer, sizeof(buffer), position);
        else snprintf(buffer, sizeof(buffer), "--:--");
        kit_set_label(mu.elapsed, buffer);
    }
    if (duration) playback_time(buffer, sizeof(buffer), duration);
    else snprintf(buffer, sizeof(buffer), "--:--");
    kit_set_label(mu.duration, buffer);
    bool seekable = music_control_available(MUSIC_SEEK_CONTROL);
    if (seekable) lv_obj_add_flag(mu.progress, LV_OBJ_FLAG_CLICKABLE);
    else lv_obj_clear_flag(mu.progress, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_opa(mu.progress, seekable ? LV_OPA_COVER : LV_OPA_TRANSP, LV_PART_KNOB);

    kit_set_label(mu.button_labels[MUSIC_PLAY_BUTTON], live && music->playing ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
    for (unsigned i = 0; i < MUSIC_BUTTON_COUNT; ++i) kit_button_enabled(mu.buttons[i], music_control_available(i));
    /* With lyrics open on a smaller screen only the transport stays beside them. */
    kit_visible(mu.buttons[MUSIC_SHUFFLE_BUTTON], live && music->can_shuffle && !mu.focus);
    kit_visible(mu.buttons[MUSIC_REPEAT_BUTTON], live && music->can_repeat && !mu.focus);
    lv_obj_set_style_text_color(mu.button_labels[MUSIC_SHUFFLE_BUTTON], kit_color(music->shuffle ? accent : C_MUTED), 0);
    lv_obj_set_style_text_color(mu.button_labels[MUSIC_REPEAT_BUTTON], kit_color(music->repeat ? accent : C_MUTED), 0);
    kit_visible(mu.toggle_dots[0], music->shuffle);
    kit_visible(mu.toggle_dots[1], music->repeat != 0);
    kit_visible(mu.repeat_one, music->repeat == 1);

    bool mixer = live && music->can_volume;
    kit_visible(mu.buttons[MUSIC_MUTE_BUTTON], mixer && !mu.focus);
    kit_visible(mu.volume, mixer && !mu.focus);
    kit_visible(mu.volume_label, mixer && !mu.focus);
    uint32_t volume = music->volume > 100 ? 100 : music->volume;
    if (mu.volume_hold) {
        if (!mixer || volume == mu.volume_target || lv_tick_elaps(mu.volume_tick) >= MUSIC_HOLD_MS) mu.volume_hold = false;
        else volume = mu.volume_target;
    }
    if (!mu.volume_dragging) {
        lv_slider_set_value(mu.volume, (int32_t)volume, LV_ANIM_OFF);
        music_volume_text(volume);
    }
    bool silent = music->muted || volume == 0;
    kit_set_label(mu.button_labels[MUSIC_MUTE_BUTTON], silent ? LV_SYMBOL_MUTE : volume < 50 ? LV_SYMBOL_VOLUME_MID : LV_SYMBOL_VOLUME_MAX);
    lv_obj_set_style_text_color(mu.button_labels[MUSIC_MUTE_BUTTON], kit_color(silent ? C_MUTED : C_TEXT), 0);
    lv_obj_set_style_opa(mu.volume, music->muted ? LV_OPA_50 : LV_OPA_COVER, 0);
}

static void music_clicked(lv_event_t *event)
{
    unsigned control = (unsigned)(uintptr_t)lv_event_get_user_data(event);
    if (control >= MUSIC_BUTTON_COUNT || !music_can_control(control)) return;
    music_send(control, 0);
    refresh_music();
}

/* Sliders follow the finger locally and send one command on release. A vertical
 * swipe that scrolls a compact page instead cancels the gesture and restores the value. */
static void music_slider_event(lv_event_t *event)
{
    bool seek = lv_event_get_target(event) == mu.progress;
    bool *dragging = seek ? &mu.seeking : &mu.volume_dragging;
    lv_event_code_t code = lv_event_get_code(event);
    lv_indev_t *pointer = lv_indev_get_act();
    if (*dragging && pointer && lv_indev_get_scroll_obj(pointer)) {
        *dragging = false;
        refresh_music();
        return;
    }
    if (code == LV_EVENT_PRESSED) {
        *dragging = music_control_available(seek ? MUSIC_SEEK_CONTROL : MUSIC_VOLUME_CONTROL);
    } else if (code == LV_EVENT_VALUE_CHANGED && !*dragging) {
        refresh_music();
    } else if (code == LV_EVENT_VALUE_CHANGED) {
        uint32_t value = (uint32_t)lv_slider_get_value(lv_event_get_target(event));
        char buffer[24];
        if (seek) {
            playback_time(buffer, sizeof(buffer), value);
            kit_set_label(mu.elapsed, buffer);
        } else music_volume_text(value);
    } else if (code == LV_EVENT_PRESS_LOST && *dragging) {
        *dragging = false;
        refresh_music();
    } else if (code == LV_EVENT_RELEASED && *dragging) {
        *dragging = false;
        uint32_t value = (uint32_t)lv_slider_get_value(lv_event_get_target(event));
        if (seek) {
            mu.seek_hold = true;
            mu.seek_target = value;
            mu.seek_tick = lv_tick_get();
        } else {
            mu.volume_hold = true;
            mu.volume_target = value;
            mu.volume_tick = lv_tick_get();
        }
        music_send(seek ? MUSIC_SEEK_CONTROL : MUSIC_VOLUME_CONTROL, value);
        refresh_music();
    }
}

/* Round, label-less transport control; the symbol comes from the built-in icon fallback. */
static lv_obj_t *icon_button(lv_obj_t *parent, const char *symbol, unsigned control)
{
    lv_obj_t *button = kit_box(parent, 0, 0, 48, 48);
    lv_obj_add_flag(button, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(button, 6);
    lv_obj_set_style_radius(button, buddy_theme_round(LV_RADIUS_CIRCLE), 0);
    lv_obj_set_style_bg_color(button, kit_color(C_PRESSED), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(button, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_t *icon = lv_label_create(button);
    lv_obj_set_style_text_color(icon, kit_color(C_TEXT), 0);
    lv_label_set_text(icon, symbol);
    lv_obj_center(icon);
    lv_obj_clear_flag(icon, LV_OBJ_FLAG_CLICKABLE);
    mu.button_labels[control] = icon;
    lv_obj_add_event_cb(button, music_clicked, LV_EVENT_CLICKED, (void *)(uintptr_t)control);
    return button;
}

static lv_obj_t *music_slider(lv_obj_t *parent, int32_t maximum)
{
    lv_obj_t *slider = lv_slider_create(parent);
    lv_obj_remove_style_all(slider);
    lv_slider_set_range(slider, 0, maximum);
    lv_obj_set_style_radius(slider, buddy_theme_round(LV_RADIUS_CIRCLE), LV_PART_MAIN);
    lv_obj_set_style_bg_color(slider, kit_color(C_RULE), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(slider, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_radius(slider, buddy_theme_round(LV_RADIUS_CIRCLE), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(slider, kit_color(C_ACCENT), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(slider, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_radius(slider, buddy_theme_round(LV_RADIUS_CIRCLE), LV_PART_KNOB);
    lv_obj_set_style_bg_color(slider, kit_color(C_TEXT), LV_PART_KNOB);
    lv_obj_set_style_bg_opa(slider, LV_OPA_COVER, LV_PART_KNOB);
    lv_obj_set_style_pad_all(slider, 6, LV_PART_KNOB);
    lv_obj_set_style_pad_all(slider, 8, LV_PART_KNOB | LV_STATE_PRESSED);
    /* A thin track still needs a finger-sized target, and vertical swipes still
     * scroll the compact layouts instead of being captured by the slider. */
    lv_obj_set_ext_click_area(slider, 18);
    lv_obj_add_flag(slider, LV_OBJ_FLAG_SCROLL_CHAIN_VER);
    lv_obj_add_event_cb(slider, music_slider_event, LV_EVENT_ALL, NULL);
    return slider;
}

static void music_cover_layout(int x, int y, int size)
{
    lv_obj_set_pos(mu.cover, x, y);
    lv_obj_set_size(mu.cover, size, size);
    for (unsigned i = 0; i < 2; ++i) {
        int ring = size * (i ? 60 : 84) / 100;
        lv_obj_set_size(mu.rings[i], ring, ring);
        lv_obj_center(mu.rings[i]);
    }
}

/* Places the transport row around a centre point, with offsets for the skip
 * and toggle buttons; the compact layouts reuse it with smaller sizes. */
static void music_transport_layout(int cx, int cy, int play, int skip, int toggle, int inner, int outer,
                                   const lv_font_t *play_font, const lv_font_t *skip_font, const lv_font_t *toggle_font)
{
    const int offsets[] = { -outer, -inner, 0, inner, outer };
    const int sizes[] = { toggle, skip, play, skip, toggle };
    const lv_font_t *fonts[] = { toggle_font, skip_font, play_font, skip_font, toggle_font };
    for (unsigned i = 0; i <= MUSIC_REPEAT_BUTTON; ++i) {
        lv_obj_set_pos(mu.buttons[i], cx + offsets[i] - sizes[i] / 2, cy - sizes[i] / 2);
        lv_obj_set_size(mu.buttons[i], sizes[i], sizes[i]);
        lv_obj_set_style_text_font(mu.button_labels[i], fonts[i], 0);
    }
    for (unsigned i = 0; i < 2; ++i) lv_obj_set_pos(mu.toggle_dots[i], toggle / 2 - 3, toggle - 9);
    lv_obj_set_pos(mu.repeat_one, toggle / 2 + 5, toggle / 2 - 19);
}

static void music_volume_layout(int x, int cy, int width, const lv_font_t *font)
{
    lv_obj_set_pos(mu.buttons[MUSIC_MUTE_BUTTON], x, cy - 22);
    lv_obj_set_size(mu.buttons[MUSIC_MUTE_BUTTON], 44, 44);
    lv_obj_set_style_text_font(mu.button_labels[MUSIC_MUTE_BUTTON], font, 0);
    lv_obj_set_pos(mu.volume, x + 54, cy - 3);
    lv_obj_set_size(mu.volume, width - 54 - 52, 6);
    lv_obj_set_pos(mu.volume_label, x + width - 44, cy - 9);
    lv_obj_set_size(mu.volume_label, 44, 20);
}

/* The Lyrics button sits at the header's right end; the status moves aside for it when shown. */
static void music_lyrics_layout(int x, int y, int width, int height, const lv_font_t *font)
{
    lv_obj_set_pos(mu.lyrics_button, x, y);
    lv_obj_set_size(mu.lyrics_button, width, height);
    lv_obj_set_style_text_font(mu.lyrics_caption, font, 0);
    lv_obj_set_width(mu.lyrics_caption, width - 8);
    lv_obj_align(mu.lyrics_caption, LV_ALIGN_CENTER, 0, 0);
}

static void create_music_lyrics(void)
{
    mu.lyrics_button = kit_box(mu.page, 0, 0, 10, 10);
    lv_obj_add_flag(mu.lyrics_button, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_ext_click_area(mu.lyrics_button, 6);
    lv_obj_set_style_radius(mu.lyrics_button, buddy_theme_round(LV_RADIUS_CIRCLE), 0);
    lv_obj_set_style_bg_opa(mu.lyrics_button, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(mu.lyrics_button, kit_color(C_PRESSED), LV_STATE_PRESSED);
    mu.lyrics_caption = kit_text(mu.lyrics_button, BT(BT_LYRICS), 0, 0, 10, &buddy_language_font_16, C_TEXT);
    lv_obj_set_style_text_align(mu.lyrics_caption, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(mu.lyrics_caption, LV_LABEL_LONG_DOT);
    lv_obj_clear_flag(mu.lyrics_caption, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(mu.lyrics_button, music_lyrics_clicked, LV_EVENT_CLICKED, NULL);
    buddy_lyrics_view_create(mu.page);
    music_lyrics_layout(668, 22, 104, 40, &buddy_language_font_16);
    /* Lyrics span the width above the timeline; the credit sits between its two times. */
    buddy_lyrics_view_place(28, 96, 744, 190, &buddy_language_font_32, true);
    music_lyrics_style();
}

static void create_music_page(lv_obj_t *screen)
{
    mu.page = kit_box(screen, 0, 0, 800, 440);
    mu.logo = lv_img_create(mu.page);
    lv_img_set_src(mu.logo, &buddy_logo_spotify);
    lv_img_set_zoom(mu.logo, 192);
    lv_obj_set_pos(mu.logo, 21, 14);
    lv_obj_clear_flag(mu.logo, LV_OBJ_FLAG_CLICKABLE);
    mu.heading = kit_text(mu.page, BT(BT_MUSIC), 84, 25, 380, &buddy_language_font_24, C_TEXT);
    mu.status = kit_text(mu.page, BT(BT_WAITING_FOR_PC), 508, 29, 264, &buddy_language_font_16, C_MUTED);
    lv_obj_set_style_text_align(mu.status, LV_TEXT_ALIGN_RIGHT, 0);
    mu.eq = kit_box(mu.page, 0, 0, 18, 14);
    for (unsigned i = 0; i < 3; ++i) {
        mu.eq_bars[i] = kit_box(mu.eq, (int)i * 7, 8, 4, 6);
        lv_obj_set_style_bg_opa(mu.eq_bars[i], LV_OPA_COVER, 0);
        lv_obj_set_style_radius(mu.eq_bars[i], buddy_theme_round(2), 0);
    }
    kit_rule(mu.page, 28, 84, 744, 1);

    /* Cover: a tinted record sleeve for the dancing crab. */
    mu.cover = kit_box(mu.page, 0, 0, 200, 200);
    lv_obj_set_style_radius(mu.cover, buddy_theme_round(18), 0);
    lv_obj_set_style_bg_opa(mu.cover, LV_OPA_COVER, 0);
    /* Square looks are flat: the sleeve is one colour. */
    lv_obj_set_style_bg_grad_dir(mu.cover, buddy_theme.square ? LV_GRAD_DIR_NONE : LV_GRAD_DIR_VER, 0);
    for (unsigned i = 0; i < 2; ++i) {
        mu.rings[i] = kit_box(mu.cover, 0, 0, 10, 10);
        lv_obj_set_style_radius(mu.rings[i], LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_border_width(mu.rings[i], buddy_theme.border_w, 0);
        lv_obj_set_style_border_opa(mu.rings[i], i ? LV_OPA_50 : LV_OPA_30, 0);
    }
    /* The inner ring doubles as a darker record label behind the crab. */
    lv_obj_set_style_bg_color(mu.rings[1], kit_color(C_BG), 0);
    lv_obj_set_style_bg_opa(mu.rings[1], LV_OPA_30, 0);
    mu.buddy = lv_img_create(mu.cover);
    lv_img_set_antialias(mu.buddy, false);
    lv_obj_center(mu.buddy);
    lv_obj_clear_flag(mu.buddy, LV_OBJ_FLAG_CLICKABLE);
    /* The album cover replaces the crab when the PC sends one. */
    lv_obj_set_style_clip_corner(mu.cover, true, 0);
    mu.art = lv_img_create(mu.cover);
    lv_obj_clear_flag(mu.art, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(mu.art, LV_OBJ_FLAG_HIDDEN);
    music_cover_layout(28, 104, 228);

    mu.meta = kit_box(mu.page, 284, 104, 488, 150);
    mu.title = kit_text(mu.meta, BT(BT_WAITING_FOR_YOUR_PC), 0, 0, 488, &buddy_language_font_32, C_TEXT);
    mu.artist = kit_text(mu.meta, "", 0, 0, 488, &buddy_language_font_20, C_TEXT);
    mu.album = kit_text(mu.meta, "", 0, 0, 488, &buddy_language_font_16, C_MUTED);
    mu.title_lines = 2;

    /* The timeline closes level with the cover's lower edge. */
    mu.progress = music_slider(mu.page, 1);
    lv_obj_set_pos(mu.progress, 284, 296);
    lv_obj_set_size(mu.progress, 488, 6);
    mu.elapsed = kit_text(mu.page, "--:--", 284, 312, 160, &buddy_language_font_14, C_MUTED);
    mu.duration = kit_text(mu.page, "--:--", 612, 312, 160, &buddy_language_font_14, C_MUTED);
    lv_obj_set_style_text_align(mu.duration, LV_TEXT_ALIGN_RIGHT, 0);

    const char *symbols[] = { LV_SYMBOL_SHUFFLE, LV_SYMBOL_PREV, LV_SYMBOL_PLAY, LV_SYMBOL_NEXT, LV_SYMBOL_LOOP, LV_SYMBOL_VOLUME_MAX };
    for (unsigned i = 0; i < MUSIC_BUTTON_COUNT; ++i) mu.buttons[i] = icon_button(mu.page, symbols[i], i);
    lv_obj_set_style_bg_opa(mu.buttons[MUSIC_PLAY_BUTTON], LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(mu.button_labels[MUSIC_PLAY_BUTTON], kit_color(C_BG), 0);
    for (unsigned i = 0; i < 2; ++i) {
        mu.toggle_dots[i] = kit_box(mu.buttons[i ? MUSIC_REPEAT_BUTTON : MUSIC_SHUFFLE_BUTTON], 0, 0, 6, 6);
        lv_obj_set_style_radius(mu.toggle_dots[i], buddy_theme_round(LV_RADIUS_CIRCLE), 0);
        lv_obj_set_style_bg_opa(mu.toggle_dots[i], LV_OPA_COVER, 0);
    }
    /* Repeat-one badge: a small filled "1" on the repeat icon's shoulder. */
    mu.repeat_one = kit_text(mu.buttons[MUSIC_REPEAT_BUTTON], "1", 0, 0, 15, &buddy_language_font_14, C_BG);
    lv_obj_set_size(mu.repeat_one, 15, 15);
    lv_obj_set_style_text_line_space(mu.repeat_one, 0, 0);
    lv_obj_set_style_text_align(mu.repeat_one, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_radius(mu.repeat_one, buddy_theme_round(LV_RADIUS_CIRCLE), 0);
    lv_obj_set_style_bg_opa(mu.repeat_one, LV_OPA_COVER, 0);
    music_transport_layout(528, 372, 76, 60, 48, 104, 196, &buddy_language_font_32, &buddy_language_font_24, &buddy_language_font_20);

    mu.volume = music_slider(mu.page, 100);
    mu.volume_label = kit_text(mu.page, "", 0, 0, 44, &buddy_language_font_14, C_MUTED);
    lv_obj_set_style_text_align(mu.volume_label, LV_TEXT_ALIGN_RIGHT, 0);
    music_volume_layout(22, 372, 240, &buddy_language_font_20);

    /* Command feedback appears in the quiet band between the track and its timeline. */
    mu.feedback = kit_text(mu.page, "", 284, 256, 488, &buddy_language_font_14, C_WARNING);
    create_music_lyrics();
    apply_music_accent(C_ACCENT);
    refresh_music();
}

void buddy_ui_set_album_art(uint32_t id, uint16_t size, uint8_t *pixels)
{
    if (!pixels) return;
    if (!mu.art || !id || size == 0) { free(pixels); return; }
#if LV_COLOR_16_SWAP
    /* The companion sends little-endian RGB565. */
    for (size_t i = 0; i + 1 < (size_t)size * size * 2; i += 2) { uint8_t low = pixels[i]; pixels[i] = pixels[i + 1]; pixels[i + 1] = low; }
#endif
    lv_img_cache_invalidate_src(&mu.art_frame);
    free(mu.art_pixels);
    mu.art_pixels = pixels;
    mu.art_id = id;
    mu.art_frame = (lv_img_dsc_t) {
        .header = { .cf = LV_IMG_CF_TRUE_COLOR, .always_zero = 0, .w = size, .h = size },
        .data_size = (uint32_t)size * size * 2, .data = pixels,
    };
    lv_img_set_src(mu.art, &mu.art_frame);
    lv_img_set_antialias(mu.art, true);
    refresh_music();
}

void buddy_ui_set_lyrics(buddy_lyrics_t *lyrics)
{
    if (!lyrics) return;
    if (!mu.page) { free(lyrics); return; }
    buddy_lyrics_view_set_document(lyrics);
    refresh_music();
}

#if BOARD_DISPLAY_WIDTH < 800
/* Media fits one screen: source and state, the track, the timeline with its times beside it,
 * transport and volume. The sliders' touch bands are narrowed so they don't overlap the transport,
 * and the bottom band holds only command feedback, so a stray swipe there changes nothing. */
static void tiny_music_controls(void){
    int w=BOARD_DISPLAY_WIDTH;
    kit_small_text(mu.elapsed,12,80,44,18,&buddy_language_font_14);lv_obj_set_style_text_align(mu.elapsed,LV_TEXT_ALIGN_LEFT,0);
    kit_place(mu.progress,60,86,w-120,6);
    kit_small_text(mu.duration,w-56,80,44,18,&buddy_language_font_14);lv_obj_set_style_text_align(mu.duration,LV_TEXT_ALIGN_RIGHT,0);
    music_transport_layout(w/2,124,40,32,30,58,112,&buddy_language_font_20,&buddy_language_font_16,&buddy_language_font_16);
    music_volume_layout(12,160,w-24,&buddy_language_font_16);
    lv_obj_set_size(mu.buttons[MUSIC_MUTE_BUTTON],36,36);lv_obj_set_pos(mu.buttons[MUSIC_MUTE_BUTTON],8,142);
    lv_obj_set_ext_click_area(mu.progress,8);lv_obj_set_ext_click_area(mu.volume,8);
    kit_small_text(mu.feedback,12,177,w-24,18,&buddy_language_font_14);lv_obj_set_style_text_align(mu.feedback,LV_TEXT_ALIGN_CENTER,0);
}

static void square_music_controls(void){
    int w=BOARD_DISPLAY_WIDTH;
    kit_place(mu.progress,12,214,w-24,6);kit_small_text(mu.elapsed,12,226,100,18,&buddy_language_font_14);kit_small_text(mu.duration,w-112,226,100,18,&buddy_language_font_14);
    music_transport_layout(w/2,282,64,52,44,88,170,&buddy_language_font_24,&buddy_language_font_20,&buddy_language_font_16);
    kit_small_text(mu.feedback,12,322,w-24,36,&buddy_language_font_14);
    music_volume_layout(12,372,w-24,&buddy_language_font_16);
}

static void tiny_music(void){
    int w=BOARD_DISPLAY_WIDTH;
    kit_visible(mu.cover,false);kit_visible(mu.album,false);mu.title_lines=1;
    kit_small_text(mu.heading,12,6,w-152,18,&buddy_language_font_14);kit_small_text(mu.status,w-142,6,130,18,&buddy_language_font_14);
    kit_place(mu.meta,12,26,w-24,52);
    lv_obj_set_style_text_font(mu.title,&buddy_language_font_20,0);lv_obj_set_style_text_font(mu.artist,&buddy_language_font_14,0);
    tiny_music_controls();
    // Lyrics fill the page above the transport; the song's name stays in the header.
    music_lyrics_layout(w-72,3,60,22,&buddy_language_font_14);buddy_lyrics_view_place(12,28,w-24,100,&buddy_language_font_20,false);
}

/* Lyrics on the smaller screens: the lines take the page and only the transport stays, at the
 * bottom. The timeline, volume, shuffle and repeat come back when lyrics close (refresh_music
 * keeps the toggles hidden meanwhile). */
static void music_focus_layout(bool focus){
    int w=BOARD_DISPLAY_WIDTH;bool tiny=BOARD_DISPLAY_HEIGHT<400;
    kit_visible(mu.progress,!focus);kit_visible(mu.elapsed,!focus);kit_visible(mu.duration,!focus);
    if(!focus){if(tiny)tiny_music_controls();else square_music_controls();return;}
    lv_obj_scroll_to_y(mu.page,0,LV_ANIM_OFF);
    if(tiny){music_transport_layout(w/2,172,40,32,30,58,112,&buddy_language_font_20,&buddy_language_font_16,&buddy_language_font_16);
        kit_small_text(mu.feedback,12,130,w-24,18,&buddy_language_font_14);}
    else{music_transport_layout(w/2,396,64,52,44,88,170,&buddy_language_font_24,&buddy_language_font_20,&buddy_language_font_16);
        kit_small_text(mu.feedback,12,326,w-24,36,&buddy_language_font_14);}
}
#else
static void music_focus_layout(bool focus){(void)focus;}
#endif

static lv_obj_t *create(lv_obj_t *screen)
{
    create_music_page(screen);
    return mu.page;
}

static void layout(void)
{
#if BOARD_DISPLAY_WIDTH < 800
    int w=BOARD_DISPLAY_WIDTH,body=BOARD_DISPLAY_HEIGHT-44;bool tiny=BOARD_DISPLAY_HEIGHT<400;
    kit_place(mu.page,0,0,w,body);kit_scrollable(mu.page);kit_fit_labels(mu.page,w);
    kit_fit_labels(mu.page,w);kit_visible(mu.logo,false);
    if(tiny)tiny_music();
    else{
        kit_small_text(mu.heading,12,8,w-150,28,&buddy_language_font_20);kit_small_text(mu.status,w-142,12,130,22,&buddy_language_font_14);
        music_cover_layout(12,48,148);kit_place(mu.meta,174,48,w-186,150);
        lv_obj_set_style_text_font(mu.title,&buddy_language_font_24,0);lv_obj_set_style_text_font(mu.artist,&buddy_language_font_16,0);lv_obj_set_style_text_font(mu.album,&buddy_language_font_14,0);
        square_music_controls();
        // Lyrics fill the page above the transport.
        music_lyrics_layout(w-100,8,88,32,&buddy_language_font_14);buddy_lyrics_view_place(12,48,w-24,272,&buddy_language_font_24,true);
    }
#endif
}

/* Looks without a crab: the record sleeve keeps its rings around a quiet note instead. */
static void theme(void)
{
    if (!buddy_theme_has_mascot()) {
        const bool compact = BOARD_DISPLAY_WIDTH < 800;
        lv_img_set_src(mu.buddy, LV_SYMBOL_AUDIO);
        lv_obj_set_style_text_font(mu.buddy, compact ? &buddy_language_font_32 : &buddy_language_font_48, 0);
        lv_obj_set_style_text_color(mu.buddy, kit_color(C_ACCENT), 0);
        lv_obj_center(mu.buddy);
    }
    buddy_theme_heading(mu.heading);
}

static void show(bool shown) { kit_visible(mu.page, shown); }

/* A command waits for Spotify's answer; a slow one says so, and one with no answer gives up. */
static void tick(void)
{
    if (mu.command_pending && lv_tick_elaps(mu.command_tick) >= MUSIC_COMMAND_TIMEOUT_MS) {
        mu.command_pending = false;
        mu.deferred = 0;
        set_music_feedback(BT(BT_NO_REPLY_FROM_SPOTIFY_TRY_AGAIN), true);
        refresh_music();
    } else if (mu.command_pending && lv_tick_elaps(mu.command_tick) >= MUSIC_SENDING_DELAY_MS &&
               !lv_label_get_text(mu.feedback)[0]) {
        /* Quick replies stay silent; only a slow one says it is still on its way. */
        set_music_feedback(BT(BT_SENDING_TO_SPOTIFY), false);
    }
}

/* Playback indicators, not measured audio levels. Still while hidden. */
static void animate(void)
{
    static const uint8_t heights[] = { 4, 7, 10, 13, 10, 7 };
    unsigned beat = (lv_tick_get() / 160U) % 6U;
    const buddy_app_env_t *env = buddy_ui_env();
    if (env->active_app == BUDDY_APP_MUSIC && !env->menu_open && mu.eq && !lv_obj_has_flag(mu.eq, LV_OBJ_FLAG_HIDDEN)) {
        for (unsigned i = 0; i < 3; ++i) {
            unsigned height = heights[(beat + i * 2) % 6] + 1U;
            lv_obj_set_height(mu.eq_bars[i], height);
            lv_obj_set_y(mu.eq_bars[i], 14 - (int)height);
        }
    }
}

/* Spotify answered the command in flight: say what went wrong, then send a slider move that waited. */
static void update(const buddy_stats_t *stats)
{
    unsigned deferred = 0;
    if (mu.command_pending && stats->music.control_id != mu.command_control_id) {
        mu.command_pending = false;
        deferred = mu.deferred;
        mu.deferred = 0;
        const char *feedback = "";
        if (!stats->music.control_ok) {
            feedback = strcmp(stats->music.control_error, "unsupported") == 0 ? BT(BT_THIS_CONTROL_ISN_T_AVAILABLE_FOR_THIS_TRACK) :
                strcmp(stats->music.control_error, "unavailable") == 0 ? BT(BT_SPOTIFY_ISN_T_READY_START_PLAYBACK_ON_YOUR_PC) :
                BT(BT_COULDN_T_CONTROL_SPOTIFY_TRY_AGAIN);
        }
        set_music_feedback(feedback, true);
    }
    if (deferred) music_send(deferred - 1U, mu.deferred_value);
    refresh_music();
}

static void connection(buddy_connection_state_t state)
{
    if (state != BUDDY_PC_CONNECTED && mu.command_pending) {
        mu.command_pending = false;
        mu.deferred = 0;
        set_music_feedback(BT(BT_PC_DISCONNECTED_RECONNECT_TO_CONTROL_SPOTIFY), true);
    }
}

void buddy_music_app_refresh(void) { refresh_music(); }

static const char *status(char *buffer, size_t size, bool home)
{
    (void)buffer; (void)size;
    const buddy_app_env_t *env = buddy_ui_env();
    const buddy_music_t *music = &env->stats->music;
    if (home) return buddy_ui_pc_fresh() && env->have_stats && music->available && music->playing ?
        (music->title[0] ? music->title : BT(BT_PLAYING)) : BT(BT_NOT_PLAYING);
    return buddy_ui_pc_fresh() && music->available ?
        (music->title[0] ? music->title : BT(BT_PLAYING)) : buddy_ui_pc_fresh() && music->running ? BT(BT_NOT_PLAYING) : BT(BT_WAITING_FOR_SPOTIFY);
}

static bool wants_screen(void) { return buddy_ui_env()->stats->music.running; }
static bool auto_open(const buddy_stats_t *stats) { return stats->auto_open_music; }

static buddy_mascot_state_t mascot(void)
{
    if (buddy_ui_env()->pc_away) return BUDDY_MASCOT_SLEEPING;
    return mu.feedback_error ? BUDDY_MASCOT_ERROR : BUDDY_MASCOT_MUSIC;
}

static lv_obj_t *crab(void) { return mu.buddy; }

/* The dancing crab stands still while nothing plays. */
static bool crab_still(void)
{
    const buddy_app_env_t *env = buddy_ui_env();
    return env->connection != BUDDY_PC_CONNECTED || !env->stats->music.available || !env->stats->music.playing;
}

/* The lyrics' credit while they are open; it is short enough for the smallest footer. */
static unsigned footer(char *buffer, size_t size, bool chip)
{
    (void)chip;
    if (!buddy_lyrics_view_is_open()) return 0;
    snprintf(buffer, size, "%s", BT(BT_LYRICS_CREDIT));
    return BUDDY_FOOTER_SHORT;
}

static void sender(buddy_music_control_callback_t send) { (void)send; refresh_music(); }

/* Media icons wear Spotify's logo only while Spotify is the player; any other player gets the line icon. */
static lv_obj_t *media_icons[4];
static bool media_spotify;

static void set_spotify(bool spotify)
{
    if(spotify==media_spotify)return;
    media_spotify=spotify;
    for(unsigned i=0;i<sizeof(media_icons)/sizeof(media_icons[0]);++i){
        if(!media_icons[i])continue;
        lv_obj_t *image=lv_obj_get_child(media_icons[i],0);
        if(spotify)lv_obj_clear_flag(image,LV_OBJ_FLAG_HIDDEN);else lv_obj_add_flag(image,LV_OBJ_FLAG_HIDDEN);
        lv_obj_invalidate(media_icons[i]);
    }
}

/* A play mark in a rounded frame, nudged right so the triangle looks centred. */
static void icon(buddy_icon_pen_t *pen)
{
    if (media_spotify) return;
    buddy_icon_box(pen, 13, 17, 74, 66, pen->size / 6);
    buddy_icon_line(pen, 43, 36, 43, 64); buddy_icon_line(pen, 43, 36, 64, 50); buddy_icon_line(pen, 43, 64, 64, 50);
}

static void icon_made(lv_obj_t *made, int size)
{
    lv_obj_t *spotify=buddy_app_icon_logo(made,&buddy_logo_spotify,size);if(!media_spotify)lv_obj_add_flag(spotify,LV_OBJ_FLAG_HIDDEN);
    for(unsigned i=0;i<sizeof(media_icons)/sizeof(media_icons[0]);++i)if(!media_icons[i]){media_icons[i]=made;break;}
}

const buddy_app_def_t buddy_music_app = {
    .id = BUDDY_APP_MUSIC, .key = "music",
    .name = BT_MUSIC, .short_name = BT_MUSIC_SHORT, .description = BT_SPOTIFY_PLAYBACK,
    .sizes = BUDDY_APP_SIZE_ALL, .flags = BUDDY_APP_YIELDS | BUDDY_APP_OFFLINE, .auto_rank = 4,
    .icon = icon, .icon_made = icon_made,
    .create = create, .layout = layout, .theme = theme, .show = show,
    .update = update, .connection = connection, .tick = tick, .animate = animate, .sender = sender,
    .status = status, .wants_screen = wants_screen, .auto_open = auto_open,
    .mascot = mascot, .crab = crab, .crab_still = crab_still, .footer = footer,
};
