/* buddy_ui_get_state(): the shell's state plus what a few built-in apps report, for the display's
 * health endpoint and the simulator's checks. This report names apps; nothing else in the shell does. */
#include "buddy_app.h"
#include "buddy_timer_app.h"
#include "buddy_agents_app.h"
#include "buddy_printer_app.h"
#include "buddy_monitor_app.h"
#include <math.h>

buddy_ui_state_t buddy_ui_get_state(void)
{
    buddy_ui_shell_state_t shell;
    buddy_ui_shell_state(&shell);
    const buddy_app_env_t *env = buddy_ui_env();
    const buddy_stats_t *stats = env->stats;
    uint32_t timer_remaining_s, timer_duration_s; bool timer_running, timer_completed;
    buddy_timer_app_state(&timer_remaining_s, &timer_running, &timer_duration_s, &timer_completed);
    buddy_agent_app_state_t codex = buddy_agent_app_state(BUDDY_APP_CODEX), claude = buddy_agent_app_state(BUDDY_APP_CLAUDE);
    float fps;
    bool game = buddy_monitor_app_game(&fps);
    const uint32_t active = shell.active_app;
    return (buddy_ui_state_t) {
        .active_app = active,
        .clock_automatic = active == BUDDY_APP_CLOCK && shell.offline_automatic,
        .offline_automatic = shell.offline_automatic,
        .screen_dimmed = shell.screen_dimmed,
        .screen_off = shell.screen_off,
        .night_hours = shell.night_hours,
        .display_idle_ms = shell.display_idle_ms,
        .menu_open = shell.menu_open,
        .transition_active = shell.transition_active,
        .has_stats = shell.has_stats,
        .auto_open_apps = shell.auto_open_apps,
        .last_stats_age_ms = shell.last_stats_age_ms,
        .music_running = env->have_stats && stats->music.running,
        .music_available = buddy_ui_pc_fresh() && stats->music.available,
        .music_automatic = active == BUDDY_APP_MUSIC && shell.automatic,
        .codex_running = env->have_stats && stats->codex.running,
        .claude_running = env->have_stats && stats->claude.running,
        .codex_available = codex.available, .claude_available = claude.available,
        .codex_stale = codex.stale, .claude_stale = claude.stale,
        .codex_automatic = active == BUDDY_APP_CODEX && shell.automatic,
        .claude_automatic = active == BUDDY_APP_CLAUDE && shell.automatic,
        .codex_tasks_available = codex.tasks_available, .claude_tasks_available = claude.tasks_available,
        .codex_tasks_stale = codex.tasks_stale, .claude_tasks_stale = claude.tasks_stale,
        .codex_working_count = codex.tasks_available ? stats->codex.activity.working_count : 0,
        .claude_working_count = claude.tasks_available ? stats->claude.activity.working_count : 0,
        .codex_task_count = codex.tasks_available ? stats->codex.activity.total_count : 0,
        .claude_task_count = claude.tasks_available ? stats->claude.activity.total_count : 0,
        .timer_remaining_s = timer_remaining_s, .timer_running = timer_running,
        .timer_duration_s = timer_duration_s, .timer_completed = timer_completed,
        .game_active = game,
        .game_fps = fps,
        .pc_away = shell.pc_away,
        .needs_you = buddy_agent_app_needs_you(),
        .install_stage = shell.install_stage,
        .printer_automatic = active == BUDDY_APP_PRINTER && shell.automatic,
        .printer_alert = buddy_printer_app_alert(),
    };
}
