#pragma once
#include <stdbool.h>
#include "buddy_ui.h"
/* What the Codex and Claude pages show, for the health report and the simulator. */
typedef struct { bool available, stale, tasks_available, tasks_stale; } buddy_agent_app_state_t;
buddy_agent_app_state_t buddy_agent_app_state(buddy_app_t app);
/* A task waits for the user and its alert is on screen. */
bool buddy_agent_app_needs_you(void);
