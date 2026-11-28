/* Codex and Claude Code: an account's usage windows, the PC's recent tasks, and the full-screen
 * alert while a task waits for the user. Both apps share this page; only identity and copy differ. */
#include "buddy_app.h"
#include "buddy_ui_kit.h"
#include "buddy_theme.h"
#include "buddy_language_fonts.h"
#include "buddy_ui_motion.h"
#include "buddy_home_logos.h"
#include "buddy_alert_scene.h"
#include "buddy_agents_app.h"
#include "board.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define C_BG       BUDDY_COLOR_BG
#define C_PRESSED  BUDDY_COLOR_PRESSED
#define C_TEXT     BUDDY_COLOR_TEXT
#define C_MUTED    BUDDY_COLOR_MUTED
#define C_RULE     BUDDY_COLOR_RULE
#define C_ACCENT   BUDDY_COLOR_ACCENT
#define C_WARNING  BUDDY_COLOR_WARNING
/* Above a print alert: a task waiting for an answer is the more urgent of the two. */
#define ALERT_URGENCY 2

/* Codex and Claude Code share one account page; only identity and copy differ. */
typedef struct {
    const lv_img_dsc_t *logo;
    uint32_t accent;
    buddy_text_key_t title, update_needed, open_on_pc, open_body, sign_in_body, update_body, no_limits_body, reading_body;
} agent_copy_t;

typedef struct {
    const buddy_codex_t *data;
    const agent_copy_t *copy;
    lv_obj_t *page, *logo, *heading, *plan, *status, *age, *mascot;
    lv_obj_t *tab_track, *tabs[2], *tab_labels[2];
    lv_obj_t *usage_body, *tasks_body, *empty_title, *empty_body, *tasks_empty_title, *tasks_empty_body;
    /* One card per usage window: a gauge of what is left, a marker for time left, and its reset. */
    lv_obj_t *cards[2], *gauges[2], *time_marks[2], *remaining[2], *remaining_captions[2];
    lv_obj_t *window_names[2], *countdowns[2], *resets[2], *paces[2];
    lv_obj_t *task_rows[3], *task_dots[3], *task_titles[3], *task_details[3], *task_states[3];
    int card_top, card_step, card_single_top, gauge_size;
    bool working[3], chip_on_details, chip_below, tasks_selected, tab_initialized, tab_manual;
} agent_view_t;

static struct {
    lv_obj_t *screen;
    agent_view_t codex, claude;
    /* The alert while a Codex or Claude task waits for the user. */
    kit_prompt_t alert;
    buddy_app_t alert_app;
    char alert_key[112], alert_dismissed[112];
} ag;


static bool usage_window_available(const buddy_codex_window_t *window)
{
    return window->available && isfinite(window->remaining_percent) &&
        window->remaining_percent >= 0 && window->remaining_percent <= 100;
}

static bool agent_has_windows(const buddy_codex_t *data)
{
    return buddy_ui_env()->have_stats && data->available &&
        (usage_window_available(&data->primary) || usage_window_available(&data->secondary));
}

static bool agent_stale(const buddy_codex_t *data)
{
    return agent_has_windows(data) && (data->stale || !buddy_ui_pc_fresh());
}

static bool agent_tasks_available(const buddy_codex_t *data)
{
    return buddy_ui_env()->have_stats && data->activity.available;
}

static bool agent_tasks_stale(const buddy_codex_t *data)
{
    return agent_tasks_available(data) && (data->activity.stale || !buddy_ui_pc_fresh() ||
        strcmp(data->activity.status, "closed") == 0 ||
        (uint64_t)data->activity.age_s + lv_tick_elaps(buddy_ui_env()->last_stats_tick) / 1000U > 30U);
}

/* Accents follow each product's logo; everything else uses the shared theme. */
static const agent_copy_t codex_copy = {
    &buddy_logo_codex, 0x8A9CF8, BT_CODEX, BT_CODEX_UPDATE_NEEDED, BT_OPEN_CODEX_ON_YOUR_PC,
    BT_OPEN_CODEX_OR_CHATGPT_ON_YOUR_PC_YOUR_AVAILABLE, BT_SIGN_IN_TO_CODEX_ON_YOUR_PC_BUDDY_WILL,
    BT_UPDATE_OR_INSTALL_CODEX_ON_YOUR_PC_BUDDY_NEEDS, BT_YOUR_ACCOUNT_DID_NOT_REPORT_A_USAGE_WINDOW_BUDDY,
    BT_READING_YOUR_CODEX_ACCOUNT_ON_THE_PC_YOUR_LIMITS,
};

static const agent_copy_t claude_copy = {
    &buddy_logo_claude, 0xDE7656, BT_CLAUDE, BT_CLAUDE_UPDATE_NEEDED, BT_OPEN_CLAUDE_ON_YOUR_PC,
    BT_OPEN_CLAUDE_OR_CHATGPT_ON_YOUR_PC_YOUR_AVAILABLE, BT_SIGN_IN_TO_CLAUDE_ON_YOUR_PC_BUDDY_WILL,
    BT_UPDATE_OR_INSTALL_CLAUDE_ON_YOUR_PC_BUDDY_NEEDS, BT_CLAUDE_NO_LIMITS,
    BT_READING_YOUR_CLAUDE_ACCOUNT_ON_THE_PC_YOUR_LIMITS,
};

static const char *agent_status_text(const buddy_codex_t *data, const agent_copy_t *copy)
{
    if (agent_has_windows(data)) return agent_stale(data) ? BT(BT_CACHED_LIMITS) : BT(BT_ACCOUNT_LIMITS);
    if (!buddy_ui_pc_fresh()) return BT(BT_WAITING_FOR_PC);
    const char *status = data->status;
    if (strcmp(status, "signed_out") == 0 || strcmp(status, "unauthorized") == 0 ||
        strcmp(status, "sign_in") == 0) return BT(BT_SIGN_IN_ON_YOUR_PC);
    if (strcmp(status, "runtime_missing") == 0) return BT(copy->update_needed);
    if (strcmp(status, "no_limits") == 0) return BT(BT_NO_LIMITS_REPORTED);
    if (strcmp(status, "error") == 0 || strcmp(status, "failed") == 0 ||
        (strcmp(status, "unavailable") == 0 && data->running)) return BT(BT_LIMITS_UNAVAILABLE);
    return data->running ? BT(BT_WAITING_FOR_LIMITS) : BT(copy->open_on_pc);
}

static bool codex_has_windows(void) { return agent_has_windows(&buddy_ui_env()->stats->codex); }

static bool claude_has_windows(void) { return agent_has_windows(&buddy_ui_env()->stats->claude); }

static bool codex_stale(void) { return agent_stale(&buddy_ui_env()->stats->codex); }

static bool claude_stale(void) { return agent_stale(&buddy_ui_env()->stats->claude); }

static bool codex_tasks_available(void) { return agent_tasks_available(&buddy_ui_env()->stats->codex); }

static bool claude_tasks_available(void) { return agent_tasks_available(&buddy_ui_env()->stats->claude); }

static bool codex_tasks_stale(void) { return agent_tasks_stale(&buddy_ui_env()->stats->codex); }

static bool claude_tasks_stale(void) { return agent_tasks_stale(&buddy_ui_env()->stats->claude); }

static const char *codex_status_text(void) { return agent_status_text(&buddy_ui_env()->stats->codex, &codex_copy); }

static const char *claude_status_text(void) { return agent_status_text(&buddy_ui_env()->stats->claude, &claude_copy); }

static void activity_age_text(char *buffer, size_t size, uint32_t source_age)
{
    uint64_t age = (uint64_t)source_age + lv_tick_elaps(buddy_ui_env()->last_stats_tick) / 1000U;
    if (age < 60) snprintf(buffer, size, BT(BT_LU_S_AGO), (unsigned long)age);
    else if (age < 3600) snprintf(buffer, size, BT(BT_LU_MIN_AGO), (unsigned long)(age / 60U));
    else if (age < 86400) snprintf(buffer, size, BT(BT_LU_H_AGO), (unsigned long)(age / 3600U));
    else snprintf(buffer, size, BT(BT_LU_D_AGO), (unsigned long)(age / 86400U));
}

static void usage_window_name(char *buffer, size_t size, uint32_t minutes)
{
    if (minutes == 10080U) snprintf(buffer, size, BT(BT_WEEKLY_LIMIT));
    else if (minutes == 1440U) snprintf(buffer, size, BT(BT_DAILY_LIMIT));
    else if (minutes && minutes % 1440U == 0)
        snprintf(buffer, size, BT(BT_LU_DAY_LIMIT), (unsigned long)(minutes / 1440U));
    else if (minutes && minutes % 60U == 0)
        snprintf(buffer, size, BT(BT_LU_HOUR_LIMIT), (unsigned long)(minutes / 60U));
    else if (minutes) snprintf(buffer, size, BT(BT_LU_MINUTE_LIMIT), (unsigned long)minutes);
    else snprintf(buffer, size, BT(BT_USAGE_LIMIT));
}

static void duration_text(char *buffer, size_t size, int64_t seconds)
{
    uint64_t minutes = seconds > 0 ? ((uint64_t)seconds + 59U) / 60U : 0;
    if (minutes >= 1440U) snprintf(buffer, size, BT(BT_LU_D_LU_H), (unsigned long)(minutes / 1440U), (unsigned long)(minutes / 60U % 24U));
    else if (minutes >= 60U) snprintf(buffer, size, BT(BT_LU_H_LU_MIN), (unsigned long)(minutes / 60U), (unsigned long)(minutes % 60U));
    else snprintf(buffer, size, BT(BT_LU_MIN), (unsigned long)(minutes ? minutes : 1U));
}

static void reset_stamp(char *buffer, size_t size, uint32_t resets_at)
{
    time_t timestamp = resets_at;
    struct tm local;
    localtime_r(&timestamp, &local);
    char date[96], hour[40];
    buddy_date(date, sizeof(date), &local, true);
    kit_hour_text(hour, sizeof(hour), &local);
    snprintf(buffer, size, "%s %s", date, hour);
}

/* Projects the window's average use so far. False while it is too early (or the
 * clock is unknown) to say; *runs_out stays 0 when the rest lasts until reset. */
static bool usage_pace(const buddy_codex_window_t *window, int64_t now, int64_t *runs_out)
{
    *runs_out = 0;
    if (!now || !window->resets_at || !window->window_minutes || (int64_t)window->resets_at <= now) return false;
    int64_t length = (int64_t)window->window_minutes * 60, left = (int64_t)window->resets_at - now;
    if (left > length || length - left < length / 10) return false;
    double used = 100.0 - window->remaining_percent;
    if (used <= 0) return true;
    double lasts = window->remaining_percent / (used / (double)(length - left));
    if ((double)now + lasts < (double)window->resets_at) *runs_out = now + (int64_t)lasts;
    return true;
}

/* A 270-degree gauge, open at the bottom and filled clockwise from the lower left. */
#define GAUGE_START 135
#define GAUGE_SWEEP 270

static lv_obj_t *usage_gauge(lv_obj_t *parent)
{
    lv_obj_t *arc = lv_arc_create(parent);
    lv_obj_remove_style_all(arc);
    lv_arc_set_bg_angles(arc, GAUGE_START, (GAUGE_START + GAUGE_SWEEP) % 360);
    lv_arc_set_range(arc, 0, 1000);
    lv_obj_set_style_arc_color(arc, kit_color(C_RULE), LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(arc, !buddy_theme.square, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(arc, !buddy_theme.square, LV_PART_INDICATOR);
    lv_obj_clear_flag(arc, LV_OBJ_FLAG_CLICKABLE);
    return arc;
}

/* Lays out one usage card: gauge on the left, name, countdown, reset time and pace beside it. */
static void agent_card_layout(agent_view_t *view, unsigned i, int width, int height, int gauge,
                              const lv_font_t *percent_font, const lv_font_t *name_font,
                              const lv_font_t *countdown_font, const lv_font_t *small_font)
{
    lv_obj_set_size(view->cards[i], width, height);
    int pad = (height - gauge) / 2, arc = gauge / buddy_theme.gauge_div;
    lv_obj_set_pos(view->gauges[i], pad, pad);
    lv_obj_set_size(view->gauges[i], gauge, gauge);
    lv_obj_set_style_arc_width(view->gauges[i], arc, LV_PART_MAIN);
    lv_obj_set_style_arc_width(view->gauges[i], arc, LV_PART_INDICATOR);
    lv_obj_set_style_text_font(view->remaining[i], percent_font, 0);
    lv_obj_set_style_text_font(view->remaining_captions[i], &buddy_language_font_14, 0);
    /* Smaller gauges have no room for the caption inside the ring; the card says "limit". */
    bool caption = gauge >= 100;
    kit_visible(view->remaining_captions[i], caption);
    lv_obj_align(view->remaining[i], LV_ALIGN_CENTER, 0, caption ? -lv_font_get_line_height(&buddy_language_font_14) / 2 : 0);
    lv_obj_align(view->remaining_captions[i], LV_ALIGN_CENTER, 0, lv_font_get_line_height(percent_font) / 2);
    view->gauge_size = gauge;
    lv_obj_t *lines[] = { view->window_names[i], view->countdowns[i], view->resets[i], view->paces[i] };
    const lv_font_t *fonts[] = { name_font, countdown_font, small_font, small_font };
    int text_x = pad + gauge + 18, total = -4;
    for (unsigned k = 0; k < 4; ++k) total += lv_font_get_line_height(fonts[k]) + 4;
    int y = (height - total) / 2;
    for (unsigned k = 0; k < 4; ++k) {
        int line = lv_font_get_line_height(fonts[k]);
        lv_obj_set_pos(lines[k], text_x, y);
        lv_obj_set_size(lines[k], width - text_x - 14, line);
        lv_obj_set_style_text_font(lines[k], fonts[k], 0);
        y += line + 4;
    }
}

/* Task rows: status dot, title, "project · age" and a state chip, either beside
 * the title or, on the narrowest screens, at the end of the detail line. */
static void agent_task_layout(agent_view_t *view, int width, int height, int step,
                              const lv_font_t *title_font, const lv_font_t *detail_font, bool chip_on_details)
{
    int title_h = lv_font_get_line_height(title_font), detail_h = lv_font_get_line_height(detail_font);
    int chip_h = lv_font_get_line_height(&buddy_language_font_14) + 6, y = (height - title_h - 4 - detail_h) / 2;
    view->chip_on_details = chip_on_details;
    for (unsigned i = 0; i < 3; ++i) {
        lv_obj_set_pos(view->task_rows[i], 0, (int)i * step);
        lv_obj_set_size(view->task_rows[i], width, height);
        lv_obj_set_pos(view->task_dots[i], 16, y + (title_h - 10) / 2);
        lv_obj_set_pos(view->task_titles[i], 36, y);
        lv_obj_set_size(view->task_titles[i], width - 52 - (chip_on_details ? 0 : 150), title_h);
        lv_obj_set_style_text_font(view->task_titles[i], title_font, 0);
        lv_obj_set_pos(view->task_details[i], 36, y + title_h + 4);
        lv_obj_set_size(view->task_details[i], width - 52 - (chip_on_details ? 130 : 0), detail_h);
        lv_obj_set_style_text_font(view->task_details[i], detail_font, 0);
        int chip_line = chip_on_details ? y + title_h + 4 : y, chip_line_h = chip_on_details ? detail_h : title_h;
        lv_obj_align(view->task_states[i], LV_ALIGN_TOP_RIGHT, -14, chip_line + (chip_line_h - chip_h) / 2);
    }
}

static void refresh_agent_tasks(agent_view_t *view)
{
    const buddy_codex_activity_t *activity = &view->data->activity;
    bool available = agent_tasks_available(view->data), stale = agent_tasks_stale(view->data);
    unsigned count = available ? activity->item_count : 0;
    if (count > 3) count = 3;
    char buffer[160], age[40];
    for (unsigned i = 0; i < 3; ++i) {
        view->working[i] = false;
        kit_visible(view->task_rows[i], i < count);
        if (i >= count) continue;
        const buddy_codex_task_t *task = &activity->items[i];
        kit_set_label(view->task_titles[i], task->title[0] ? task->title : BT(BT_UNTITLED_TASK));
        bool recent_working = strcmp(task->state, "working") == 0 &&
            (uint64_t)task->age_s + lv_tick_elaps(buddy_ui_env()->last_stats_tick) / 1000U <= 120U;
        bool attention = strcmp(task->state, "waiting") == 0 || strcmp(task->state, "interrupted") == 0;
        const char *state = recent_working ? (stale ? BT(BT_WAS_WORKING) : BT(BT_RECENTLY_WORKING)) :
            strcmp(task->state, "waiting") == 0 ? BT(BT_WAITING_FOR_YOU) :
            strcmp(task->state, "completed") == 0 ? BT(BT_COMPLETED) :
            strcmp(task->state, "interrupted") == 0 ? BT(BT_INTERRUPTED) :
            strcmp(task->state, "recent") == 0 ? BT(BT_RECENT) : BT(BT_UNKNOWN);
        /* Working takes the product accent, anything that needs you is amber, the rest stays quiet. */
        uint32_t tone = recent_working && !stale ? view->copy->accent : attention && !stale ? C_WARNING : C_MUTED;
        view->working[i] = recent_working && !stale;
        kit_set_label(view->task_states[i], state);
        /* The text beside the chip gets whatever width the chip leaves free; a chip on its own line
         * leaves both lines whole. */
        lv_coord_t chip = lv_txt_get_width(state, (uint32_t)strlen(state), &buddy_language_font_14, 0, LV_TEXT_FLAG_NONE) + 20;
        lv_obj_t *beside = view->chip_on_details ? view->task_details[i] : view->task_titles[i];
        if (!view->chip_below) lv_obj_set_width(beside, lv_obj_get_width(view->task_rows[i]) - 36 - 14 - chip - 12);
        lv_obj_set_style_text_color(view->task_states[i], kit_color(tone), 0);
        lv_obj_set_style_bg_color(view->task_states[i], lv_color_mix(kit_color(tone), kit_color(BUDDY_COLOR_SURFACE), 44), 0);
        lv_obj_set_style_bg_color(view->task_dots[i], kit_color(tone), 0);
        if (!view->working[i]) lv_obj_set_style_bg_opa(view->task_dots[i], LV_OPA_COVER, 0);
        if (strcmp(task->state, "unknown") == 0 && task->age_s >= 31536000U) snprintf(age, sizeof(age), BT(BT_ACTIVITY_TIME_UNKNOWN));
        else activity_age_text(age, sizeof(age), task->age_s);
        snprintf(buffer, sizeof(buffer), "%s \xC2\xB7 %s", task->project[0] ? task->project : BT(BT_NO_PROJECT_RECORDED), age);
        kit_set_label(view->task_details[i], buffer);
    }
    kit_visible(view->tasks_empty_title, !count);
    kit_visible(view->tasks_empty_body, !count);
    if (!count) {
        const char *title = available ? BT(BT_NO_RECENT_TASKS_RECORDED) : BT(BT_WAITING_FOR_TASK_ACTIVITY);
        const char *body = available ? BT(BT_THIS_LOCAL_SNAPSHOT_CONTAINS_NO_RECENT_TASK_ENTRIES) :
            BT(BT_RECENT_TASK_RECORDS_WILL_APPEAR_WHEN_THE_PC_CAN);
        if (!available && !buddy_ui_pc_fresh()) {
            title = BT(BT_WAITING_FOR_YOUR_PC);
            body = BT(BT_KEEP_CLAWPAL_RUNNING_IN_YOUR_PC_S_TRAY_RECORDED);
        } else if (!available && (strcmp(activity->status, "closed") == 0 || !view->data->running)) {
            title = BT(view->copy->open_on_pc);
            body = BT(BT_BUDDY_WILL_SHOW_RECENT_LOCAL_TASK_RECORDS_WHEN_THEY);
        } else if (!available && (strcmp(activity->status, "error") == 0 || strcmp(activity->status, "unavailable") == 0)) {
            title = BT(BT_TASK_ACTIVITY_UNAVAILABLE);
            body = BT(BT_THE_PC_COULD_NOT_READ_LOCAL_TASK_RECORDS_BUDDY);
        }
        kit_set_label(view->tasks_empty_title, title);
        kit_set_label(view->tasks_empty_body, body);
    }
    if (!view->tasks_selected) return;
    if (!available) snprintf(buffer, sizeof(buffer), BT(BT_RECORDED_ACTIVITY));
    else if (stale) snprintf(buffer, sizeof(buffer), BT(BT_CACHED_LU_RECORDED_TASKS), (unsigned long)activity->total_count);
    else snprintf(buffer, sizeof(buffer), BT(BT_LU_RECENTLY_WORKING_LU_RECORDED),
        (unsigned long)activity->working_count, (unsigned long)activity->total_count);
    kit_set_label(view->plan, buffer);
    const char *status = !available ? BT(BT_ACTIVITY_UNAVAILABLE) : stale ? BT(BT_CACHED_ACTIVITY) :
        strcmp(activity->status, "partial") == 0 ? BT(BT_PARTIAL_SNAPSHOT) : BT(BT_LOCAL_SNAPSHOT);
    kit_set_label(view->status, status);
    lv_obj_set_style_text_color(view->status, kit_color(stale || !available ? C_WARNING : C_MUTED), 0);
    if (available) {
        activity_age_text(age, sizeof(age), activity->age_s);
        snprintf(buffer, sizeof(buffer), BT(BT_S_S_RECENT_LOCAL_RECORDS_ONLY), stale ? BT(BT_CACHED_SNAPSHOT) : BT(BT_SNAPSHOT), age);
    } else snprintf(buffer, sizeof(buffer), BT(BT_NO_LOCAL_TASK_SNAPSHOT_AVAILABLE));
    kit_set_label(view->age, buffer);
}

/* The marker sits on the gauge where usage would be if spread evenly over the window. */
static void place_time_mark(agent_view_t *view, unsigned i, const buddy_codex_window_t *window, int64_t now)
{
    int64_t length = (int64_t)window->window_minutes * 60, left = (int64_t)window->resets_at - now;
    bool known = now && window->resets_at && length > 0 && left > 0 && left <= length;
    kit_visible(view->time_marks[i], known);
    if (!known) return;
    int size = view->gauge_size, radius = size / 2 - size / 20;
    int16_t angle = (int16_t)(GAUGE_START + GAUGE_SWEEP * left / length);
    lv_obj_set_pos(view->time_marks[i], size / 2 + radius * lv_trigo_cos(angle) / LV_TRIGO_SIN_MAX - 6,
                   size / 2 + radius * lv_trigo_sin(angle) / LV_TRIGO_SIN_MAX - 6);
}

static void refresh_agent(agent_view_t *view)
{
    if (!view->page) return;
    const buddy_codex_t *data = view->data;
    const agent_copy_t *copy = view->copy;
    bool available = agent_has_windows(data), stale = agent_stale(data);
    if (!view->tab_initialized && !view->tab_manual && agent_tasks_available(data)) {
        view->tasks_selected = data->activity.item_count > 0 && data->activity.working_count > 0 && !agent_tasks_stale(data);
        view->tab_initialized = true;
    }
    kit_set_label(view->status, agent_status_text(data, copy));
    lv_obj_set_style_text_color(view->status, kit_color(stale || !available ? C_WARNING : copy->accent), 0);
    char buffer[160], when[96];
    if (data->plan[0]) snprintf(buffer, sizeof(buffer), BT(BT_S_PLAN), data->plan);
    else snprintf(buffer, sizeof(buffer), BT(BT_ACCOUNT_USAGE));
    kit_set_label(view->plan, buffer);
    const buddy_codex_window_t *windows[2];
    unsigned count = 0;
    if (available && usage_window_available(&data->primary)) windows[count++] = &data->primary;
    if (available && usage_window_available(&data->secondary)) windows[count++] = &data->secondary;
    int64_t now = kit_wall_clock();
    for (unsigned i = 0; i < 2; ++i) {
        kit_visible(view->cards[i], i < count);
        if (i >= count) continue;
        const buddy_codex_window_t *window = windows[i];
        lv_obj_set_y(view->cards[i], count == 1 ? view->card_single_top : view->card_top + (int)i * view->card_step);
        usage_window_name(buffer, sizeof(buffer), window->window_minutes);
        kit_set_label(view->window_names[i], buffer);
        snprintf(buffer, sizeof(buffer), window->remaining_percent < 10.f ? "%.1f%%" : "%.0f%%", window->remaining_percent);
        kit_set_label(view->remaining[i], buffer);
        uint32_t level = stale ? C_MUTED : window->remaining_percent < 20.f ? C_WARNING : copy->accent;
        lv_obj_set_style_text_color(view->remaining[i], kit_color(stale ? C_MUTED : C_TEXT), 0);
        lv_obj_set_style_arc_color(view->gauges[i], kit_color(level), LV_PART_INDICATOR);
        lv_arc_set_value(view->gauges[i], (int16_t)lroundf(window->remaining_percent * 10.f));
        place_time_mark(view, i, window, now);
        if (window->resets_at && now && (int64_t)window->resets_at > now) {
            duration_text(when, sizeof(when), (int64_t)window->resets_at - now);
            snprintf(buffer, sizeof(buffer), BT(BT_RESETS_IN_S), when);
            kit_set_label(view->countdowns[i], buffer);
            reset_stamp(buffer, sizeof(buffer), window->resets_at);
            kit_set_label(view->resets[i], buffer);
        } else {
            if (window->resets_at) {
                reset_stamp(when, sizeof(when), window->resets_at);
                snprintf(buffer, sizeof(buffer), BT(BT_RESETS_VALUE), when);
            } else if (window->reset_text[0]) snprintf(buffer, sizeof(buffer), BT(BT_RESETS_VALUE), window->reset_text);
            else snprintf(buffer, sizeof(buffer), BT(BT_RESET_TIME_UNAVAILABLE));
            kit_set_label(view->countdowns[i], buffer);
            kit_set_label(view->resets[i], "");
        }
        int64_t runs_out;
        bool pace = !stale && usage_pace(window, now, &runs_out);
        if (window->remaining_percent <= 0.f) {
            kit_set_label(view->paces[i], BT(BT_LIMIT_REACHED));
            lv_obj_set_style_text_color(view->paces[i], kit_color(C_WARNING), 0);
        } else if (pace && runs_out) {
            time_t timestamp = (time_t)runs_out;
            struct tm local;
            localtime_r(&timestamp, &local);
            kit_hour_text(when, sizeof(when), &local);
            snprintf(buffer, sizeof(buffer), BT(BT_RUNS_OUT_AROUND_S), when);
            kit_set_label(view->paces[i], buffer);
            lv_obj_set_style_text_color(view->paces[i], kit_color(C_WARNING), 0);
        } else {
            kit_set_label(view->paces[i], pace ? BT(BT_LASTS_UNTIL_RESET) : "");
            lv_obj_set_style_text_color(view->paces[i], kit_color(copy->accent), 0);
        }
    }
    kit_visible(view->empty_title, !available);
    kit_visible(view->empty_body, !available);
    if (available) {
        uint64_t age = (uint64_t)data->age_s + lv_tick_elaps(buddy_ui_env()->last_stats_tick) / 1000U;
        const char *label = stale ? BT(BT_CACHED_UPDATED) : BT(BT_UPDATED);
        if (age < 60) snprintf(buffer, sizeof(buffer), BT(BT_S_LU_S_AGO), label, (unsigned long)age);
        else if (age < 3600) snprintf(buffer, sizeof(buffer), BT(BT_S_LU_MIN_AGO), label, (unsigned long)(age / 60));
        else if (age < 86400) snprintf(buffer, sizeof(buffer), BT(BT_S_LU_H_AGO), label, (unsigned long)(age / 3600));
        else snprintf(buffer, sizeof(buffer), BT(BT_S_LU_D_AGO), label, (unsigned long)(age / 86400));
        kit_set_label(view->age, buffer);
    } else {
        kit_set_label(view->empty_title, agent_status_text(data, copy));
        const char *body = BT(copy->open_body);
        if (!buddy_ui_pc_fresh()) body = BT(BT_KEEP_CLAWPAL_RUNNING_IN_YOUR_PC_S_TRAY_LIMITS);
        else if (strcmp(data->status, "sign_in") == 0 || strcmp(data->status, "signed_out") == 0 ||
                 strcmp(data->status, "unauthorized") == 0) body = BT(copy->sign_in_body);
        else if (strcmp(data->status, "runtime_missing") == 0) body = BT(copy->update_body);
        else if (strcmp(data->status, "no_limits") == 0) body = BT(copy->no_limits_body);
        else if (strcmp(data->status, "error") == 0 || strcmp(data->status, "failed") == 0)
            body = BT(BT_THE_PC_COULD_NOT_REFRESH_YOUR_ACCOUNT_LIMITS_BUDDY);
        else if (strcmp(data->status, "unavailable") == 0 && data->running)
            body = BT(BT_YOUR_ACCOUNT_LIMITS_ARE_NOT_AVAILABLE_YET_BUDDY_WILL);
        else if (data->running) body = BT(copy->reading_body);
        kit_set_label(view->empty_body, body);
        kit_set_label(view->age, BT(BT_NO_ACCOUNT_LIMITS_AVAILABLE));
    }
    refresh_agent_tasks(view);
    kit_visible(view->usage_body, !view->tasks_selected);
    kit_visible(view->tasks_body, view->tasks_selected);
    for (unsigned i = 0; i < 2; ++i) {
        bool selected = (i == 1) == view->tasks_selected;
        lv_obj_set_style_bg_opa(view->tabs[i], selected ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        /* On a cased look the chosen tab is a solid block of the product's colour with dark ink. */
        lv_obj_set_style_text_color(view->tab_labels[i], kit_color(selected ? (buddy_theme.cased ? BUDDY_COLOR_FRAME_INK : copy->accent) : C_MUTED), 0);
    }
    buddy_ui_refresh_status();
}

static void refresh_codex(void) { refresh_agent(&ag.codex); }

static void refresh_claude(void) { refresh_agent(&ag.claude); }

static void agent_tab_clicked(lv_event_t *event)
{
    agent_view_t *view = lv_event_get_user_data(event);
    bool tasks = (uintptr_t)lv_obj_get_user_data(lv_event_get_current_target(event)) == 1;
    view->tab_manual = true;
    view->tab_initialized = true;
    if (tasks == view->tasks_selected) return;
    view->tasks_selected = tasks;
    refresh_agent(view);
    buddy_ui_refresh_footer();
    buddy_ui_motion_enter(tasks ? view->tasks_body : view->usage_body, 6, 180, 0);
}

static void create_agent_page(agent_view_t *view, const buddy_codex_t *data, const agent_copy_t *copy)
{
    view->data = data;
    view->copy = copy;
    view->page = kit_box(ag.screen, 0, 0, 800, 440);
    view->logo = lv_img_create(view->page);
    lv_img_set_src(view->logo, copy->logo);
    lv_img_set_zoom(view->logo, 192);
    lv_obj_set_pos(view->logo, 21, 14);
    lv_obj_clear_flag(view->logo, LV_OBJ_FLAG_CLICKABLE);
    view->heading = kit_text(view->page, BT(copy->title), 84, 18, 420, &buddy_language_font_24, C_TEXT);
    view->plan = kit_text(view->page, BT(BT_ACCOUNT_USAGE), 84, 52, 420, &buddy_language_font_16, C_MUTED);
    /* Segmented Usage / Tasks switch. */
    view->tab_track = kit_surface_card(view->page, LV_RADIUS_CIRCLE);
    lv_obj_set_pos(view->tab_track, 532, 20);
    lv_obj_set_size(view->tab_track, 240, 46);
    for (unsigned i = 0; i < 2; ++i) {
        view->tabs[i] = kit_box(view->tab_track, 4 + (int)i * 116, 4, 116, 38);
        lv_obj_add_flag(view->tabs[i], LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_radius(view->tabs[i], buddy_theme_round(LV_RADIUS_CIRCLE), 0);
        lv_obj_set_style_bg_color(view->tabs[i], kit_color(buddy_theme.cased ? copy->accent : C_RULE), 0);
        lv_obj_set_style_bg_color(view->tabs[i], kit_color(C_PRESSED), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(view->tabs[i], LV_OPA_COVER, LV_STATE_PRESSED);
        view->tab_labels[i] = kit_text(view->tabs[i], i ? BT(BT_TASKS) : BT(BT_USAGE), 0, 0, 108, &buddy_language_font_16, C_MUTED);
        lv_obj_set_style_text_align(view->tab_labels[i], LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(view->tab_labels[i], LV_ALIGN_CENTER, 0, 0);
        lv_obj_set_user_data(view->tabs[i], (void *)(uintptr_t)i);
        lv_obj_add_event_cb(view->tabs[i], agent_tab_clicked, LV_EVENT_CLICKED, view);
    }
    kit_rule(view->page, 28, 84, 744, 1);

    /* The crab, the account status and its freshness share the right column. */
    view->mascot = lv_img_create(view->page);
    lv_obj_set_pos(view->mascot, 636, 116);
    lv_img_set_antialias(view->mascot, false);
    lv_obj_clear_flag(view->mascot, LV_OBJ_FLAG_CLICKABLE);
    view->status = kit_text(view->page, BT(BT_WAITING_FOR_PC), 600, 228, 172, &buddy_language_font_16, C_WARNING);
    lv_label_set_long_mode(view->status, LV_LABEL_LONG_WRAP);
    lv_obj_set_height(view->status, 48);
    lv_obj_set_style_text_align(view->status, LV_TEXT_ALIGN_CENTER, 0);
    view->age = kit_text(view->page, BT(BT_NO_ACCOUNT_LIMITS_AVAILABLE), 600, 280, 172, &buddy_language_font_14, C_MUTED);
    lv_label_set_long_mode(view->age, LV_LABEL_LONG_WRAP);
    lv_obj_set_height(view->age, 64);
    lv_obj_set_style_text_align(view->age, LV_TEXT_ALIGN_CENTER, 0);

    view->usage_body = kit_box(view->page, 28, 100, 548, 300);
    for (unsigned i = 0; i < 2; ++i) {
        view->cards[i] = kit_surface_card(view->usage_body, 16);
        view->gauges[i] = usage_gauge(view->cards[i]);
        view->remaining[i] = lv_label_create(view->gauges[i]);
        lv_label_set_text(view->remaining[i], "--");
        lv_obj_set_style_text_color(view->remaining[i], kit_color(C_TEXT), 0);
        view->remaining_captions[i] = lv_label_create(view->gauges[i]);
        lv_label_set_text(view->remaining_captions[i], BT(BT_GAUGE_LEFT));
        lv_obj_set_style_text_color(view->remaining_captions[i], kit_color(C_MUTED), 0);
        view->time_marks[i] = kit_box(view->gauges[i], 0, 0, 12, 12);
        lv_obj_set_style_radius(view->time_marks[i], buddy_theme_round(LV_RADIUS_CIRCLE), 0);
        lv_obj_set_style_bg_color(view->time_marks[i], kit_color(C_TEXT), 0);
        lv_obj_set_style_bg_opa(view->time_marks[i], LV_OPA_COVER, 0);
        lv_obj_set_style_border_color(view->time_marks[i], kit_color(BUDDY_COLOR_SURFACE), 0);
        lv_obj_set_style_border_width(view->time_marks[i], 3, 0);
        view->window_names[i] = kit_text(view->cards[i], BT(BT_USAGE_LIMIT), 0, 0, 100, &buddy_language_font_16, C_MUTED);
        view->countdowns[i] = kit_text(view->cards[i], "", 0, 0, 100, &buddy_language_font_24, C_TEXT);
        view->resets[i] = kit_text(view->cards[i], "", 0, 0, 100, &buddy_language_font_16, C_MUTED);
        view->paces[i] = kit_text(view->cards[i], "", 0, 0, 100, &buddy_language_font_16, copy->accent);
        agent_card_layout(view, i, 548, 140, 116, &buddy_language_font_32, &buddy_language_font_16,
                          &buddy_language_font_24, &buddy_language_font_16);
    }
    view->card_top = 0;
    view->card_step = 152;
    view->card_single_top = 76;
    view->empty_title = kit_text(view->usage_body, BT(BT_WAITING_FOR_PC), 0, 40, 548, &buddy_language_font_32, C_TEXT);
    lv_obj_set_height(view->empty_title, 84);
    view->empty_body = kit_text(view->usage_body, "", 0, 140, 548, &buddy_language_font_20, C_MUTED);
    lv_obj_set_height(view->empty_body, 120);
    lv_label_set_long_mode(view->empty_body, LV_LABEL_LONG_WRAP);

    view->tasks_body = kit_box(view->page, 28, 100, 548, 300);
    for (unsigned i = 0; i < 3; ++i) {
        view->task_rows[i] = kit_surface_card(view->tasks_body, 14);
        view->task_dots[i] = kit_box(view->task_rows[i], 0, 0, 10, 10);
        lv_obj_set_style_radius(view->task_dots[i], buddy_theme_round(LV_RADIUS_CIRCLE), 0);
        lv_obj_set_style_bg_opa(view->task_dots[i], LV_OPA_COVER, 0);
        view->task_titles[i] = kit_text(view->task_rows[i], "", 0, 0, 100, &buddy_language_font_20, C_TEXT);
        view->task_details[i] = kit_text(view->task_rows[i], "", 0, 0, 100, &buddy_language_font_16, C_MUTED);
        view->task_states[i] = lv_label_create(view->task_rows[i]);
        lv_obj_set_style_text_font(view->task_states[i], &buddy_language_font_14, 0);
        lv_obj_set_style_bg_opa(view->task_states[i], LV_OPA_COVER, 0);
        lv_obj_set_style_radius(view->task_states[i], buddy_theme_round(LV_RADIUS_CIRCLE), 0);
        lv_obj_set_style_pad_hor(view->task_states[i], 10, 0);
        lv_obj_set_style_pad_ver(view->task_states[i], 3, 0);
        lv_label_set_text(view->task_states[i], "");
    }
    agent_task_layout(view, 548, 90, 102, &buddy_language_font_20, &buddy_language_font_16, false);
    view->tasks_empty_title = kit_text(view->tasks_body, BT(BT_WAITING_FOR_TASK_ACTIVITY), 0, 40, 548, &buddy_language_font_32, C_TEXT);
    lv_obj_set_height(view->tasks_empty_title, 84);
    view->tasks_empty_body = kit_text(view->tasks_body, "", 0, 140, 548, &buddy_language_font_20, C_MUTED);
    lv_label_set_long_mode(view->tasks_empty_body, LV_LABEL_LONG_WRAP);
    lv_obj_set_height(view->tasks_empty_body, 120);
    refresh_agent(view);
}

static void create_codex_page(void) { create_agent_page(&ag.codex, &buddy_ui_env()->stats->codex, &codex_copy); }

static void create_claude_page(void) { create_agent_page(&ag.claude, &buddy_ui_env()->stats->claude, &claude_copy); }

/* The first task in the order shown on the agent pages that waits for an answer. */
static const buddy_codex_task_t *waiting_task(const buddy_codex_t *agent)
{
    for (uint32_t i = 0; i < agent->activity.item_count && i < 3; ++i)
        if (strcmp(agent->activity.items[i].state, "waiting") == 0) return &agent->activity.items[i];
    return NULL;
}

static void ago_text(char *buffer, size_t size, uint32_t seconds)
{
    if (seconds < 60) snprintf(buffer, size, BT(BT_LU_S_AGO), (unsigned long)seconds);
    else if (seconds < 3600) snprintf(buffer, size, BT(BT_LU_MIN_AGO), (unsigned long)(seconds / 60));
    else snprintf(buffer, size, BT(BT_LU_H_AGO), (unsigned long)(seconds / 3600));
}

static void close_alert(void)
{
    /* Stays dismissed until that task stops waiting, so it can alert again next time. */
    snprintf(ag.alert_dismissed, sizeof(ag.alert_dismissed), "%s", ag.alert_key);
    ag.alert_key[0] = 0;
    kit_visible(ag.alert.page, false);
    buddy_ui_alert_hidden(ag.alert.page);
}

static void alert_clicked(lv_event_t *event)
{
    bool focus = lv_event_get_user_data(event) != NULL;
    buddy_app_t app = ag.alert_app;
    close_alert();
    /* The PC brings that window forward; a refused request simply leaves it where it is. */
    if (focus && buddy_ui_env()->send) buddy_ui_env()->send("focus", (uint32_t)app);
}

/* Shows the alert over any app while a task waits; the first tap is the user's choice. */
static void refresh_alert(void)
{
    const buddy_codex_t *agents[] = { &buddy_ui_env()->stats->claude, &buddy_ui_env()->stats->codex };
    const buddy_app_t apps[] = { BUDDY_APP_CLAUDE, BUDDY_APP_CODEX };
    const buddy_codex_task_t *task = NULL;
    buddy_app_t app = BUDDY_APP_CLAUDE;
    for (unsigned i = 0; !task && i < 2; ++i)
        if (buddy_ui_pc_fresh() && (task = waiting_task(agents[i])) != NULL) app = apps[i];
    char key[sizeof(ag.alert_key)] = "";
    if (task) snprintf(key, sizeof(key), "%d|%.63s|%.31s", (int)app, task->title, task->project);
    if (!task || strcmp(key, ag.alert_dismissed) != 0) ag.alert_dismissed[0] = 0;
    bool show = task && !ag.alert_dismissed[0] && buddy_ui_env()->connection != BUDDY_PROVISIONING;
    if (!show) {
        if (ag.alert_key[0]) { ag.alert_key[0] = 0; kit_visible(ag.alert.page, false); buddy_ui_alert_hidden(ag.alert.page); }
        return;
    }
    char asked[40];
    ago_text(asked, sizeof(asked), task->age_s);
    if (strcmp(key, ag.alert_key) == 0) {
        kit_set_label(ag.alert.values[ag.alert.rows - 1], asked);
        return;
    }
    if (!ag.alert.page) kit_prompt_create(&ag.alert, ag.screen, alert_clicked);
    snprintf(ag.alert_key, sizeof(ag.alert_key), "%s", key);
    ag.alert_app = app;
    const agent_copy_t *copy = app == BUDDY_APP_CLAUDE ? &claude_copy : &codex_copy;
    lv_img_set_src(ag.alert.logo, copy->logo);
    kit_visible(ag.alert.logo, true);
    lv_label_set_text(ag.alert.eyebrow, BT(app == BUDDY_APP_CLAUDE ? BT_CLAUDE_CODE_NEEDS_YOU : BT_CODEX_NEEDS_YOU));
    lv_obj_set_style_text_color(ag.alert.eyebrow, kit_color(copy->accent), 0);
    lv_label_set_text(ag.alert.title, task->title[0] ? task->title : BT(BT_IT_IS_WAITING_FOR_YOUR_PERMISSION_OR_ANSWER));
    lv_label_set_text(ag.alert.body, task->title[0] ? BT(BT_IT_IS_WAITING_FOR_YOUR_PERMISSION_OR_ANSWER) : "");
    ag.alert.rows = 0;
    kit_prompt_row(&ag.alert, BT(BT_PROJECT_LABEL), task->project);
    kit_prompt_row(&ag.alert, BT(BT_ASKED_LABEL), asked);
    lv_label_set_text(ag.alert.secondary_label, BT(BT_NOT_NOW));
    lv_label_set_text(ag.alert.primary_label, BT(BT_SHOW_ON_PC));
    kit_prompt_primary(ag.alert.primary, ag.alert.primary_label, copy->accent);
    buddy_alert_scene_set(ag.alert.scene, BUDDY_ALERT_SCENE_ASK, copy->accent, NULL);
    kit_prompt_layout(&ag.alert, false);
    kit_visible(ag.alert.page, true);
    buddy_ui_alert_shown(ag.alert.page, ALERT_URGENCY, BUDDY_MASCOT_THINKING);
}

#if BOARD_DISPLAY_WIDTH < 800
/* Name and the Usage / Tasks switch share the top row; below it each usage card, or two task
 * rows, fill the screen. A swipe brings the second card with the account status under it. */
static void tiny_agent(agent_view_t *view){
    int w=BOARD_DISPLAY_WIDTH,W=w-24,tab=(138-8)/2,top=46,card=140,step=152;
    // Task rows: title, then project and age, then the state chip on its own line.
    int title_h=lv_font_get_line_height(&buddy_language_font_16),detail_h=lv_font_get_line_height(&buddy_language_font_14);
    int details_y=4+title_h,chip_y=details_y+detail_h+1,row=chip_y+detail_h+6+3,row_step=row+2;
    kit_small_text(view->heading,12,9,w-170,26,&buddy_language_font_20);kit_visible(view->plan,false);kit_visible(view->mascot,false);
    kit_place(view->tab_track,w-150,6,138,32);
    for(int i=0;i<2;++i){kit_place(view->tabs[i],4+i*tab,3,tab,26);lv_obj_set_width(view->tab_labels[i],tab-6);
        lv_obj_set_style_text_font(view->tab_labels[i],&buddy_language_font_14,0);lv_obj_align(view->tab_labels[i],LV_ALIGN_CENTER,0,0);}
    kit_place(view->usage_body,12,top,W,step+card);kit_place(view->tasks_body,12,top,W,2*row_step+row);
    // The gauge moves to the card's edge so the countdown keeps its whole line.
    for(int i=0;i<2;++i){agent_card_layout(view,i,W,card,88,&buddy_language_font_24,&buddy_language_font_14,&buddy_language_font_16,&buddy_language_font_14);
        lv_obj_set_x(view->gauges[i],16);
        lv_obj_t *lines[]={view->window_names[i],view->countdowns[i],view->resets[i],view->paces[i]};
        for(int k=0;k<4;++k){lv_obj_set_x(lines[k],118);lv_obj_set_width(lines[k],W-118-12);}}
    view->card_top=0;view->card_step=step;view->card_single_top=0;
    agent_task_layout(view,W,row,row_step,&buddy_language_font_16,&buddy_language_font_14,true);view->chip_below=true;
    for(int i=0;i<3;++i){
        lv_obj_set_pos(view->task_titles[i],36,4);lv_obj_set_width(view->task_titles[i],W-52);
        lv_obj_set_pos(view->task_dots[i],16,4+(title_h-10)/2);
        lv_obj_set_pos(view->task_details[i],36,details_y);lv_obj_set_width(view->task_details[i],W-52);
        lv_obj_align(view->task_states[i],LV_ALIGN_TOP_LEFT,36,chip_y);
    }
    lv_obj_t *titles[]={view->empty_title,view->tasks_empty_title},*bodies[]={view->empty_body,view->tasks_empty_body};
    for(int i=0;i<2;++i){kit_small_text(titles[i],0,8,W,30,&buddy_language_font_20);kit_small_text(bodies[i],0,42,W,96,&buddy_language_font_14);}
    int below=top+step+card+8;
    lv_obj_t *notes[]={view->status,view->age};
    for(int i=0;i<2;++i){kit_small_text(notes[i],12,below+i*20,W,20,&buddy_language_font_14);lv_obj_set_style_text_align(notes[i],LV_TEXT_ALIGN_LEFT,0);lv_label_set_long_mode(notes[i],LV_LABEL_LONG_DOT);}
    lv_obj_t *stops[]={kit_view_start(view->page,0),kit_view_start(view->page,top+step-8)};kit_snap_views(view->page,stops,2);
}

static void compact_agent(agent_view_t *view){
    int w=BOARD_DISPLAY_WIDTH;
    kit_fit_labels(view->page,w);kit_visible(view->logo,false);
    if(BOARD_DISPLAY_HEIGHT<400){tiny_agent(view);return;}
    kit_small_text(view->heading,12,8,w-120,28,&buddy_language_font_20);kit_small_text(view->plan,12,36,w-120,22,&buddy_language_font_14);
    lv_obj_set_pos(view->mascot,w-106,-15);
    kit_place(view->tab_track,12,64,w-24,44);
    for(int i=0;i<2;++i){kit_place(view->tabs[i],4+i*((w-32)/2),4,(w-32)/2,36);lv_obj_set_width(view->tab_labels[i],(w-32)/2-8);lv_obj_align(view->tab_labels[i],LV_ALIGN_CENTER,0,0);}
    // Usage cards stack full width; the gauge and type scale down with the screen.
    int card=128,gauge=104,body=card*2+10;
    kit_place(view->usage_body,12,120,w-24,body);kit_place(view->tasks_body,12,120,w-24,3*88);
    for(int i=0;i<2;++i)agent_card_layout(view,i,w-24,card,gauge,&buddy_language_font_32,
        &buddy_language_font_14,&buddy_language_font_20,&buddy_language_font_14);
    view->card_top=0;view->card_step=card+10;view->card_single_top=0;
    agent_task_layout(view,w-24,80,88,&buddy_language_font_20,&buddy_language_font_14,false);
    lv_obj_t *titles[]={view->empty_title,view->tasks_empty_title},*bodies[]={view->empty_body,view->tasks_empty_body};
    for(int i=0;i<2;++i){kit_small_text(titles[i],0,8,w-24,60,&buddy_language_font_24);kit_small_text(bodies[i],0,74,w-24,170,&buddy_language_font_16);}
    int below=120+body+8;
    kit_small_text(view->status,12,below,w-24,22,&buddy_language_font_14);lv_obj_set_style_text_align(view->status,LV_TEXT_ALIGN_LEFT,0);
    kit_small_text(view->age,12,below+24,w-24,40,&buddy_language_font_14);lv_obj_set_style_text_align(view->age,LV_TEXT_ALIGN_LEFT,0);
}
#endif


static void layout(agent_view_t *view)
{
#if BOARD_DISPLAY_WIDTH < 800
    int w=BOARD_DISPLAY_WIDTH,body=BOARD_DISPLAY_HEIGHT-44;
    kit_place(view->page,0,0,w,body);kit_scrollable(view->page);kit_fit_labels(view->page,w);
    compact_agent(view);
#else
    (void)view;
#endif
}

/* Looks without a crab: on the wide screen the account's status and age take the crab's place. */
static void theme(agent_view_t *view)
{
    buddy_theme_numerals(view->remaining[0]);
    buddy_theme_numerals(view->remaining[1]);
    if (!buddy_theme_has_mascot()) {
        kit_visible(view->mascot, false);
        if (BOARD_DISPLAY_WIDTH >= 800) {
            lv_obj_set_style_text_align(view->status, LV_TEXT_ALIGN_LEFT, 0);
            lv_obj_set_style_text_align(view->age, LV_TEXT_ALIGN_LEFT, 0);
            lv_obj_set_pos(view->status, 604, 112);
            lv_obj_set_pos(view->age, 604, 164);
        }
    }
    buddy_theme_heading(view->heading);
}

static void settle(agent_view_t *view)
{
    buddy_ui_motion_cancel(view->usage_body);
    buddy_ui_motion_cancel(view->tasks_body);
}

static void show(agent_view_t *view, bool shown)
{
    kit_visible(view->page, shown);
    if (!shown) settle(view);
}

/* Tasks that are working right now breathe; the others stay still. */
static void animate(agent_view_t *view, buddy_app_t app)
{
    const buddy_app_env_t *env = buddy_ui_env();
    if (env->active_app != app || !view->page || !view->tasks_selected || env->menu_open) return;
    lv_opa_t pulse = (lv_tick_get() / 600U) % 2U ? LV_OPA_COVER : LV_OPA_40;
    for (unsigned i = 0; i < 3; ++i)
        if (view->working[i]) lv_obj_set_style_bg_opa(view->task_dots[i], pulse, 0);
}

static const char *tile_status(char *value, size_t size, const buddy_codex_t *agent, bool windows, bool working, const char *status)
{
    if (working && agent->activity.working_count)
        snprintf(value, size, BT(BT_LU_RECENTLY_WORKING), (unsigned long)agent->activity.working_count);
    else if (windows) {
        const buddy_codex_window_t *window = usage_window_available(&agent->primary) ? &agent->primary : &agent->secondary;
        snprintf(value, size, BT(BT_0F_REMAINING), window->remaining_percent);
    } else snprintf(value, size, "%s", status);
    return value;
}

/* Home's row: what is left of the first window, or whether the app runs at all. */
static const char *home_status(char *value, size_t size, const buddy_codex_t *agent, bool cached)
{
    const buddy_app_env_t *env = buddy_ui_env();
    bool connected = buddy_ui_pc_fresh() && env->have_stats;
    const buddy_codex_window_t *window = agent->primary.available ? &agent->primary : &agent->secondary;
    if (connected && agent->available && window->available && isfinite(window->remaining_percent))
        snprintf(value, size, BT(BT_0F_LEFT_S), window->remaining_percent, cached ? BT(BT_CACHED) : "");
    else snprintf(value, size, "%s", connected && agent->running ? BT(BT_LIMITS_UNAVAILABLE) : BT(BT_NOT_RUNNING));
    return value;
}

static buddy_mascot_state_t mood(const buddy_codex_t *agent)
{
    if (buddy_ui_env()->pc_away) return BUDDY_MASCOT_SLEEPING;
    if (buddy_ui_pc_fresh() && (strcmp(agent->status, "error") == 0 || strcmp(agent->status, "failed") == 0))
        return BUDDY_MASCOT_ERROR;
    return buddy_ui_pc_fresh() && agent->running ? BUDDY_MASCOT_TYPING : BUDDY_MASCOT_IDLE;
}

/* Limits saved from an earlier reading, unless the timer pill has the footer. */
static unsigned footer(agent_view_t *view, bool stale, char *buffer, size_t size, bool chip)
{
    if (!chip && !view->tasks_selected && stale) snprintf(buffer, size, "%s", BT(BT_SAVED_LIMITS_WAITING_FOR_AN_UPDATE));
    return 0;
}

buddy_agent_app_state_t buddy_agent_app_state(buddy_app_t app)
{
    const buddy_codex_t *data = app == BUDDY_APP_CLAUDE ? &buddy_ui_env()->stats->claude : &buddy_ui_env()->stats->codex;
    return (buddy_agent_app_state_t){ .available = agent_has_windows(data), .stale = agent_stale(data),
        .tasks_available = agent_tasks_available(data), .tasks_stale = agent_tasks_stale(data) };
}

bool buddy_agent_app_needs_you(void) { return ag.alert_key[0] != 0; }

/* ---- Codex ---- */
static lv_obj_t *codex_create(lv_obj_t *screen) { ag.screen = screen; create_codex_page(); return ag.codex.page; }
static void codex_layout(void) { layout(&ag.codex); }
static void codex_theme(void) { theme(&ag.codex); }
static void codex_show(bool shown) { show(&ag.codex, shown); }
static void codex_settle(void) { settle(&ag.codex); }
static void codex_update(const buddy_stats_t *stats) { (void)stats; refresh_codex(); }
/* The alert covers both apps, so it is refreshed once per frame, here. */
static void codex_update_late(void) { refresh_alert(); }
/* A PC that leaves takes its waiting task with it. */
static void codex_connection(buddy_connection_state_t state)
{
    if (state != BUDDY_PC_CONNECTED && ag.alert_key[0]) { ag.alert_key[0] = 0; kit_visible(ag.alert.page, false); buddy_ui_alert_hidden(ag.alert.page); }
}
static void codex_refresh(void) { refresh_codex(); }
static void codex_animate(void) { animate(&ag.codex, BUDDY_APP_CODEX); }
static const char *codex_status(char *buffer, size_t size, bool home)
{
    const buddy_codex_t *agent = &buddy_ui_env()->stats->codex;
    if (home) return home_status(buffer, size, agent, codex_stale());
    return tile_status(buffer, size, agent, codex_has_windows(), codex_tasks_available() && !codex_tasks_stale(), codex_status_text());
}
static bool codex_wants(void) { return buddy_ui_env()->stats->codex.running; }
static bool codex_auto(const buddy_stats_t *stats) { return stats->auto_open_codex; }
static buddy_mascot_state_t codex_mascot(void) { return mood(&buddy_ui_env()->stats->codex); }
static lv_obj_t *codex_crab(void) { return ag.codex.mascot; }
static unsigned codex_footer(char *buffer, size_t size, bool chip) { return footer(&ag.codex, codex_stale(), buffer, size, chip); }

const buddy_app_def_t buddy_codex_app = {
    .id = BUDDY_APP_CODEX, .key = "codex",
    .name = BT_CODEX, .short_name = BT_CODEX, .description = BT_YOUR_ACCOUNT_LIMITS,
    .sizes = BUDDY_APP_SIZE_ALL, .flags = BUDDY_APP_OFFLINE, .auto_rank = 1,
    .logo = &buddy_logo_codex,
    .create = codex_create, .layout = codex_layout, .theme = codex_theme, .show = codex_show, .settle = codex_settle,
    .update = codex_update, .update_late = codex_update_late, .connection = codex_connection, .second = codex_refresh,
    .refresh = codex_refresh, .animate = codex_animate,
    .status = codex_status, .wants_screen = codex_wants, .auto_open = codex_auto,
    .mascot = codex_mascot, .crab = codex_crab, .footer = codex_footer,
};

/* ---- Claude Code ---- */
static lv_obj_t *claude_create(lv_obj_t *screen) { ag.screen = screen; create_claude_page(); return ag.claude.page; }
static void claude_layout(void) { layout(&ag.claude); }
static void claude_theme(void) { theme(&ag.claude); }
static void claude_show(bool shown) { show(&ag.claude, shown); }
static void claude_settle(void) { settle(&ag.claude); }
static void claude_update(const buddy_stats_t *stats) { (void)stats; refresh_claude(); }
static void claude_refresh(void) { refresh_claude(); }
static void claude_animate(void) { animate(&ag.claude, BUDDY_APP_CLAUDE); }
static const char *claude_status(char *buffer, size_t size, bool home)
{
    const buddy_codex_t *agent = &buddy_ui_env()->stats->claude;
    if (home) return home_status(buffer, size, agent, agent->stale);
    return tile_status(buffer, size, agent, claude_has_windows(), claude_tasks_available() && !claude_tasks_stale(), claude_status_text());
}
static bool claude_wants(void) { return buddy_ui_env()->stats->claude.running; }
static bool claude_auto(const buddy_stats_t *stats) { return stats->auto_open_claude; }
static buddy_mascot_state_t claude_mascot(void) { return mood(&buddy_ui_env()->stats->claude); }
static lv_obj_t *claude_crab(void) { return ag.claude.mascot; }
static unsigned claude_footer(char *buffer, size_t size, bool chip) { return footer(&ag.claude, claude_stale(), buffer, size, chip); }

const buddy_app_def_t buddy_claude_app = {
    .id = BUDDY_APP_CLAUDE, .key = "claude",
    .name = BT_CLAUDE, .short_name = BT_CLAUDE_SHORT, .description = BT_YOUR_ACCOUNT_LIMITS,
    .sizes = BUDDY_APP_SIZE_ALL, .flags = BUDDY_APP_OFFLINE, .auto_rank = 2,
    .logo = &buddy_logo_claude,
    .create = claude_create, .layout = claude_layout, .theme = claude_theme, .show = claude_show, .settle = claude_settle,
    .update = claude_update, .second = claude_refresh,
    .refresh = claude_refresh, .animate = claude_animate,
    .status = claude_status, .wants_screen = claude_wants, .auto_open = claude_auto,
    .mascot = claude_mascot, .crab = claude_crab, .footer = claude_footer,
};
