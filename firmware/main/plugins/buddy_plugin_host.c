/* The plugin slots as apps, their prompts and the cp_* API (docs/PLUGINS.md).
 * Everything here runs with the UI lock held, except where a comment says otherwise. */
#include "buddy_plugin_host.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "board.h"
#include "buddy_alert_scene.h"
#include "buddy_app.h"
#include "buddy_language_fonts.h"
#include "buddy_plugin_backend.h"
#include "buddy_theme.h"
#include "buddy_ui_kit.h"
#include "clawpal_plugin.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"

static const char *TAG = "plugins";

#define PROMPT_TIMEOUT_MS 30000u
#define PLUGIN_TIMERS 16
#define PLUGIN_ANIMS 24

typedef enum { PROMPT_NONE, PROMPT_TRUST, PROMPT_CRASHED, PROMPT_INFO, PROMPT_REMOVE, PROMPT_FAILED } prompt_kind_t;

typedef struct {
    buddy_plugin_manifest_t *manifest; /* NULL: the slot is empty */
    buddy_plugin_error_t error;        /* why the package or its load was refused */
    char missing[48];                  /* the function a failed load could not link */
    bool verified, trusted, off, crashed;
    uint32_t package_size;
    void *elf;
    uintptr_t code_start, code_end;
    cp_app_t app;
    bool registered, created, shown;
    lv_obj_t *page;
    lv_timer_t *timers[PLUGIN_TIMERS];
    struct { void *var; lv_anim_exec_xcb_t exec; } anims[PLUGIN_ANIMS];
    uint32_t http_generation;
    bool http_busy;
    cp_http_done_t http_done;
    void *http_user;
} slot_t;

static struct {
    slot_t slots[BUDDY_PLUGIN_SLOTS];
    unsigned count;
    int loading, calling;         /* the slot whose entry or hook is running, or -1 */
    lv_obj_t *screen, *badge;
    kit_prompt_t prompt;
    lv_obj_t *developer, *developer_label;
    prompt_kind_t prompt_kind;
    unsigned prompt_slot;
    uint32_t prompt_started;
    lv_timer_t *prompt_timer;
    int crashed_slot;             /* turned off at start: say so once the UI is up */
    char name_buffer[2][32];
} host = {.loading = -1, .calling = -1, .crashed_slot = -1};

static void *alloc_large(size_t size)
{
    void *p = heap_caps_calloc(1, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return p ? p : calloc(1, size);
}

static unsigned slot_id(unsigned slot) { return BUDDY_PLUGIN_FIRST_ID + slot; }
static bool filled(unsigned slot) { return slot < host.count && host.slots[slot].manifest; }
static bool loaded(unsigned slot) { return filled(slot) && host.slots[slot].elf; }
static const char *display_name(unsigned slot)
{
    return filled(slot) ? buddy_plugin_name(host.slots[slot].manifest, buddy_language_code()) : "";
}

/* Which loaded plugin `address` (a callback, or a return address) belongs to. The simulator links
 * its plugin into its own image, so there any address belongs to the one loaded plugin. */
static int owner_of(uintptr_t address)
{
#if defined(__XTENSA__)
    /* Windowed calls keep the caller's window size in the top two bits of a return address. */
    address = (address & 0x3fffffffu) | 0x40000000u;
#endif
    for (unsigned i = 0; i < host.count; ++i)
        if (loaded(i) && address >= host.slots[i].code_start && address < host.slots[i].code_end) return (int)i;
    if (host.loading >= 0) return host.loading;
    return host.calling;
}
#define CALLER() owner_of((uintptr_t)__builtin_return_address(0))

/* ---- Calling into a plugin ---- */
#define CALL(slot, hook, ...) do {                                                         \
        slot_t *s_ = &host.slots[slot];                                                    \
        if (s_->registered && s_->app.hook) {                                              \
            int before_ = host.calling; host.calling = (int)(slot);                        \
            s_->app.hook(__VA_ARGS__);                                                     \
            host.calling = before_;                                                        \
        }                                                                                  \
    } while (0)

static void name_slot(unsigned slot);

static void read_slot(unsigned slot)
{
    slot_t *s = &host.slots[slot];
    if (!s->manifest) s->manifest = alloc_large(sizeof(*s->manifest));
    if (!s->manifest) return;
    buddy_plugin_error_t error = BUDDY_PLUGIN_OK;
    bool verified = false;
    if (!bp_slot_read(slot, s->manifest, &s->package_size, &verified, &error)) { free(s->manifest); s->manifest = NULL; return; }
    s->error = error;
    s->verified = verified;
    s->trusted = error == BUDDY_PLUGIN_OK && bp_trusted(slot, s->manifest->sha256);
    s->off = bp_off(slot);
    name_slot(slot);
}

static void unload(unsigned slot)
{
    slot_t *s = &host.slots[slot];
    if (!s->elf) return;
    CALL(slot, destroy);
    for (unsigned i = 0; i < PLUGIN_TIMERS; ++i) if (s->timers[i]) { lv_timer_del(s->timers[i]); s->timers[i] = NULL; }
    for (unsigned i = 0; i < PLUGIN_ANIMS; ++i) if (s->anims[i].var) { lv_anim_del(s->anims[i].var, s->anims[i].exec); s->anims[i].var = NULL; }
    if (s->page) lv_obj_clean(s->page);
    s->http_generation = 0;
    s->http_busy = false;
    bp_unload(s->elf);
    bp_running(-1, NULL);
    s->elf = NULL;
    s->registered = s->created = false;
    memset(&s->app, 0, sizeof(s->app));
    ESP_LOGI(TAG, "slot %u unloaded", slot);
}

static void forget(unsigned slot)
{
    unload(slot);
    slot_t *s = &host.slots[slot];
    free(s->manifest);
    lv_obj_t *page = s->page;
    bool shown = s->shown;
    memset(s, 0, sizeof(*s));
    s->page = page;
    s->shown = shown;
    name_slot(slot);
}

/* ---- Prompts: trust, turned off, failed, info and remove share the alert shape ---- */
static void prompt_close(void)
{
    if (host.prompt_kind == PROMPT_NONE) return;
    host.prompt_kind = PROMPT_NONE;
    kit_visible(host.prompt.page, false);
    buddy_ui_alert_hidden(host.prompt.page);
}

static void prompt_show(prompt_kind_t kind, unsigned slot);
static void start(unsigned slot);

static void remove_slot(unsigned slot)
{
    bool shown = host.slots[slot].shown;
    ESP_LOGI(TAG, "removing slot %u (%s)", slot, filled(slot) ? host.slots[slot].manifest->id : "");
    forget(slot);
    bp_slot_erase(slot);
    if (shown) buddy_ui_leave_app(slot_id(slot));
    buddy_ui_refresh_apps();
}

static void prompt_answer(bool primary)
{
    prompt_kind_t kind = host.prompt_kind;
    unsigned slot = host.prompt_slot;
    prompt_close();
    if (!filled(slot)) return;
    slot_t *s = &host.slots[slot];
    switch (kind) {
    case PROMPT_TRUST:
        if (primary) {
            s->trusted = true;
            bp_set_trusted(slot, s->manifest->sha256, true);
            ESP_LOGI(TAG, "%s trusted on the display", s->manifest->id);
            buddy_ui_refresh_status();
            if (s->shown) start(slot);
        } else if (s->shown) buddy_ui_leave_app(slot_id(slot));
        break;
    case PROMPT_CRASHED:
        if (primary) {
            s->off = s->crashed = false;
            bp_set_off(slot, false);
            buddy_ui_refresh_status();
            if (s->shown) start(slot);
        } else remove_slot(slot);
        break;
    case PROMPT_FAILED:
    case PROMPT_INFO:
        if (!primary) prompt_show(PROMPT_REMOVE, slot);
        break;
    case PROMPT_REMOVE:
        if (primary) remove_slot(slot);
        break;
    default:
        break;
    }
}

static void prompt_clicked(lv_event_t *event) { prompt_answer(lv_event_get_user_data(event) != NULL); }

static void developer_clicked(lv_event_t *event)
{
    (void)event;
    bool on = !bp_developer();
    bp_set_developer(on);
    ESP_LOGW(TAG, "developer mode %s on the display", on ? "on" : "off");
    kit_set_label(host.developer_label, BT(on ? BT_PLUGIN_DEVELOPER_ON : BT_PLUGIN_DEVELOPER_OFF));
    kit_visible(host.badge, on);
}

static void prompt_tick(lv_timer_t *timer)
{
    (void)timer;
    if (host.prompt_kind != PROMPT_TRUST) return;
    uint32_t elapsed = lv_tick_elaps(host.prompt_started);
    if (elapsed >= PROMPT_TIMEOUT_MS) { prompt_answer(false); return; }
    lv_obj_set_width(host.prompt.countdown, (lv_coord_t)((int64_t)lv_obj_get_width(host.prompt.track) * (PROMPT_TIMEOUT_MS - elapsed) / PROMPT_TIMEOUT_MS));
}

static const char *error_text(const slot_t *s, char *out, size_t size)
{
    if (s->error == BUDDY_PLUGIN_ERR_API_NEWER || s->error == BUDDY_PLUGIN_ERR_API_MAJOR || s->missing[0]) {
        if (s->missing[0]) snprintf(out, size, "%s (%s)", BT(BT_PLUGIN_NEEDS_NEWER), s->missing);
        else snprintf(out, size, "%s (API %u.%u)", BT(BT_PLUGIN_NEEDS_NEWER), s->manifest->api_major, s->manifest->api_minor);
    } else snprintf(out, size, "%s (%s)", BT(BT_PLUGIN_FAILED), buddy_plugin_error_name(s->error));
    return out;
}

static void prompt_show(prompt_kind_t kind, unsigned slot)
{
    if (!host.screen || !filled(slot)) return;
    slot_t *s = &host.slots[slot];
    kit_prompt_t *p = &host.prompt;
    if (!p->page) {
        kit_prompt_create(p, host.screen, prompt_clicked);
        host.prompt_timer = lv_timer_create(prompt_tick, 250, NULL);
        const bool small = BOARD_DISPLAY_HEIGHT < 400;
        host.developer = kit_action_button(p->page, "", BOARD_DISPLAY_WIDTH - (small ? 170 : 236) - 12, 12, small ? 170 : 236, small ? 32 : 40,
                                           &host.developer_label);
        lv_obj_set_style_text_font(host.developer_label, small ? &buddy_language_font_14 : &buddy_language_font_16, 0);
        lv_obj_add_event_cb(host.developer, developer_clicked, LV_EVENT_CLICKED, NULL);
    }
    host.prompt_kind = kind;
    host.prompt_slot = slot;
    host.prompt_started = lv_tick_get();
    char title[96], detail[96];
    const char *name = display_name(slot);
    const buddy_plugin_manifest_t *m = s->manifest;
    p->rows = 0;
    kit_visible(p->logo, false);
    kit_visible(host.developer, kind == PROMPT_INFO);
    kit_set_label(host.developer_label, BT(bp_developer() ? BT_PLUGIN_DEVELOPER_ON : BT_PLUGIN_DEVELOPER_OFF));
    const char *eyebrow = "", *body = "", *secondary = BT(BT_PLUGIN_REMOVE), *primary = BT(BT_PLUGIN_DONE);
    uint32_t ink = BUDDY_COLOR_ACCENT;
    buddy_alert_scene_t scene = kind == PROMPT_TRUST ? BUDDY_ALERT_SCENE_FIRMWARE : BUDDY_ALERT_SCENE_ASK;
    switch (kind) {
    case PROMPT_TRUST:
        eyebrow = BT(BT_PLUGIN_TRUST_EYEBROW);
        snprintf(title, sizeof(title), BT(BT_PLUGIN_TRUST_TITLE_S), name);
        body = BT(BT_PLUGIN_TRUST_BODY);
        secondary = BT(BT_PLUGIN_DONT_TRUST); primary = BT(BT_PLUGIN_TRUST);
        ink = BUDDY_COLOR_WARNING;
        break;
    case PROMPT_CRASHED:
        eyebrow = BT(BT_PLUGIN_CRASHED_EYEBROW);
        snprintf(title, sizeof(title), BT(BT_PLUGIN_CRASHED_TITLE_S), name);
        body = BT(BT_PLUGIN_CRASHED_BODY);
        primary = BT(BT_PLUGIN_TURN_ON);
        ink = BUDDY_COLOR_WARNING;
        break;
    case PROMPT_FAILED:
        eyebrow = BT(BT_PLUGIN_INFO_EYEBROW);
        snprintf(title, sizeof(title), BT(BT_PLUGIN_FAILED_TITLE_S), name);
        body = error_text(s, detail, sizeof(detail));
        ink = BUDDY_COLOR_WARNING;
        break;
    case PROMPT_INFO:
        eyebrow = BT(BT_PLUGIN_INFO_EYEBROW);
        snprintf(title, sizeof(title), "%s", name);
        body = buddy_plugin_description(m, buddy_language_code());
        break;
    case PROMPT_REMOVE:
        eyebrow = BT(BT_PLUGIN_INFO_EYEBROW);
        snprintf(title, sizeof(title), BT(BT_PLUGIN_REMOVE_TITLE_S), name);
        body = BT(BT_PLUGIN_REMOVE_BODY);
        secondary = BT(BT_PLUGIN_CANCEL); primary = BT(BT_PLUGIN_REMOVE);
        ink = BUDDY_COLOR_WARNING;
        break;
    default:
        return;
    }
    lv_label_set_text(p->eyebrow, eyebrow);
    lv_obj_set_style_text_color(p->eyebrow, kit_color(ink), 0);
    lv_label_set_text(p->title, title);
    lv_label_set_text(p->body, body);
    /* The smallest screen has room for the rows or the body: only Info keeps its rows there, so
     * the trust prompt keeps its warning and a notice its whole title. */
    const bool rows = kind != PROMPT_REMOVE && (kind == PROMPT_INFO || BOARD_DISPLAY_HEIGHT >= 300);
    if (rows) {
        kit_prompt_row(p, BT(BT_PLUGIN_VERSION_LABEL), m->version);
        if (m->author[0]) kit_prompt_row(p, BT(BT_PLUGIN_AUTHOR_LABEL), m->author);
        char hash[9];
        buddy_plugin_hex(m->sha256, 4, hash);
        snprintf(detail, sizeof(detail), "%s · %s", BT(s->verified ? BT_PLUGIN_VERIFIED : BT_PLUGIN_UNVERIFIED), hash);
        kit_prompt_row(p, BT(BT_PLUGIN_STATUS_LABEL), detail);
    }
    lv_label_set_text(p->secondary_label, secondary);
    lv_label_set_text(p->primary_label, primary);
    kit_prompt_primary(p->primary, p->primary_label, ink);
    buddy_alert_scene_set(p->scene, scene, ink, NULL);
    if (kind == PROMPT_TRUST) lv_obj_set_width(p->countdown, lv_obj_get_width(p->track));
    kit_prompt_layout(p, kind == PROMPT_TRUST);
    kit_visible(p->page, true);
    /* Above every app's alert, like the display's own Allow screens. */
    buddy_ui_alert_shown(p->page, 3, kind == PROMPT_TRUST ? BUDDY_MASCOT_THINKING : BUDDY_MASCOT_ERROR);
}

/* ---- Loading and running ---- */
static bool load(unsigned slot)
{
    slot_t *s = &host.slots[slot];
    if (s->elf) return true;
    s->missing[0] = 0;
    host.loading = (int)slot;
    bp_running((int)slot, s->manifest->sha256);
    void *elf = NULL;
    uintptr_t start = 0, end = 0;
    bool ok = bp_load(slot, s->manifest, &elf, &start, &end, s->missing, sizeof(s->missing));
    host.loading = -1;
    if (!ok || !s->registered) {
        if (elf) bp_unload(elf);
        bp_running(-1, NULL);
        s->registered = false;
        s->error = BUDDY_PLUGIN_ERR_LOAD;
        ESP_LOGE(TAG, "%s did not load%s%s", s->manifest->id, s->missing[0] ? ": needs " : "", s->missing);
        return false;
    }
    s->elf = elf;
    s->code_start = start;
    s->code_end = end;
    ESP_LOGI(TAG, "%s %s loaded at %p", s->manifest->id, s->manifest->version, (void *)start);
    return true;
}

/* The user opened the slot's app: ask what must be asked, then run it. */
static void start(unsigned slot)
{
    slot_t *s = &host.slots[slot];
    if (!filled(slot)) return;
    if (s->error != BUDDY_PLUGIN_OK) { prompt_show(PROMPT_FAILED, slot); return; }
    if (s->off) { prompt_show(PROMPT_CRASHED, slot); return; }
    if (!s->trusted) { prompt_show(PROMPT_TRUST, slot); return; }
    if (!load(slot)) { prompt_show(PROMPT_FAILED, slot); buddy_ui_refresh_status(); return; }
    if (!s->created) {
        s->created = true;
        CALL(slot, create, s->page);
        CALL(slot, theme);
    }
    CALL(slot, show, s->shown);
    buddy_ui_refresh_status();
}

/* ---- The slots' hooks ---- */
static void arm_notice(void);
static void preload_tick(lv_timer_t *timer);

static lv_obj_t *slot_create(unsigned slot, lv_obj_t *screen)
{
    bool first = !host.screen;
    host.screen = screen;
    if (first) {
        arm_notice();
        lv_timer_create(preload_tick, 2500, NULL);
    }
    slot_t *s = &host.slots[slot];
    s->page = kit_box(screen, 0, 0, BOARD_DISPLAY_WIDTH, BOARD_DISPLAY_HEIGHT - 44);
    lv_obj_add_flag(s->page, LV_OBJ_FLAG_HIDDEN);
    if (!host.badge) {
        /* Developer mode's badge sits in the footer, over everything, while it is on. */
        const bool narrow = BOARD_DISPLAY_WIDTH < 480;
        host.badge = kit_text(lv_layer_top(), BT(BT_PLUGIN_DEV_BADGE), narrow ? BOARD_DISPLAY_WIDTH / 2 - 20 : BOARD_DISPLAY_WIDTH - 204,
                              BOARD_DISPLAY_HEIGHT - 32, 40, &buddy_language_font_14, BUDDY_COLOR_WARNING);
        lv_obj_set_style_text_align(host.badge, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_border_width(host.badge, 1, 0);
        lv_obj_set_style_border_color(host.badge, kit_color(BUDDY_COLOR_WARNING), 0);
        lv_obj_set_style_radius(host.badge, buddy_theme_round(4), 0);
        kit_visible(host.badge, bp_developer());
    }
    return s->page;
}

static void slot_show(unsigned slot, bool shown)
{
    slot_t *s = &host.slots[slot];
    if (s->page) kit_visible(s->page, shown);
    bool opened = shown && !s->shown;
    s->shown = shown;
    if (!filled(slot)) return;
    if (opened) { start(slot); return; }
    if (s->created) CALL(slot, show, shown);
    if (!shown && host.prompt_kind == PROMPT_TRUST && host.prompt_slot == slot) prompt_answer(false);
}

static void slot_theme(unsigned slot) { if (host.slots[slot].created) CALL(slot, theme); }
static void slot_second(unsigned slot) { if (host.slots[slot].created) CALL(slot, second); }

/* A plugin turned off at start says so once the start screen is gone. */
static void notice_tick(lv_timer_t *timer)
{
    if (buddy_ui_env()->startup) return;
    lv_timer_del(timer);
    buddy_plugins_started();
}

static void arm_notice(void)
{
    if (host.crashed_slot >= 0 && host.screen) lv_timer_create(notice_tick, 500, NULL);
}

/* A plugin whose manifest says "autoload" can only ask to open once it runs, so a trusted one
 * that is switched on loads a few seconds after the start screen, without showing, instead of
 * waiting for the user to open it. It loads under the same crash watch as when opened: a crash
 * turns it off at the next start. Checked again every few seconds for plugins trusted, installed
 * or switched back on since. */
static void preload_tick(lv_timer_t *timer)
{
    static uint8_t settled;
    (void)timer;
    if (buddy_ui_env()->startup) { settled = 0; return; }
    if (settled < 2) { ++settled; return; }
    for (unsigned i = 0; i < host.count; ++i) {
        slot_t *s = &host.slots[i];
        if (!filled(i) || !s->manifest->autoload || s->created || !s->trusted || s->off || s->error != BUDDY_PLUGIN_OK) continue;
        if (!load(i)) { buddy_ui_refresh_status(); continue; }
        s->created = true;
        CALL(i, create, s->page);
        CALL(i, theme);
        ESP_LOGI(TAG, "%s started in the background (autoload)", s->manifest->id);
        buddy_ui_refresh_status();
    }
}
static void slot_update(unsigned slot) { if (host.slots[slot].created) CALL(slot, update); }

static const char *slot_status(unsigned slot, char *buffer, size_t size, bool home)
{
    slot_t *s = &host.slots[slot];
    if (!filled(slot)) return "";
    if (s->error != BUDDY_PLUGIN_OK) return error_text(s, buffer, size);
    if (s->off) return BT(BT_PLUGIN_TURNED_OFF);
    if (!s->trusted) return BT(BT_PLUGIN_TAP_TO_TRUST);
    if (s->registered && s->app.status) {
        int before = host.calling; host.calling = (int)slot;
        const char *text = s->app.status(buffer, size, home);
        host.calling = before;
        if (text) return text;
    }
    return buddy_plugin_description(s->manifest, buddy_language_code());
}

static const char *slot_title(unsigned slot, bool short_form)
{
    (void)short_form;
    return display_name(slot);
}

static bool slot_offered(unsigned slot) { return filled(slot); }
static void slot_held(unsigned slot) { if (filled(slot)) prompt_show(PROMPT_INFO, slot); }

static bool slot_wants_screen(unsigned slot)
{
    slot_t *s = &host.slots[slot];
    if (!s->created || !s->app.wants_screen) return false;
    int before = host.calling; host.calling = (int)slot;
    bool wants = s->app.wants_screen();
    host.calling = before;
    return wants;
}
static bool slot_auto_open(const buddy_stats_t *stats) { (void)stats; return true; }

static void slot_icon(unsigned slot, buddy_icon_pen_t *pen)
{
    if (!filled(slot)) return;
    const buddy_plugin_manifest_t *m = host.slots[slot].manifest;
    if (!m->icon_lines && !m->icon_boxes) {
        /* No icon: a plain tile with a plug. */
        buddy_icon_box(pen, 22, 22, 56, 56, 12);
        buddy_icon_line(pen, 40, 36, 40, 50);
        buddy_icon_line(pen, 60, 36, 60, 50);
        buddy_icon_line(pen, 50, 58, 50, 70);
        return;
    }
    for (unsigned i = 0; i < m->icon_boxes; ++i) buddy_icon_box(pen, m->boxes[i][0], m->boxes[i][1], m->boxes[i][2], m->boxes[i][3], m->boxes[i][4]);
    for (unsigned i = 0; i < m->icon_lines; ++i) buddy_icon_line(pen, m->lines[i][0], m->lines[i][1], m->lines[i][2], m->lines[i][3]);
    /* The plugin badge: a small plug in the top right corner, so a plugin never passes for a
     * built-in app. */
    buddy_icon_box(pen, 74, 2, 24, 24, 6);
    buddy_icon_line(pen, 81, 8, 81, 13);
    buddy_icon_line(pen, 91, 8, 91, 13);
    buddy_icon_line(pen, 86, 18, 86, 21);
}

static const char *const slot_keys[BUDDY_PLUGIN_SLOTS] = {"p_slot0", "p_slot1", "p_slot2", "p_slot3", "p_slot4", "p_slot5"};

#define SLOT_HOOKS(n)                                                                                  \
    static lv_obj_t *create_##n(lv_obj_t *screen) { return slot_create(n, screen); }                   \
    static void show_##n(bool shown) { slot_show(n, shown); }                                          \
    static void theme_##n(void) { slot_theme(n); }                                                     \
    static void second_##n(void) { slot_second(n); }                                                   \
    static void update_##n(const buddy_stats_t *stats) { (void)stats; slot_update(n); }               \
    static const char *status_##n(char *b, size_t z, bool h) { return slot_status(n, b, z, h); }       \
    static const char *title_##n(bool s) { return slot_title(n, s); }                                  \
    static bool offered_##n(void) { return slot_offered(n); }                                          \
    static void held_##n(void) { slot_held(n); }                                                       \
    static bool wants_##n(void) { return slot_wants_screen(n); }                                       \
    static void icon_##n(buddy_icon_pen_t *pen) { slot_icon(n, pen); }
SLOT_HOOKS(0) SLOT_HOOKS(1) SLOT_HOOKS(2) SLOT_HOOKS(3) SLOT_HOOKS(4) SLOT_HOOKS(5)

#define SLOT_DEF(n) {                                                                                  \
        .id = BUDDY_PLUGIN_FIRST_ID + n, .key = slot_keys[n], .sizes = BUDDY_APP_SIZE_ALL, .auto_rank = 200 + n, \
        .icon = icon_##n, .create = create_##n, .theme = theme_##n, .show = show_##n,                \
        .update = update_##n, .second = second_##n, .status = status_##n, .offered = offered_##n,    \
        .wants_screen = wants_##n, .auto_open = slot_auto_open, .title = title_##n, .held = held_##n }
static buddy_app_def_t slot_defs[BUDDY_PLUGIN_SLOTS] = {SLOT_DEF(0), SLOT_DEF(1), SLOT_DEF(2), SLOT_DEF(3), SLOT_DEF(4), SLOT_DEF(5)};

const buddy_app_def_t *buddy_plugin_app(unsigned slot)
{
    return slot < BUDDY_PLUGIN_SLOTS ? &slot_defs[slot] : NULL;
}

/* A filled slot is named by its plugin's key; an empty one keeps a placeholder no setting uses. */
static void name_slot(unsigned slot)
{
    slot_defs[slot].key = filled(slot) ? host.slots[slot].manifest->key : slot_keys[slot];
}

/* ---- Start ---- */
static void store_defaults(unsigned slot);

void buddy_plugins_init(void)
{
    host.count = bp_slot_count();
    if (host.count > BUDDY_PLUGIN_SLOTS) host.count = BUDDY_PLUGIN_SLOTS;
    uint8_t sha[32];
    int crashed = bp_crashed_slot(sha);
    for (unsigned i = 0; i < host.count; ++i) {
        read_slot(i);
        store_defaults(i);
        if (filled(i)) ESP_LOGI(TAG, "slot %u: %s %s (%s%s%s)", i, host.slots[i].manifest->id, host.slots[i].manifest->version,
                                host.slots[i].verified ? "verified" : "unverified", host.slots[i].trusted ? ", trusted" : "",
                                host.slots[i].off ? ", off" : "");
    }
    if (crashed >= 0 && filled((unsigned)crashed) && !memcmp(host.slots[crashed].manifest->sha256, sha, 32)) {
        slot_t *s = &host.slots[crashed];
        s->off = s->crashed = true;
        bp_set_off((unsigned)crashed, true);
        host.crashed_slot = crashed;
        ESP_LOGE(TAG, "%s was running when ClawPal crashed; it is turned off", s->manifest->id);
        arm_notice();
    }
}

void buddy_plugins_started(void)
{
    if (host.crashed_slot >= 0) { prompt_show(PROMPT_CRASHED, (unsigned)host.crashed_slot); host.crashed_slot = -1; }
}

bool buddy_plugins_developer(void) { return bp_developer(); }

/* ---- From the network (the UI lock is taken here) ---- */
static int find_id(const char *id, int except)
{
    for (unsigned i = 0; i < host.count; ++i)
        if ((int)i != except && filled(i) && !strcmp(host.slots[i].manifest->id, id)) return (int)i;
    return -1;
}

/* Each setting starts at its default, and a value an earlier version kept that this one no longer
 * allows goes back to it, so the plugin always reads a value it offered. */
static void store_defaults(unsigned slot)
{
    if (!filled(slot)) return;
    const buddy_plugin_manifest_t *m = host.slots[slot].manifest;
    for (unsigned i = 0; i < m->setting_count; ++i) {
        const buddy_plugin_setting_t *setting = &m->settings[i];
        char value[BUDDY_PLUGIN_TEXT_MAX + 1];
        int length = bp_store_get(slot, setting->key, value, sizeof(value) - 1);
        if (length >= 0 && length < (int)sizeof(value) && buddy_plugin_setting_valid(m, setting, value, (size_t)length)) continue;
        buddy_plugin_setting_default(m, setting, value, sizeof(value));
        if (!bp_store_set(slot, setting->key, value, strlen(value))) ESP_LOGW(TAG, "%s: no room for setting %s", m->id, setting->key);
    }
}

static struct {
    buddy_plugin_upload_t upload;
    int slot;
    bool previous_trusted;
} incoming = {.slot = -1};

static int free_slot(void)
{
    for (unsigned i = 0; i < host.count; ++i) if (!filled(i)) return (int)i;
    return -1;
}

buddy_plugin_error_t buddy_plugins_upload(uint32_t offset, const uint8_t *data, uint32_t length, uint32_t total,
                                          char *result, size_t result_size)
{
    buddy_plugin_error_t error = buddy_plugin_upload_chunk(&incoming.upload, offset, length, total);
    if (error != BUDDY_PLUGIN_OK) return error;
    if (offset == 0) {
        /* Refuse what can be refused before anything is written: the header, the manifest and
         * the API version, all in the first chunk. */
        buddy_plugin_layout_t layout;
        error = buddy_plugin_layout(data, length, total, &layout);
        if (error == BUDDY_PLUGIN_OK && length < BUDDY_PLUGIN_HEADER_SIZE + layout.manifest_length) error = BUDDY_PLUGIN_ERR_UPLOAD;
        buddy_plugin_manifest_t *m = error == BUDDY_PLUGIN_OK ? alloc_large(sizeof(*m)) : NULL;
        if (error == BUDDY_PLUGIN_OK && !m) error = BUDDY_PLUGIN_ERR_STORAGE;
        if (error == BUDDY_PLUGIN_OK)
            error = buddy_plugin_manifest_parse((const char *)data + BUDDY_PLUGIN_HEADER_SIZE, layout.manifest_length, layout.elf_length, m);
        if (error == BUDDY_PLUGIN_OK) error = buddy_plugin_api_check(m, CLAWPAL_API_MAJOR, CLAWPAL_API_MINOR);
        if (error == BUDDY_PLUGIN_OK) {
            board_lvgl_lock(-1);
            int same = find_id(m->id, -1), slot = free_slot();
            /* Without a free slot an update takes its old version's place. */
            if (slot < 0) slot = same;
            incoming.slot = slot;
            incoming.previous_trusted = same >= 0 && host.slots[same].trusted;
            if (slot >= 0 && slot == same) forget((unsigned)slot);
            board_lvgl_unlock();
            if (slot < 0) error = BUDDY_PLUGIN_ERR_FULL;
            else if (!bp_slot_begin((unsigned)slot)) error = BUDDY_PLUGIN_ERR_STORAGE;
        }
        free(m);
        if (error != BUDDY_PLUGIN_OK) { incoming.upload.active = false; return error; }
    }
    if (incoming.slot < 0 || !bp_slot_write((unsigned)incoming.slot, offset, data, length)) {
        incoming.upload.active = false;
        return BUDDY_PLUGIN_ERR_STORAGE;
    }
    if (!buddy_plugin_upload_complete(&incoming.upload)) {
        snprintf(result, result_size, "{\"status\":\"receiving\",\"received\":%lu}", (unsigned long)incoming.upload.received);
        return BUDDY_PLUGIN_OK;
    }
    incoming.upload.active = false;
    unsigned slot = (unsigned)incoming.slot;
    incoming.slot = -1;
    buddy_plugin_manifest_t *m = alloc_large(sizeof(*m));
    bool verified = false;
    error = m ? bp_slot_commit(slot, total, m, &verified) : BUDDY_PLUGIN_ERR_STORAGE;
    if (error != BUDDY_PLUGIN_OK) {
        free(m);
        bp_slot_erase(slot);
        board_lvgl_lock(-1);
        forget(slot);
        buddy_ui_refresh_apps();
        board_lvgl_unlock();
        return error;
    }
    board_lvgl_lock(-1);
    /* The new version replaces any other with the same id. Developer mode carries a trusted
     * version's trust over to its replacement; otherwise trust is for the old hash only. */
    for (int other; (other = find_id(m->id, (int)slot)) >= 0;) {
        bool shown = host.slots[other].shown;
        forget((unsigned)other);
        bp_slot_erase((unsigned)other);
        if (shown) buddy_ui_leave_app(slot_id((unsigned)other));
    }
    forget(slot);
    /* A new package starts switched on: the off switch was for what crashed. */
    bp_set_off(slot, false);
    bool carried = !verified && incoming.previous_trusted && bp_developer();
    if (verified || carried) bp_set_trusted(slot, m->sha256, true);
    read_slot(slot);
    store_defaults(slot);
    slot_t *s = &host.slots[slot];
    ESP_LOGI(TAG, "installed %s %s in slot %u (%s%s)", m->id, m->version, slot, verified ? "verified" : "unverified",
             carried ? ", trusted by developer mode" : "");
    char hash[65];
    buddy_plugin_hex(m->sha256, 32, hash);
    snprintf(result, result_size, "{\"status\":\"installed\",\"id\":\"%s\",\"slot\":%u,\"verified\":%s,\"trusted\":%s,\"sha256\":\"%s\"}",
             m->id, slot, verified ? "true" : "false", s->trusted ? "true" : "false", hash);
    buddy_ui_refresh_apps();
    if (s->shown) start(slot);
    board_lvgl_unlock();
    free(m);
    return BUDDY_PLUGIN_OK;
}

/* ---- JSON out, bounded ---- */
typedef struct { char *out; size_t size, used; bool full; } json_out_t;

static void put(json_out_t *j, const char *format, ...) __attribute__((format(printf, 2, 3)));
static void put(json_out_t *j, const char *format, ...)
{
    if (j->full) return;
    va_list args;
    va_start(args, format);
    int n = vsnprintf(j->out + j->used, j->size - j->used, format, args);
    va_end(args);
    if (n < 0 || (size_t)n >= j->size - j->used) { j->full = true; return; }
    j->used += (size_t)n;
}

/* A JSON string. Manifest text is checked display text; escape what JSON needs. */
static void put_string(json_out_t *j, const char *value)
{
    put(j, "\"");
    for (const unsigned char *c = (const unsigned char *)value; *c && !j->full; ++c) {
        if (*c == '"' || *c == '\\') put(j, "\\%c", *c);
        else if (*c < 0x20) put(j, "\\u%04x", *c);
        else put(j, "%c", *c);
    }
    put(j, "\"");
}

static const char *const json_languages[BUDDY_PLUGIN_LANGUAGES] = {"en", "pl"};

static void put_label(json_out_t *j, const buddy_plugin_manifest_t *m, const buddy_plugin_setting_t *s, int choice)
{
    put(j, "{");
    for (unsigned i = 0; i < BUDDY_PLUGIN_LANGUAGES; ++i) {
        put(j, "%s\"%s\":", i ? "," : "", json_languages[i]);
        put_string(j, choice < 0 ? buddy_plugin_setting_label(m, s, json_languages[i])
                                 : buddy_plugin_choice_label(m, s, (unsigned)choice, json_languages[i]));
    }
    put(j, "}");
}

/* A setting's current value: what the plugin's storage holds, or the default when that is not a
 * value the setting allows. */
static void setting_value(unsigned slot, const buddy_plugin_setting_t *s, char *value, size_t size)
{
    const buddy_plugin_manifest_t *m = host.slots[slot].manifest;
    int length = bp_store_get(slot, s->key, value, size - 1);
    if (length < 0 || length >= (int)size || !buddy_plugin_setting_valid(m, s, value, (size_t)length))
        buddy_plugin_setting_default(m, s, value, size);
    else value[length] = 0;
}

static void put_setting(json_out_t *j, unsigned slot, const buddy_plugin_setting_t *s)
{
    static const char *const types[] = {"switch", "choice", "number", "text"};
    const buddy_plugin_manifest_t *m = host.slots[slot].manifest;
    char value[BUDDY_PLUGIN_TEXT_MAX + 1], initial[BUDDY_PLUGIN_TEXT_MAX + 1];
    setting_value(slot, s, value, sizeof(value));
    buddy_plugin_setting_default(m, s, initial, sizeof(initial));
    put(j, "{\"key\":\"%s\",\"type\":\"%s\",\"label\":", s->key, types[s->type]);
    put_label(j, m, s, -1);
    switch (s->type) {
    case BUDDY_PLUGIN_SETTING_SWITCH:
        put(j, ",\"default\":%s,\"value\":%s", initial[0] == '1' ? "true" : "false", value[0] == '1' ? "true" : "false");
        break;
    case BUDDY_PLUGIN_SETTING_NUMBER:
        put(j, ",\"min\":%ld,\"max\":%ld,\"default\":%s,\"value\":%s", (long)s->min, (long)s->max, initial, value);
        break;
    case BUDDY_PLUGIN_SETTING_CHOICE:
        put(j, ",\"choices\":[");
        for (unsigned i = 0; i < s->choice_count; ++i) {
            put(j, "%s{\"value\":\"%s\",\"label\":", i ? "," : "", m->pool + s->choice_value[i]);
            put_label(j, m, s, (int)i);
            put(j, "}");
        }
        put(j, "],\"default\":\"%s\",\"value\":\"%s\"", initial, value);
        break;
    default:
        put(j, ",\"max_length\":%u,\"default\":", s->max_length);
        put_string(j, initial);
        put(j, ",\"value\":");
        put_string(j, value);
        break;
    }
    put(j, "}");
}

static void usage(unsigned *used, uint32_t *bytes)
{
    *used = 0;
    *bytes = 0;
    for (unsigned i = 0; i < host.count; ++i)
        if (filled(i)) { ++*used; *bytes += host.slots[i].package_size; }
}

void buddy_plugins_usage(unsigned *slots, unsigned *used, uint32_t *bytes)
{
    board_lvgl_lock(-1);
    *slots = host.count;
    usage(used, bytes);
    board_lvgl_unlock();
}

bool buddy_plugins_describe(char *out, size_t size)
{
    json_out_t j = {.out = out, .size = size};
    board_lvgl_lock(-1);
    unsigned used;
    uint32_t bytes;
    usage(&used, &bytes);
    put(&j, "{\"api\":\"%d.%d\",\"slots\":%u,\"used\":%u,\"bytes\":%lu,\"capacity\":%lu,\"max_package\":%u,\"developer\":%s,\"plugins\":[",
        CLAWPAL_API_MAJOR, CLAWPAL_API_MINOR, host.count, used, (unsigned long)bytes,
        (unsigned long)host.count * BUDDY_PLUGIN_PACKAGE_MAX, (unsigned)BUDDY_PLUGIN_PACKAGE_MAX, bp_developer() ? "true" : "false");
    bool first = true;
    for (unsigned i = 0; i < host.count && !j.full; ++i) {
        if (!filled(i)) continue;
        const slot_t *s = &host.slots[i];
        const buddy_plugin_manifest_t *m = s->manifest;
        char hash[65];
        buddy_plugin_hex(m->sha256, 32, hash);
        const char *state = s->error != BUDDY_PLUGIN_OK ? "refused" : s->off ? "off" : !s->trusted ? "untrusted" : s->elf ? "running" : "ready";
        put(&j, "%s{\"id\":\"%s\",\"key\":\"%s\",\"name\":", first ? "" : ",", m->id, m->key);
        put_string(&j, m->name);
        put(&j, ",\"names\":{");
        for (unsigned k = 0; k < BUDDY_PLUGIN_LANGUAGES; ++k) {
            put(&j, "%s\"%s\":", k ? "," : "", json_languages[k]);
            put_string(&j, buddy_plugin_name(m, json_languages[k]));
        }
        put(&j, "},\"description\":{");
        for (unsigned k = 0; k < BUDDY_PLUGIN_LANGUAGES; ++k) {
            put(&j, "%s\"%s\":", k ? "," : "", json_languages[k]);
            put_string(&j, buddy_plugin_description(m, json_languages[k]));
        }
        put(&j, "},\"author\":");
        put_string(&j, m->author);
        put(&j, ",\"version\":\"%s\",\"api\":\"%u.%u\",\"slot\":%u,\"size\":%lu,\"package\":%lu,\"sha256\":\"%s\","
            "\"verified\":%s,\"trusted\":%s,\"state\":\"%s\",\"error\":\"%s\",\"missing\":\"%s\",\"icon\":{\"lines\":[",
            m->version, m->api_major, m->api_minor, i, (unsigned long)m->elf_size, (unsigned long)s->package_size, hash,
            s->verified ? "true" : "false", s->trusted ? "true" : "false", state, buddy_plugin_error_name(s->error), s->missing);
        for (unsigned k = 0; k < m->icon_lines; ++k)
            put(&j, "%s[%u,%u,%u,%u]", k ? "," : "", m->lines[k][0], m->lines[k][1], m->lines[k][2], m->lines[k][3]);
        put(&j, "],\"boxes\":[");
        for (unsigned k = 0; k < m->icon_boxes; ++k)
            put(&j, "%s[%u,%u,%u,%u,%u]", k ? "," : "", m->boxes[k][0], m->boxes[k][1], m->boxes[k][2], m->boxes[k][3], m->boxes[k][4]);
        put(&j, "]},\"settings\":[");
        for (unsigned k = 0; k < m->setting_count; ++k) {
            if (k) put(&j, ",");
            put_setting(&j, i, &m->settings[k]);
        }
        put(&j, "],\"permissions\":[");
        for (unsigned k = 0; k < m->permission_count; ++k) {
            if (k) put(&j, ",");
            put_string(&j, m->pool + m->permission[k]);
        }
        put(&j, "],\"domains\":[");
        for (unsigned k = 0; k < m->domain_count; ++k) {
            put(&j, "%s{\"host\":", k ? "," : "");
            put_string(&j, m->pool + m->domain_host[k]);
            put(&j, ",\"why\":");
            put_string(&j, m->pool + m->domain_why[k]);
            put(&j, "}");
        }
        put(&j, "]}");
        first = false;
    }
    put(&j, "]}");
    board_lvgl_unlock();
    return !j.full;
}

buddy_plugin_error_t buddy_plugins_set_settings(const char *id, const char *values, size_t length, bool *found)
{
    *found = false;
    buddy_plugin_values_t *parsed = alloc_large(sizeof(*parsed));
    if (!parsed) return BUDDY_PLUGIN_ERR_STORAGE;
    board_lvgl_lock(-1);
    int slot = find_id(id, -1);
    *found = slot >= 0;
    buddy_plugin_error_t error = slot < 0 ? BUDDY_PLUGIN_ERR_SETTINGS : buddy_plugin_values_parse(host.slots[slot].manifest, values, length, parsed);
    for (unsigned i = 0; error == BUDDY_PLUGIN_OK && i < parsed->count; ++i)
        if (!bp_store_set((unsigned)slot, host.slots[slot].manifest->settings[parsed->setting[i]].key, parsed->value[i], strlen(parsed->value[i])))
            error = BUDDY_PLUGIN_ERR_STORAGE;
    if (error == BUDDY_PLUGIN_OK) {
        ESP_LOGI(TAG, "%s: %u settings changed from the PC", id, parsed->count);
        /* The theme hook redraws for a new look or language; new settings change the same things. */
        if (host.slots[slot].created) CALL(slot, theme);
        buddy_ui_refresh_status();
    }
    board_lvgl_unlock();
    free(parsed);
    return error;
}

bool buddy_plugins_remove_id(const char *id)
{
    board_lvgl_lock(-1);
    int slot = find_id(id, -1);
    if (slot >= 0) {
        if (host.prompt_kind != PROMPT_NONE && host.prompt_slot == (unsigned)slot) prompt_close();
        remove_slot((unsigned)slot);
    }
    board_lvgl_unlock();
    return slot >= 0;
}

bool buddy_plugins_open_id(const char *id)
{
    board_lvgl_lock(-1);
    int slot = find_id(id, -1);
    /* Opening only shows the app; an untrusted one still waits for a touch on the display. */
    if (slot >= 0) {
        if (host.slots[slot].shown) start((unsigned)slot);
        else buddy_ui_select_app((buddy_app_t)slot_id((unsigned)slot));
    }
    board_lvgl_unlock();
    return slot >= 0;
}

/* ---- What plugins call (clawpal_plugin.h) ---- */
int cp_register(const cp_app_t *app)
{
    if (host.loading < 0 || !app || app->size < offsetof(cp_app_t, destroy) || app->api_major != CLAWPAL_API_MAJOR ||
        app->api_minor > CLAWPAL_API_MINOR) return -1;
    slot_t *s = &host.slots[host.loading];
    memset(&s->app, 0, sizeof(s->app));
    /* A plugin built for a later minor may have a longer struct; read only what this one knows. */
    memcpy(&s->app, app, app->size < sizeof(s->app) ? app->size : sizeof(s->app));
    s->registered = true;
    return 0;
}

int cp_screen_width(void) { return BOARD_DISPLAY_WIDTH; }
int cp_screen_height(void) { return BOARD_DISPLAY_HEIGHT; }
int cp_page_height(void) { return BOARD_DISPLAY_HEIGHT - 44; }
void cp_open(void)
{
    int slot = CALLER();
    if (slot >= 0) buddy_ui_show_app(slot_id((unsigned)slot));
}

uint32_t cp_color(cp_color_role_t role)
{
    switch (role) {
    case CP_COLOR_BG: return BUDDY_COLOR_BG;
    case CP_COLOR_SURFACE: return BUDDY_COLOR_SURFACE;
    case CP_COLOR_PRESSED: return BUDDY_COLOR_PRESSED;
    case CP_COLOR_TEXT: return BUDDY_COLOR_TEXT;
    case CP_COLOR_MUTED: return BUDDY_COLOR_MUTED;
    case CP_COLOR_RULE: return BUDDY_COLOR_RULE;
    case CP_COLOR_ACCENT: return BUDDY_COLOR_ACCENT;
    case CP_COLOR_WARNING: return BUDDY_COLOR_WARNING;
    }
    return BUDDY_COLOR_TEXT;
}

cp_look_t cp_look(void)
{
    unsigned theme = buddy_ui_env()->settings ? buddy_ui_env()->settings->theme : 0;
    return theme < 4 ? (cp_look_t)theme : CP_LOOK_CRAB;
}
int cp_round(int radius) { return buddy_theme_round(radius); }
void cp_theme_heading(lv_obj_t *label) { buddy_theme_heading(label); }
void cp_theme_numerals(lv_obj_t *label) { buddy_theme_numerals(label); }
void cp_theme_type(lv_obj_t *root) { buddy_theme_type(root); }
const lv_font_t *cp_font(int size)
{
    return size >= 48 ? &buddy_language_font_48 : size >= 32 ? &buddy_language_font_32 : size >= 24 ? &buddy_language_font_24 :
           size >= 20 ? &buddy_language_font_20 : size >= 16 ? &buddy_language_font_16 : &buddy_language_font_14;
}

lv_obj_t *cp_box(lv_obj_t *parent, int x, int y, int w, int h) { return kit_box(parent, x, y, w, h); }
lv_obj_t *cp_text(lv_obj_t *parent, const char *value, int x, int y, int width, const lv_font_t *font, uint32_t ink)
{
    return kit_text(parent, value, x, y, width, font, ink);
}
lv_obj_t *cp_card(lv_obj_t *parent, int radius) { return kit_surface_card(parent, radius); }
lv_obj_t *cp_button(lv_obj_t *parent, const char *label, int x, int y, int width, int height, lv_obj_t **caption)
{
    return kit_action_button(parent, label, x, y, width, height, caption);
}
void cp_button_enabled(lv_obj_t *button, bool enabled) { kit_button_enabled(button, enabled); }
lv_obj_t *cp_progress_bar(lv_obj_t *parent, int x, int y, int width) { return kit_progress_bar(parent, x, y, width); }
void cp_visible(lv_obj_t *obj, bool shown) { kit_visible(obj, shown); }
void cp_set_text(lv_obj_t *label, const char *value) { kit_set_label(label, value); }

const char *cp_str(const char *key)
{
    int slot = CALLER();
    const char *value = slot >= 0 && filled((unsigned)slot) ? buddy_plugin_string(host.slots[slot].manifest, buddy_language_code(), key) : NULL;
    return value ? value : key;
}
const char *cp_language(void) { return buddy_language_code(); }

int64_t cp_wall_clock(void) { return kit_wall_clock(); }
uint32_t cp_millis(void) { return lv_tick_get(); }
bool cp_pc_connected(void) { return buddy_ui_pc_fresh(); }
bool cp_wifi_connected(void) { return bp_network_up(); }

/* ---- API 1.1 ---- */
bool cp_location(cp_location_t *out)
{
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    const buddy_settings_t *settings = buddy_ui_env()->settings;
    /* A place is set once it has a name: the PC app sends the name with its coordinates. */
    if (!settings || !settings->city[0]) return false;
    snprintf(out->name, sizeof(out->name), "%s", settings->city);
    out->latitude = settings->latitude;
    out->longitude = settings->longitude;
    return true;
}

bool cp_clock_24h(void)
{
    const buddy_settings_t *settings = buddy_ui_env()->settings;
    return !settings || settings->use_24h;
}
uint32_t cp_random(void) { return esp_random(); }
void cp_log(const char *format, ...)
{
    int slot = CALLER();
    char line[160];
    va_list args;
    va_start(args, format);
    vsnprintf(line, sizeof(line), format, args);
    va_end(args);
    ESP_LOGI(TAG, "[%s] %s", slot >= 0 && filled((unsigned)slot) ? host.slots[slot].manifest->id : "?", line);
}

int cp_store_get(const char *key, void *buffer, size_t size)
{
    int slot = CALLER();
    return slot >= 0 ? bp_store_get((unsigned)slot, key, buffer, size) : -1;
}
bool cp_store_set(const char *key, const void *value, size_t length)
{
    int slot = CALLER();
    return slot >= 0 && length <= 256 && bp_store_set((unsigned)slot, key, value, length);
}
bool cp_store_erase(const char *key)
{
    int slot = CALLER();
    return slot >= 0 && bp_store_erase((unsigned)slot, key);
}

int cp_http_get(const char *url, size_t max_bytes, cp_http_done_t done, void *user)
{
    int slot = owner_of((uintptr_t)done);
    if (slot < 0 || !done || !url) return CP_HTTP_FAILED;
    slot_t *s = &host.slots[slot];
    if (s->http_busy) return CP_HTTP_BUSY;
    if (!cp_wifi_connected()) return CP_HTTP_OFFLINE;
    if (strncmp(url, "http://", 7) && strncmp(url, "https://", 8)) return CP_HTTP_FAILED;
    if (max_bytes == 0 || max_bytes > CP_HTTP_MAX_BYTES) max_bytes = CP_HTTP_MAX_BYTES;
    s->http_done = done;
    s->http_user = user;
    s->http_busy = true;
    /* Unique across slots and reloads, so a late reply never reaches a plugin that didn't ask. */
    static uint32_t requests;
    s->http_generation = ++requests ? requests : ++requests;
    int started = bp_http_get((unsigned)slot, s->http_generation, url, max_bytes);
    if (started < 0) s->http_busy = false;
    return started;
}

void buddy_plugin_http_done(unsigned slot, uint32_t generation, int status, const char *body, size_t length)
{
    if (slot >= host.count || !loaded(slot)) return;
    slot_t *s = &host.slots[slot];
    if (!s->http_busy || generation != s->http_generation) return;
    s->http_busy = false;
    int before = host.calling; host.calling = (int)slot;
    s->http_done(status, body ? body : "", body ? length : 0, s->http_user);
    host.calling = before;
}

/* LVGL timers and animations a plugin starts, so unloading it stops them. */
lv_timer_t *buddy_plugin_timer_create(lv_timer_cb_t callback, uint32_t period, void *user)
{
    lv_timer_t *timer = lv_timer_create(callback, period, user);
    int slot = owner_of((uintptr_t)callback);
    if (timer && slot >= 0) {
        slot_t *s = &host.slots[slot];
        for (unsigned i = 0; i < PLUGIN_TIMERS; ++i) if (!s->timers[i]) { s->timers[i] = timer; return timer; }
        /* Past the limit the plugin's timer still runs; the plugin must delete it in destroy. */
        ESP_LOGW(TAG, "slot %d has more than %d timers", slot, PLUGIN_TIMERS);
    }
    return timer;
}

void buddy_plugin_timer_del(lv_timer_t *timer)
{
    for (unsigned i = 0; i < host.count; ++i)
        for (unsigned t = 0; t < PLUGIN_TIMERS; ++t) if (host.slots[i].timers[t] == timer) host.slots[i].timers[t] = NULL;
    if (timer) lv_timer_del(timer);
}

lv_anim_t *buddy_plugin_anim_start(const lv_anim_t *anim)
{
    int slot = anim ? owner_of((uintptr_t)anim->exec_cb) : -1;
    if (slot >= 0 && anim->var) {
        slot_t *s = &host.slots[slot];
        int empty = -1;
        for (int i = 0; i < PLUGIN_ANIMS; ++i) {
            if (s->anims[i].var == anim->var && s->anims[i].exec == anim->exec_cb) { empty = -2; break; }
            if (!s->anims[i].var && empty == -1) empty = i;
        }
        if (empty >= 0) { s->anims[empty].var = anim->var; s->anims[empty].exec = anim->exec_cb; }
    }
    return lv_anim_start(anim);
}
