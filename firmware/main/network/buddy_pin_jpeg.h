#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Checks a pin's picture before it is stored: a baseline JPEG that TJpgDec can decode (8-bit
 * Huffman, one or three components, 4:4:4, 4:2:2 or 4:2:0) and its size. Reads headers only.
 * Kept apart from networking so the build host can test it (tests/firmware_host). */
bool buddy_pin_jpeg_info(const uint8_t *data, size_t length, uint16_t *width, uint16_t *height);

/* A picture fits when it is at most twice the screen's width and height and at most
 * BUDDY_PIN_MAX_PIXELS pixels, so the display can keep it decoded for 1:1 viewing. */
bool buddy_pin_size_fits(unsigned width, unsigned height, unsigned screen_width, unsigned screen_height);
