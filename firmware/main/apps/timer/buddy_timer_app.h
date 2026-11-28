#pragma once
#include <stdbool.h>
#include <stdint.h>
/* The countdown as the health report and the simulator read it. */
void buddy_timer_app_state(uint32_t *remaining_s, bool *running, uint32_t *duration_s, bool *completed);
