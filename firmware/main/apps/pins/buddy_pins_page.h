#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "lvgl.h"
#include "buddy_model.h"

/* The Pins app: parts of the PC's screen pinned to the display, one at a time. Telemetry names
 * the pins (buddy_pins_t); each picture arrives as a baseline JPEG over POST /pin. The page keeps
 * every pin's JPEG in PSRAM and decodes only the one on screen. Nothing survives a restart; the
 * PC sends every picture again when it connects. */

typedef bool (*buddy_pins_send_t)(const char *action, uint32_t value);

/* Every call needs the LVGL lock. */
lv_obj_t *buddy_pins_page_create(lv_obj_t *parent);
/* Sends pin_remove and pin_clear to the PC; false means try again later. */
void buddy_pins_page_set_sender(buddy_pins_send_t send);
/* `connected` is false while the PC is offline or its telemetry is stale; pins may be NULL then. */
void buddy_pins_page_update(const buddy_pins_t *pins, bool connected);
/* Whether the page is on screen; a hidden page decodes nothing. */
void buddy_pins_page_set_visible(bool visible);
/* Shows the pin with this id. */
void buddy_pins_page_show(uint8_t id);
/* A short line for Home and the Apps menu. */
const char *buddy_pins_page_status(void);
/* Stores a pin's JPEG; the page owns it from here, kept or freed. False when there is no room. */
bool buddy_pins_page_put(uint8_t id, uint8_t *jpeg, size_t length);
