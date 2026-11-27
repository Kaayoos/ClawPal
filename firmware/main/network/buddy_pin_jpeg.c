#include "buddy_pin_jpeg.h"
#include "buddy_model.h"

bool buddy_pin_jpeg_info(const uint8_t *data, size_t length, uint16_t *width, uint16_t *height)
{
    if (!data || length < 4 || data[0] != 0xFF || data[1] != 0xD8) return false;
    size_t i = 2;
    while (i + 4 <= length) {
        if (data[i] != 0xFF) return false;
        while (i < length && data[i] == 0xFF) ++i;
        if (i >= length) return false;
        uint8_t marker = data[i++];
        /* Markers without a length. */
        if (marker == 0x01 || (marker >= 0xD0 && marker <= 0xD7)) continue;
        if (marker == 0xD8 || marker == 0xD9 || i + 2 > length) return false;
        size_t size = ((size_t)data[i] << 8) | data[i + 1];
        if (size < 2 || i + size > length) return false;
        const uint8_t *segment = data + i + 2;
        size_t body = size - 2;
        if (marker == 0xC0) {
            if (body < 6 || segment[0] != 8) return false;
            unsigned h = ((unsigned)segment[1] << 8) | segment[2], w = ((unsigned)segment[3] << 8) | segment[4], components = segment[5];
            if (!w || !h || (components != 1 && components != 3) || body < 6 + 3 * components) return false;
            if (components == 3) {
                uint8_t luma = segment[7];
                if (luma != 0x11 && luma != 0x21 && luma != 0x22) return false;
                if (segment[10] != 0x11 || segment[13] != 0x11) return false;
            }
            *width = (uint16_t)w;
            *height = (uint16_t)h;
            return true;
        }
        /* Every other frame type (progressive, lossless, arithmetic) and a scan before any frame. */
        if ((marker >= 0xC1 && marker <= 0xCF && marker != 0xC4 && marker != 0xC8 && marker != 0xCC) || marker == 0xDA) return false;
        i += size;
    }
    return false;
}

bool buddy_pin_size_fits(unsigned width, unsigned height, unsigned screen_width, unsigned screen_height)
{
    return width && height && width <= 2 * screen_width && height <= 2 * screen_height &&
        (uint32_t)width * height <= BUDDY_PIN_MAX_PIXELS && width < 2048 && height < 2048;
}
