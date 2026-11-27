#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "lvgl.h"
#include "buddy_model.h"

/* The Pins app: parts of the PC's screen pinned to the display, one at a time. Telemetry names
 * the pins (buddy_pins_t); each picture arrives as a baseline JPEG over POST /pin. The page keeps
 * the newest JPEG of every pin in PSRAM and decodes only the one on screen. Nothing survives a
 * restart; the PC sends every picture again when it connects. */

/* A decoded picture. `fit` pictures are scaled down to the page's picture area; full ones keep
 * every pixel of the JPEG for 1:1 viewing. */
typedef struct {
    lv_color_t *pixels;
    uint16_t width, height;
    uint8_t id;
    bool full;
} buddy_pin_picture_t;

typedef bool (*buddy_pins_send_t)(const char *action, uint32_t value);

/* Every call below needs the LVGL lock unless it says otherwise. */
lv_obj_t *buddy_pins_page_create(lv_obj_t *parent);
/* Sends pin_view and pin_remove to the PC; false means try again later. */
void buddy_pins_page_set_sender(buddy_pins_send_t send);
/* `connected` is false while the PC is offline or its telemetry is stale; pins may be NULL then. */
void buddy_pins_page_update(const buddy_pins_t *pins, bool connected);
/* Whether the page is on screen; the PC only sends a live pin's frames while it is. */
void buddy_pins_page_set_visible(bool visible);
/* Shows the pin with this id. */
void buddy_pins_page_show(uint8_t id);
/* A short line for Home and the Apps menu. */
const char *buddy_pins_page_status(void);

/* Which picture is on screen as (full << 8) | id, 0 for none. Safe without the lock. */
uint32_t buddy_pins_page_showing(void);
/* Decodes a JPEG the way the page would show it, into PSRAM. Needs no lock, so a network task
 * can decode the pin on screen without holding up the UI. */
bool buddy_pin_decode(const uint8_t *jpeg, size_t length, uint8_t id, bool full, buddy_pin_picture_t *out);
void buddy_pin_picture_free(buddy_pin_picture_t *picture);
/* Stores a pin's JPEG (the page owns it from here, kept or freed) and, when `picture` holds the
 * pin on screen already decoded, shows that; the page owns it too. False when there is no room. */
bool buddy_pins_page_put(uint8_t id, uint32_t frame, uint8_t *jpeg, size_t length, buddy_pin_picture_t *picture);
