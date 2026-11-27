#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    BUDDY_WIFI_CONNECTING,
    BUDDY_WIFI_READY,
    BUDDY_PC_CONNECTED,
    BUDDY_PC_OFFLINE,
    BUDDY_PROVISIONING,
} buddy_connection_state_t;

/* Remote changes that need approval on the touch screen before they are accepted. */
typedef enum {
    BUDDY_CONFIRM_NONE,
    BUDDY_CONFIRM_FIRMWARE,
    BUDDY_CONFIRM_WIFI,
} buddy_confirm_action_t;

/* What a confirmation is about: the new firmware version or Wi-Fi network name, or empty. */
#define BUDDY_CONFIRM_DETAIL_SIZE 40

/* Progress of a Wi-Fi firmware install, shown full screen while it runs. */
typedef enum {
    BUDDY_INSTALL_NONE,
    BUDDY_INSTALL_RECEIVING,
    BUDDY_INSTALL_CHECKING,
    BUDDY_INSTALL_RESTARTING,
    BUDDY_INSTALL_FAILED,
} buddy_install_stage_t;

/* What the PC says about the current song's synced lyrics (telemetry music.lyrics). */
typedef enum {
    BUDDY_LYRICS_LOADING,      /* still looking, or waiting to measure this display's clock */
    BUDDY_LYRICS_SYNCED,       /* timed lines in the document named by id */
    BUDDY_LYRICS_PLAIN,        /* untimed lines in the document named by id */
    BUDDY_LYRICS_NONE,         /* LRCLIB has nothing for this song */
    BUDDY_LYRICS_INSTRUMENTAL,
    BUDDY_LYRICS_UNSUPPORTED,  /* written in letters this display's fonts don't have */
    BUDDY_LYRICS_UNAVAILABLE,  /* the PC couldn't reach LRCLIB just now */
} buddy_lyrics_status_t;

/* A reference point: the song was at position_ms when this display's clock (lv_tick_get(), the
 * same clock GET /clock reports) read at_ms. Between points the display counts on by itself
 * while playing. anchor rises with each new point and is 0 while there is none. */
typedef struct {
    bool present; /* false while lyrics are off in the PC app, or from an older PC app */
    bool playing;
    bool auto_open; /* open the Lyrics view by itself when a new song has lyrics */
    uint8_t status; /* buddy_lyrics_status_t */
    uint32_t id, anchor, position_ms, at_ms;
} buddy_lyrics_sync_t;

/* One song's lyrics from POST /lyrics. Lines point into text; a missing line holds letters the
 * fonts can't draw and shows as a music note. Plain lyrics have every time_ms at 0. */
#define BUDDY_LYRICS_MAX_LINES 400
#define BUDDY_LYRICS_LINE_BYTES 256
#define BUDDY_LYRICS_BODY_MAX 49152
#define BUDDY_LYRICS_MAX_MS 604800000U
typedef struct {
    uint32_t time_ms;
    uint32_t offset; /* into text, NUL-terminated */
    bool missing;
} buddy_lyric_line_t;
typedef struct {
    uint32_t id;
    bool synced;
    uint16_t count;
    uint32_t used;
    buddy_lyric_line_t lines[BUDDY_LYRICS_MAX_LINES];
    char text[BUDDY_LYRICS_BODY_MAX];
} buddy_lyrics_t;

typedef struct {
    bool running;
    bool available;
    bool playing;
    bool can_play_pause;
    bool can_next;
    bool can_previous;
    char title[192];
    char artist[128];
    char album[128];
    uint32_t position_s;
    uint32_t duration_s;
    uint32_t control_id;
    bool control_ok;
    char control_error[32];
    /* Optional controls; older companions omit them, which hides the control. */
    bool can_shuffle;
    bool shuffle;
    bool can_repeat;
    uint32_t repeat; /* 0 off, 1 current track, 2 whole list */
    bool can_seek;
    bool can_volume;
    uint32_t volume; /* Spotify's Windows mixer level, 0..100 */
    bool muted;
    uint32_t art_color; /* 0xRRGGBB from the album cover; 0 keeps the theme accent */
    /* Player name from Windows media controls; empty from older companions (Spotify). */
    char source[32];
    /* Cover image the companion uploaded to POST /art; 0 when there is none. */
    uint32_t art_id;
    buddy_lyrics_sync_t lyrics;
} buddy_music_t;

typedef struct {
    bool available;
    float remaining_percent;
    uint32_t window_minutes;
    char reset_text[48];
    uint32_t resets_at;
} buddy_codex_window_t;

typedef struct {
    char title[64];
    char project[32];
    char state[16];
    uint32_t age_s;
} buddy_codex_task_t;

typedef struct {
    bool available;
    bool stale;
    char status[24];
    uint32_t age_s;
    uint32_t working_count;
    uint32_t total_count;
    uint32_t item_count;
    buddy_codex_task_t items[3];
} buddy_codex_activity_t;

typedef struct {
    bool running;
    bool available;
    bool stale;
    char status[24];
    char plan[32];
    uint32_t age_s;
    buddy_codex_window_t primary;
    buddy_codex_window_t secondary;
    /* Recent local root-session events, not authoritative desktop live state. */
    buddy_codex_activity_t activity;
} buddy_codex_t;

/* Unavailable sensor values are NAN. Percentages are in the range 0..100. */
typedef struct {
    bool active;
    char name[96];
    float fps;
    char status[16];
} buddy_game_t;

/* The PC owns the Shortcuts deck; telemetry carries only its revision and which toggle tiles are lit. */
#define BUDDY_SHORTCUT_SLOTS 16
#define BUDDY_SHORTCUT_MAX_REV 0xFFFF
typedef struct {
    bool present;
    uint32_t rev;
    uint32_t on;
} buddy_shortcuts_state_t;

/* The Audio app's mixer: the PC's output, its microphone and each app playing sound. The PC
 * names every channel with an ID it keeps while that app runs; the display only echoes it. */
#define BUDDY_MIXER_CHANNELS 10
#define BUDDY_MIXER_MAX_ID 255
#define BUDDY_MIXER_NAME_BYTES 32
typedef enum {
    BUDDY_MIXER_OUTPUT = 0, /* the default speakers or headphones */
    BUDDY_MIXER_MIC = 1,    /* the default microphone */
    BUDDY_MIXER_SYSTEM = 2, /* Windows' own sounds */
    BUDDY_MIXER_APP = 3,
} buddy_mixer_kind_t;
typedef struct {
    uint8_t id, kind, color, volume; /* color: a Shortcuts palette index, 0 for the look's accent */
    bool muted;
    char name[BUDDY_MIXER_NAME_BYTES];
} buddy_mixer_channel_t;
typedef struct {
    bool present; /* false when an older companion has no mixer */
    uint8_t count;
    buddy_mixer_channel_t channels[BUDDY_MIXER_CHANNELS];
} buddy_mixer_t;
/* mixer_volume carries (id << 7) | percent and mixer_mute (id << 1) | muted. */
#define BUDDY_MIXER_VOLUME_VALUE(id, percent) (((uint32_t)(id) << 7) | (uint32_t)(percent))
#define BUDDY_MIXER_MUTE_VALUE(id, muted) (((uint32_t)(id) << 1) | ((muted) ? 1U : 0U))

/* The Printer app: 3D printers the PC watches on its network, read-only. The PC orders them
 * with the busiest first; `id` stays with a printer while the PC app runs. */
#define BUDDY_PRINTERS 4
#define BUDDY_PRINTER_NAME_BYTES 32
#define BUDDY_PRINTER_FILE_BYTES 64
#define BUDDY_PRINTER_ERROR_BYTES 32
typedef enum {
    BUDDY_PRINT_OFFLINE,   /* the PC cannot reach it */
    BUDDY_PRINT_IDLE,
    BUDDY_PRINT_PREPARING, /* heating, levelling or loading before the first layer */
    BUDDY_PRINT_PRINTING,
    BUDDY_PRINT_PAUSED,
    BUDDY_PRINT_FINISHED,
    BUDDY_PRINT_FAILED,    /* stopped before the end: cancelled or failed */
    BUDDY_PRINT_STATE_COUNT
} buddy_print_state_t;
/* Why a print paused or stopped, when the printer says. */
typedef enum {
    BUDDY_PRINT_REASON_NONE,
    BUDDY_PRINT_REASON_FILAMENT, /* runout or a tangle */
    BUDDY_PRINT_REASON_ERROR,    /* the printer reported an error */
    BUDDY_PRINT_REASON_USER,     /* someone paused or cancelled it */
    BUDDY_PRINT_REASON_COUNT
} buddy_print_reason_t;
typedef struct {
    uint8_t id, state, reason, progress; /* progress 0..100 */
    uint32_t remaining_s, layer, layers;
    /* Degrees Celsius; NAN when the printer does not report one. */
    float nozzle, nozzle_target, bed, bed_target;
    char name[BUDDY_PRINTER_NAME_BYTES];
    char file[BUDDY_PRINTER_FILE_BYTES];
    char error[BUDDY_PRINTER_ERROR_BYTES]; /* a short code, such as an HMS code */
} buddy_printer_t;
typedef struct {
    bool present; /* false when an older companion has no Printer app */
    bool alerts;  /* full-screen alerts when a print ends or stops */
    uint8_t count;
    buddy_printer_t items[BUDDY_PRINTERS];
} buddy_printers_t;

/* The Pins app: parts of the PC's screen the user pinned to the display, as snapshots or live.
 * The pictures arrive separately as JPEG over POST /pin; telemetry only names them. `id` stays
 * with a pin while the PC app runs, and the list is in the order the user pinned them. */
#define BUDDY_PINS 8
#define BUDDY_PIN_NAME_BYTES 48
#define BUDDY_PIN_HOTKEY_BYTES 32
/* A pin's picture is at most 192 KB of baseline JPEG, at most twice the screen's width and height
 * and at most BUDDY_PIN_MAX_PIXELS pixels, so one decoded picture stays near 1.25 MB of PSRAM. */
#define BUDDY_PIN_BODY_MAX 196608
#define BUDDY_PIN_MAX_PIXELS 655360U
typedef enum {
    BUDDY_PIN_OK,      /* showing what was pinned: a snapshot, or a live capture that is running */
    BUDDY_PIN_WAITING, /* live, and no picture has come yet */
    BUDDY_PIN_PAUSED,  /* live, and the window is minimized: the last picture stays */
    BUDDY_PIN_CLOSED,  /* live, and the window closed: the last picture stays until it comes back */
    BUDDY_PIN_BLOCKED, /* the app doesn't allow capture; the PC never works around that */
    BUDDY_PIN_STATE_COUNT
} buddy_pin_state_t;
typedef struct {
    uint8_t id, state; /* state is a buddy_pin_state_t */
    bool live;
    char name[BUDDY_PIN_NAME_BYTES]; /* the window's or app's name */
} buddy_pin_t;
typedef struct {
    bool present; /* false when an older companion has no Pins app, or it is off there */
    uint8_t count;
    char hotkey[BUDDY_PIN_HOTKEY_BYTES]; /* the PC's shortcut for a new pin, as it should read */
    buddy_pin_t items[BUDDY_PINS];
} buddy_pins_t;

typedef struct {
    char hostname[64];
    char cpu_name[96];
    char gpu_name[96];
    float cpu_usage;
    float cpu_temperature;
    float gpu_usage;
    float gpu_temperature;
    float memory_usage;
    float memory_used_mb;
    float memory_total_mb;
    float vram_used_mb;
    float vram_total_mb;
    double network_rx_bps;
    double network_tx_bps;
    uint64_t uptime_s;
    uint64_t sequence;
    int64_t timestamp_ms;
    /* Tray preference; parser defaults true only for older companions. True when any app below opens itself. */
    bool auto_open_apps;
    /* Which apps open themselves when they start on the PC. Companions that send only
     * auto_open_apps get the same answer for all three. */
    bool auto_open_music, auto_open_codex, auto_open_claude, auto_open_printer;
    /* Opens the Pins app when the user pins something new; off unless the PC asks. */
    bool auto_open_pins;
    /* The PC is locked or about to sleep; telemetry may stop without it being offline. */
    bool away;
    /* All zeros when an older companion does not send music metadata. */
    buddy_music_t music;
    /* Availability is authoritative; zero remaining is valid when available. */
    buddy_codex_t codex;
    buddy_codex_t claude;
    buddy_game_t game;
    /* present is false when an older companion has no Shortcuts. */
    buddy_shortcuts_state_t shortcuts;
    buddy_mixer_t mixer;
    buddy_printers_t printers;
    buddy_pins_t pins;
} buddy_stats_t;
