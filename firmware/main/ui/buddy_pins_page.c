#include "buddy_pins_page.h"
#include "buddy_theme.h"
#include "buddy_language_fonts.h"
#define BUDDY_LANGUAGE_LVGL
#include "buddy_language.h"
#include "board.h"
#include "esp_heap_caps.h"
#include "extra/libs/sjpg/tjpgd.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WIDTH BOARD_DISPLAY_WIDTH
#define BODY (BOARD_DISPLAY_HEIGHT - 44)
#define WIDE (BOARD_DISPLAY_WIDTH >= 800)
#define TINY (BOARD_DISPLAY_HEIGHT < 400)
/* A picture that arrived before telemetry named its pin waits this long for it. */
#define UNLISTED_MS 10000
/* Upscaling a small selection stops at three times, where screenshots still read. */
#define MAX_ZOOM (3 * LV_IMG_ZOOM_NONE)

/* One pin's newest JPEG, kept until the PC stops listing the pin. */
typedef struct {
    uint8_t id;
    bool listed;
    uint32_t frame, arrived;
    uint8_t *jpeg;
    size_t length;
} slot_t;

/* The page: a heading with the pin's name, a LIVE badge, page dots and the remove button, then
 * the picture's well with arrows either side. Tapping the picture switches between fitting it to
 * the well and showing it pixel for pixel, where a drag pans it. */
static struct {
    lv_obj_t *page, *title, *badge, *badge_text, *subtitle, *dots[BUDDY_PINS], *remove;
    lv_obj_t *well, *viewport, *image, *arrows[2], *status, *status_text, *scale_chip;
    lv_obj_t *message, *message_mark, *message_title, *message_body;
    lv_obj_t *confirm, *confirm_card, *confirm_title, *confirm_body, *confirm_keep, *confirm_remove;
    int header, well_w, well_h, viewport_w, viewport_h, margin, title_y, remove_x, remove_y, button, badge_w;
    buddy_pins_t pins;          /* as telemetry says, less pins removed here and not yet gone there */
    bool connected, visible, full, gestured;
    uint8_t selected;           /* id on screen; 0 picks the first */
    uint8_t hidden[BUDDY_PINS]; /* removed here; hidden until telemetry drops them */
    uint8_t remove_pending;     /* a pin_remove the PC has not been sent yet */
    uint16_t reported;          /* the pin_view the PC last heard; 0 is also what it assumes on connect */
    slot_t slots[BUDDY_PINS];
    buddy_pin_picture_t picture;
    lv_img_dsc_t dsc[2];
    unsigned dsc_index;
    uint32_t shown_frame;
    uint8_t shown_id;           /* the slot whose picture is decoded now */
    buddy_pins_send_t send;
    char status_line[48];
} pp;

/* Read by the network task without the LVGL lock. */
static volatile uint32_t showing_key;

static lv_obj_t *box(lv_obj_t *parent, int x, int y, int w, int h)
{
    lv_obj_t *obj = lv_obj_create(parent);
    lv_obj_remove_style_all(obj);
    lv_obj_set_pos(obj, x, y);
    lv_obj_set_size(obj, w, h);
    lv_obj_clear_flag(obj, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    return obj;
}

static lv_obj_t *label(lv_obj_t *parent, int x, int y, int w, const lv_font_t *font, uint32_t ink)
{
    lv_obj_t *obj = lv_label_create(parent);
    lv_obj_set_pos(obj, x, y);
    lv_obj_set_width(obj, w);
    lv_obj_set_style_text_font(obj, font, 0);
    lv_obj_set_style_text_color(obj, lv_color_hex(ink), 0);
    lv_label_set_long_mode(obj, LV_LABEL_LONG_DOT);
    lv_label_set_text(obj, "");
    lv_obj_clear_flag(obj, LV_OBJ_FLAG_CLICKABLE);
    return obj;
}

static void visible(lv_obj_t *obj, bool show)
{
    if (!obj) return;
    if (show) lv_obj_clear_flag(obj, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
}

static void set_text(lv_obj_t *obj, const char *value)
{
    if (obj && strcmp(lv_label_get_text(obj), value)) lv_label_set_text(obj, value);
}

static lv_obj_t *round_button(lv_obj_t *parent, int size, const char *symbol, const lv_font_t *font, lv_event_cb_t clicked, void *data)
{
    lv_obj_t *button = box(parent, 0, 0, size, size);
    lv_obj_add_flag(button, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(button, 8);
    lv_obj_set_style_radius(button, buddy_theme_round(LV_RADIUS_CIRCLE), 0);
    lv_obj_set_style_bg_color(button, lv_color_hex(BUDDY_COLOR_SURFACE), 0);
    lv_obj_set_style_bg_opa(button, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(button, lv_color_hex(BUDDY_COLOR_PRESSED), LV_STATE_PRESSED);
    if (buddy_theme.outlined_cards) {
        lv_obj_set_style_border_width(button, 1, 0);
        lv_obj_set_style_border_color(button, lv_color_hex(BUDDY_COLOR_RULE), 0);
    }
    lv_obj_t *mark = lv_label_create(button);
    lv_obj_set_style_text_font(mark, font, 0);
    lv_obj_set_style_text_color(mark, lv_color_hex(BUDDY_COLOR_TEXT), 0);
    lv_label_set_text(mark, symbol);
    lv_obj_center(mark);
    lv_obj_add_event_cb(button, clicked, LV_EVENT_CLICKED, data);
    return button;
}

/* ---------- Decoding ---------- */

typedef struct {
    const uint8_t *data;
    size_t size, position;
    lv_color_t *out;
    uint16_t width;
} jpeg_io_t;

static size_t jpeg_input(JDEC *decoder, uint8_t *buffer, size_t count)
{
    jpeg_io_t *io = decoder->device;
    size_t left = io->size - io->position;
    if (count > left) count = left;
    if (buffer) memcpy(buffer, io->data + io->position, count);
    io->position += count;
    return count;
}

static int jpeg_output(JDEC *decoder, void *bitmap, JRECT *rect)
{
    jpeg_io_t *io = decoder->device;
    const uint8_t *rgb = bitmap;
    for (unsigned y = rect->top; y <= rect->bottom; ++y) {
        lv_color_t *row = io->out + (size_t)y * io->width + rect->left;
        for (unsigned x = rect->left; x <= rect->right; ++x, rgb += 3) *row++ = lv_color_make(rgb[0], rgb[1], rgb[2]);
    }
    return 1;
}

/* The picture well's inner size, fixed per screen; the fit picture is scaled into it. */
static void viewport_size(int *w, int *h)
{
    const int f = buddy_theme_frame(), side = f ? f + 6 : WIDE ? 12 : TINY ? 4 : 8;
    const int header = WIDE ? 66 : TINY ? 30 : 58, pad = TINY ? 2 : 4;
    *w = WIDTH - 2 * side - 2 * pad;
    *h = BODY - header - (f ? 4 : TINY ? 3 : 6) - 2 * pad;
}

/* Averages each block of source pixels into one: a box filter, the sharpest way down that
 * still keeps thin text from flickering between frames. */
static lv_color_t *shrink(const lv_color_t *source, unsigned w, unsigned h, unsigned fw, unsigned fh)
{
    lv_color_t *out = heap_caps_malloc((size_t)fw * fh * sizeof(lv_color_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!out) return NULL;
    for (unsigned dy = 0; dy < fh; ++dy) {
        unsigned y0 = dy * h / fh, y1 = (dy + 1) * h / fh;
        if (y1 <= y0) y1 = y0 + 1;
        for (unsigned dx = 0; dx < fw; ++dx) {
            unsigned x0 = dx * w / fw, x1 = (dx + 1) * w / fw;
            if (x1 <= x0) x1 = x0 + 1;
            uint32_t r = 0, g = 0, b = 0, n = 0;
            for (unsigned y = y0; y < y1; ++y) {
                const lv_color_t *p = source + (size_t)y * w + x0;
                for (unsigned x = x0; x < x1; ++x, ++p, ++n) {
                    uint32_t c = lv_color_to32(*p);
                    r += (c >> 16) & 0xFF; g += (c >> 8) & 0xFF; b += c & 0xFF;
                }
            }
            out[(size_t)dy * fw + dx] = lv_color_make((uint8_t)(r / n), (uint8_t)(g / n), (uint8_t)(b / n));
        }
    }
    return out;
}

bool buddy_pin_decode(const uint8_t *jpeg, size_t length, uint8_t id, bool full, buddy_pin_picture_t *out)
{
    memset(out, 0, sizeof(*out));
    if (!jpeg || !length) return false;
    void *pool = malloc(4096);
    if (!pool) return false;
    JDEC decoder;
    jpeg_io_t io = { .data = jpeg, .size = length };
    bool ok = jd_prepare(&decoder, jpeg_input, pool, 4096, &io) == JDR_OK && decoder.width && decoder.height &&
        (uint32_t)decoder.width * decoder.height <= BUDDY_PIN_MAX_PIXELS;
    lv_color_t *pixels = NULL;
    if (ok) {
        io.width = decoder.width;
        pixels = io.out = heap_caps_malloc((size_t)decoder.width * decoder.height * sizeof(lv_color_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        ok = pixels && jd_decomp(&decoder, jpeg_output, 0) == JDR_OK;
    }
    free(pool);
    if (!ok) { free(pixels); return false; }
    unsigned w = decoder.width, h = decoder.height;
    int vw, vh;
    viewport_size(&vw, &vh);
    if (!full && (w > (unsigned)vw || h > (unsigned)vh)) {
        /* Scale to fit, keeping the shape; the full picture is only needed for 1:1. */
        unsigned fw = (unsigned)vw, fh = (unsigned)((uint64_t)h * (unsigned)vw / w);
        if (fh > (unsigned)vh) { fh = (unsigned)vh; fw = (unsigned)((uint64_t)w * (unsigned)vh / h); }
        if (!fw) fw = 1;
        if (!fh) fh = 1;
        lv_color_t *small = shrink(pixels, w, h, fw, fh);
        free(pixels);
        if (!small) return false;
        pixels = small; w = fw; h = fh;
    }
    *out = (buddy_pin_picture_t){ .pixels = pixels, .width = (uint16_t)w, .height = (uint16_t)h, .id = id, .full = full };
    return true;
}

void buddy_pin_picture_free(buddy_pin_picture_t *picture)
{
    if (!picture) return;
    free(picture->pixels);
    memset(picture, 0, sizeof(*picture));
}

/* ---------- The store ---------- */

static slot_t *slot_for(uint8_t id)
{
    for (unsigned i = 0; i < BUDDY_PINS; ++i) if (pp.slots[i].jpeg && pp.slots[i].id == id) return &pp.slots[i];
    return NULL;
}

static void slot_clear(slot_t *slot)
{
    free(slot->jpeg);
    memset(slot, 0, sizeof(*slot));
}

static bool listed(uint8_t id)
{
    for (unsigned i = 0; i < pp.pins.count; ++i) if (pp.pins.items[i].id == id) return true;
    return false;
}

/* ---------- Showing a pin ---------- */

static const buddy_pin_t *current(void)
{
    if (!pp.connected || !pp.pins.count) return NULL;
    for (unsigned i = 0; i < pp.pins.count; ++i) if (pp.pins.items[i].id == pp.selected) return &pp.pins.items[i];
    return &pp.pins.items[0];
}

static int current_index(void)
{
    const buddy_pin_t *pin = current();
    return pin ? (int)(pin - pp.pins.items) : -1;
}

static void drop_picture(void)
{
    if (pp.image) lv_img_set_src(pp.image, NULL);
    buddy_pin_picture_free(&pp.picture);
    pp.shown_id = 0;
    pp.shown_frame = 0;
}

static void place_picture(bool keep_scroll)
{
    if (!pp.picture.pixels) { visible(pp.image, false); return; }
    lv_img_dsc_t *dsc = &pp.dsc[pp.dsc_index ^= 1];
    memset(dsc, 0, sizeof(*dsc));
    dsc->header.cf = LV_IMG_CF_TRUE_COLOR;
    dsc->header.w = pp.picture.width;
    dsc->header.h = pp.picture.height;
    dsc->data_size = (uint32_t)pp.picture.width * pp.picture.height * sizeof(lv_color_t);
    dsc->data = (const uint8_t *)pp.picture.pixels;
    lv_img_cache_invalidate_src(dsc);
    lv_img_set_src(pp.image, dsc);
    lv_obj_set_size(pp.image, pp.picture.width, pp.picture.height);
    const int w = pp.picture.width, h = pp.picture.height;
    if (pp.full) {
        /* Pixel for pixel; a picture bigger than the well scrolls, a smaller one sits centred. */
        lv_img_set_zoom(pp.image, LV_IMG_ZOOM_NONE);
        lv_obj_set_pos(pp.image, w < pp.viewport_w ? (pp.viewport_w - w) / 2 : 0, h < pp.viewport_h ? (pp.viewport_h - h) / 2 : 0);
        lv_obj_add_flag(pp.viewport, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_update_layout(pp.viewport);
        if (!keep_scroll) lv_obj_scroll_to(pp.viewport, w > pp.viewport_w ? (w - pp.viewport_w) / 2 : 0,
                                           h > pp.viewport_h ? (h - pp.viewport_h) / 2 : 0, LV_ANIM_OFF);
    } else {
        lv_obj_scroll_to(pp.viewport, 0, 0, LV_ANIM_OFF);
        lv_obj_clear_flag(pp.viewport, LV_OBJ_FLAG_SCROLLABLE);
        /* A small selection grows to fill the well, in sharp pixels rather than blur. */
        uint32_t zoom = LV_IMG_ZOOM_NONE;
        if (w < pp.viewport_w && h < pp.viewport_h) {
            uint32_t zx = (uint32_t)pp.viewport_w * LV_IMG_ZOOM_NONE / (uint32_t)w, zy = (uint32_t)pp.viewport_h * LV_IMG_ZOOM_NONE / (uint32_t)h;
            zoom = zx < zy ? zx : zy;
            if (zoom > MAX_ZOOM) zoom = MAX_ZOOM;
        }
        lv_img_set_zoom(pp.image, (uint16_t)zoom);
        lv_obj_set_pos(pp.image, (pp.viewport_w - w) / 2, (pp.viewport_h - h) / 2);
    }
    visible(pp.image, true);
    lv_obj_invalidate(pp.viewport);
}

static void publish_showing(void)
{
    const buddy_pin_t *pin = current();
    showing_key = pin && pp.visible ? ((uint32_t)pp.full << 8) | pin->id : 0;
}

/* Decodes the pin on screen from its stored JPEG when what is shown isn't it. */
static void ensure_picture(void)
{
    const buddy_pin_t *pin = current();
    publish_showing();
    if (!pin) { drop_picture(); return; }
    /* A hidden page keeps what it had and decodes once it is shown again. */
    if (!pp.visible) return;
    slot_t *slot = slot_for(pin->id);
    if (!slot) { drop_picture(); return; }
    if (pp.shown_id == pin->id && pp.shown_frame == slot->frame && pp.picture.pixels && pp.picture.full == pp.full) return;
    bool same_pin = pp.shown_id == pin->id && pp.picture.full == pp.full;
    buddy_pin_picture_t fresh;
    if (!buddy_pin_decode(slot->jpeg, slot->length, pin->id, pp.full, &fresh)) { drop_picture(); return; }
    lv_img_set_src(pp.image, NULL);
    buddy_pin_picture_free(&pp.picture);
    pp.picture = fresh;
    pp.shown_id = pin->id;
    pp.shown_frame = slot->frame;
    place_picture(same_pin);
}

static void report_view(void)
{
    const buddy_pin_t *pin = current();
    uint16_t want = pin && pp.visible ? pin->id : 0;
    if (pp.remove_pending && pp.send && pp.connected && pp.send("pin_remove", pp.remove_pending)) pp.remove_pending = 0;
    if (want == pp.reported || !pp.send || !pp.connected || !pp.pins.present) return;
    if (pp.send("pin_view", want)) pp.reported = want;
}

static const char *state_line(const buddy_pin_t *pin)
{
    switch (pin->state) {
    case BUDDY_PIN_PAUSED: return BT(BT_PIN_PAUSED);
    case BUDDY_PIN_CLOSED: return BT(BT_PIN_CLOSED);
    case BUDDY_PIN_BLOCKED: return BT(BT_PIN_BLOCKED_SHORT);
    case BUDDY_PIN_WAITING: return BT(BT_PIN_WAITING);
    default: return pin->live ? BT(BT_PIN_LIVE_LINE) : BT(BT_PIN_SNAPSHOT);
    }
}

static void show_message(bool show, const char *title, const char *body, bool mark)
{
    visible(pp.message, show);
    if (!show) return;
    visible(pp.message_mark, mark);
    set_text(pp.message_title, title);
    set_text(pp.message_body, body);
}

static void refresh(void)
{
    if (!pp.page) return;
    const buddy_pin_t *pin = current();
    const int index = current_index();
    const bool have = pin != NULL;
    visible(pp.title, have); visible(pp.subtitle, have && !TINY); visible(pp.remove, have);
    visible(pp.well, have);
    for (unsigned i = 0; i < BUDDY_PINS; ++i) visible(pp.dots[i], have && pp.pins.count > 1 && i < pp.pins.count);
    if (!have) {
        drop_picture();
        visible(pp.badge, false);
        visible(pp.confirm, false);
        char body[192];
        if (!pp.connected) show_message(true, BT(BT_PINS_OFFLINE_TITLE), BT(BT_PINS_OFFLINE_BODY), false);
        else {
            if (pp.pins.hotkey[0]) snprintf(body, sizeof(body), BT(BT_PINS_EMPTY_BODY_S), pp.pins.hotkey);
            else snprintf(body, sizeof(body), "%s", BT(BT_PINS_EMPTY_BODY_TRAY));
            show_message(true, BT(BT_PINS_EMPTY_TITLE), body, true);
        }
        publish_showing();
        report_view();
        return;
    }
    show_message(false, "", "", false);
    pp.selected = pin->id;
    set_text(pp.subtitle, state_line(pin));
    /* LIVE reads in the accent while frames flow; a paused, closed or blocked live pin says so instead. */
    const bool flowing = pin->live && pin->state == BUDDY_PIN_OK;
    visible(pp.badge, pin->live);
    lv_obj_set_style_bg_color(pp.badge, lv_color_hex(flowing ? BUDDY_COLOR_ACCENT : BUDDY_COLOR_RULE), 0);
    lv_obj_set_style_text_color(pp.badge_text, lv_color_hex(flowing ? (buddy_theme.cased ? BUDDY_COLOR_FRAME_INK : BUDDY_COLOR_BG) : BUDDY_COLOR_MUTED), 0);
    for (unsigned i = 0; i < pp.pins.count && i < BUDDY_PINS; ++i) {
        bool on = (int)i == index;
        lv_obj_set_style_bg_color(pp.dots[i], lv_color_hex(on ? BUDDY_COLOR_ACCENT : BUDDY_COLOR_RULE), 0);
    }
    /* Dots end just left of the remove button, newest pin last. */
    const int dot = TINY ? 6 : 8, gap = TINY ? 6 : 8;
    int dots_w = pp.pins.count > 1 ? (int)pp.pins.count * dot + ((int)pp.pins.count - 1) * gap : 0;
    int x = pp.remove_x - (TINY ? 8 : 16) - dots_w, y = pp.remove_y + (pp.button - dot) / 2;
    for (unsigned i = 0; i < pp.pins.count && i < BUDDY_PINS; ++i) lv_obj_set_pos(pp.dots[i], x + (int)i * (dot + gap), y);
    /* The name takes the room left between the margin and the dots, less the badge after it. */
    const int badge_gap = TINY ? 6 : 10, badge_w = pin->live ? pp.badge_w + badge_gap : 0;
    int title_w = x - (TINY ? 6 : 12) - pp.margin - badge_w;
    lv_point_t size;
    lv_txt_get_size(&size, pin->name, lv_obj_get_style_text_font(pp.title, 0), 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    if (size.x + 2 < title_w) title_w = size.x + 2;
    if (title_w < 24) title_w = 24;
    lv_obj_set_width(pp.title, title_w);
    lv_obj_set_width(pp.subtitle, x - (TINY ? 6 : 12) - pp.margin);
    lv_label_set_text(pp.title, pin->name);
    /* The badge follows the name, however long the name turns out. */
    lv_obj_set_pos(pp.badge, pp.margin + title_w + badge_gap - 2, pp.title_y + (TINY ? 1 : WIDE ? 5 : 3));
    visible(pp.arrows[0], pp.pins.count > 1);
    visible(pp.arrows[1], pp.pins.count > 1);
    ensure_picture();
    const bool picture = pp.picture.pixels && pp.shown_id == pin->id;
    /* Without a picture the well explains why; with one, a pill on it says what changed. */
    const char *note = pin->state == BUDDY_PIN_PAUSED ? BT(BT_PIN_PAUSED_NOTE) : pin->state == BUDDY_PIN_CLOSED ? BT(BT_PIN_CLOSED_NOTE) :
        pin->state == BUDDY_PIN_BLOCKED ? BT(BT_PIN_BLOCKED_TITLE) : NULL;
    visible(pp.status, picture && note);
    if (picture && note) set_text(pp.status_text, note);
    if (!picture) {
        bool blocked = pin->state == BUDDY_PIN_BLOCKED;
        visible(pp.message, true);
        visible(pp.message_mark, false);
        set_text(pp.message_title, blocked ? BT(BT_PIN_BLOCKED_TITLE) : pin->state == BUDDY_PIN_CLOSED ? BT(BT_PIN_CLOSED_NOTE) : BT(BT_PIN_WAITING));
        set_text(pp.message_body, blocked ? BT(BT_PIN_BLOCKED_BODY) : "");
    }
    visible(pp.scale_chip, picture && pp.full);
    report_view();
}

static void step(int direction)
{
    if (pp.pins.count < 2) return;
    int index = current_index();
    if (index < 0) return;
    index = (index + direction + pp.pins.count) % pp.pins.count;
    pp.selected = pp.pins.items[index].id;
    pp.full = false;
    refresh();
}

static void arrow_clicked(lv_event_t *event) { step((int)(intptr_t)lv_event_get_user_data(event)); }

static void viewport_event(lv_event_t *event)
{
    lv_event_code_t code = lv_event_get_code(event);
    if (code == LV_EVENT_PRESSED) pp.gestured = false;
    else if (code == LV_EVENT_GESTURE && !pp.full) {
        lv_dir_t dir = lv_indev_get_gesture_dir(lv_indev_get_act());
        if (dir == LV_DIR_LEFT || dir == LV_DIR_RIGHT) {
            pp.gestured = true;
            lv_indev_wait_release(lv_indev_get_act());
            step(dir == LV_DIR_LEFT ? 1 : -1);
        }
    } else if (code == LV_EVENT_SHORT_CLICKED && !pp.gestured && pp.picture.pixels) {
        pp.full = !pp.full;
        drop_picture();
        refresh();
    }
}

static void remove_clicked(lv_event_t *event)
{
    (void)event;
    const buddy_pin_t *pin = current();
    if (!pin) return;
    char body[160];
    snprintf(body, sizeof(body), BT(BT_PIN_REMOVE_BODY_S), pin->name);
    set_text(pp.confirm_body, body);
    visible(pp.confirm, true);
    lv_obj_move_foreground(pp.confirm);
}

static void confirm_clicked(lv_event_t *event)
{
    bool remove = lv_event_get_user_data(event) != NULL;
    visible(pp.confirm, false);
    const buddy_pin_t *pin = current();
    if (!remove || !pin) return;
    uint8_t id = pin->id;
    for (unsigned i = 0; i < BUDDY_PINS; ++i) if (!pp.hidden[i]) { pp.hidden[i] = id; break; }
    slot_t *slot = slot_for(id);
    if (slot) slot_clear(slot);
    drop_picture();
    /* It leaves at once here; the PC hears as soon as the link is free. */
    int index = current_index();
    memmove(&pp.pins.items[index], &pp.pins.items[index + 1], (pp.pins.count - index - 1) * sizeof(buddy_pin_t));
    --pp.pins.count;
    pp.selected = pp.pins.count ? pp.pins.items[index < pp.pins.count ? index : pp.pins.count - 1].id : 0;
    pp.full = false;
    pp.remove_pending = id;
    refresh();
}

static lv_obj_t *confirm_button(lv_obj_t *parent, const char *text, bool primary, int x, int y, int w, int h)
{
    lv_obj_t *button = box(parent, x, y, w, h);
    lv_obj_add_flag(button, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(button, buddy_theme_round(LV_RADIUS_CIRCLE), 0);
    lv_obj_set_style_bg_opa(button, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(button, lv_color_hex(primary ? BUDDY_COLOR_ACCENT : BUDDY_COLOR_PRESSED), 0);
    lv_obj_set_style_bg_color(button, lv_color_hex(primary ? BUDDY_COLOR_PRESSED : BUDDY_COLOR_RULE), LV_STATE_PRESSED);
    lv_obj_t *caption = label(button, 0, 0, w - 12, TINY ? &buddy_language_font_16 : &buddy_language_font_20,
                              primary ? (buddy_theme.cased ? BUDDY_COLOR_FRAME_INK : BUDDY_COLOR_BG) : BUDDY_COLOR_TEXT);
    lv_obj_set_style_text_align(caption, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(caption, text);
    lv_obj_center(caption);
    lv_obj_add_event_cb(button, confirm_clicked, LV_EVENT_CLICKED, primary ? (void *)1 : NULL);
    return button;
}

/* The empty state's mark: the corners of a selection drawn over a screen, the PC app's own gesture. */
static void draw_mark(lv_event_t *event)
{
    lv_obj_t *obj = lv_event_get_target(event);
    lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(event);
    lv_area_t a;
    lv_obj_get_coords(obj, &a);
    const int s = lv_area_get_width(&a), t = s / 16 > 2 ? s / 16 : 2, arm = s / 4;
    lv_draw_rect_dsc_t rect;
    lv_draw_rect_dsc_init(&rect);
    rect.bg_opa = LV_OPA_COVER;
    rect.radius = buddy_theme_round(s / 10);
    rect.bg_color = lv_color_hex(BUDDY_COLOR_SURFACE);
    lv_area_t screen = { a.x1, a.y1 + s / 8, a.x2, a.y2 - s / 8 };
    lv_draw_rect(ctx, &rect, &screen);
    rect.radius = 0;
    rect.bg_color = lv_color_hex(BUDDY_COLOR_ACCENT);
    const int x1 = a.x1 + s / 5, y1 = a.y1 + s / 3, x2 = a.x2 - s / 5, y2 = a.y2 - s / 3;
    const lv_area_t arms[] = {
        { x1, y1, x1 + arm, y1 + t - 1 }, { x1, y1, x1 + t - 1, y1 + arm / 2 },
        { x2 - arm, y1, x2, y1 + t - 1 }, { x2 - t + 1, y1, x2, y1 + arm / 2 },
        { x1, y2 - t + 1, x1 + arm, y2 }, { x1, y2 - arm / 2, x1 + t - 1, y2 },
        { x2 - arm, y2 - t + 1, x2, y2 }, { x2 - t + 1, y2 - arm / 2, x2, y2 },
    };
    for (unsigned i = 0; i < sizeof(arms) / sizeof(arms[0]); ++i) lv_draw_rect(ctx, &rect, &arms[i]);
}

static void retry_timer(lv_timer_t *timer)
{
    (void)timer;
    if (!pp.page) return;
    /* Pictures for pins telemetry never named are dropped, so a stray upload can't hold memory. */
    for (unsigned i = 0; i < BUDDY_PINS; ++i)
        if (pp.slots[i].jpeg && !pp.slots[i].listed && lv_tick_elaps(pp.slots[i].arrived) > UNLISTED_MS) slot_clear(&pp.slots[i]);
    report_view();
}

lv_obj_t *buddy_pins_page_create(lv_obj_t *parent)
{
    pp.page = box(parent, 0, 0, WIDTH, BODY);
    const int f = buddy_theme_frame();
    const int margin = f ? f + 12 : WIDE ? 24 : TINY ? 8 : 16;
    const int side = f ? f + 6 : WIDE ? 12 : TINY ? 4 : 8;
    pp.header = WIDE ? 66 : TINY ? 30 : 58;
    const int button = WIDE ? 44 : TINY ? 28 : 40;
    const lv_font_t *title_font = WIDE ? &buddy_language_font_24 : TINY ? &buddy_language_font_16 : &buddy_language_font_20;

    pp.margin = margin; pp.button = button; pp.title_y = f + (WIDE ? 8 : TINY ? 5 : 6);
    pp.remove_x = WIDTH - margin - button; pp.remove_y = f + (WIDE ? 11 : TINY ? 1 : 9);
    pp.remove = round_button(pp.page, button, LV_SYMBOL_TRASH, TINY ? &buddy_language_font_16 : &buddy_language_font_20, remove_clicked, NULL);
    lv_obj_set_pos(pp.remove, pp.remove_x, pp.remove_y);
    for (unsigned i = 0; i < BUDDY_PINS; ++i) {
        pp.dots[i] = box(pp.page, 0, 0, TINY ? 6 : 8, TINY ? 6 : 8);
        lv_obj_set_style_radius(pp.dots[i], buddy_theme_round(LV_RADIUS_CIRCLE), 0);
        lv_obj_set_style_bg_opa(pp.dots[i], LV_OPA_COVER, 0);
    }
    /* Room for the name: up to the dots of a full set of pins, less the badge. */
    const int dots_room = BUDDY_PINS * (TINY ? 12 : 16) + (TINY ? 8 : 16);
    const int badge_room = WIDE ? 104 : TINY ? 72 : 92;
    pp.title = label(pp.page, margin, pp.title_y, WIDTH - 2 * margin - button - dots_room - badge_room, title_font, BUDDY_COLOR_TEXT);
    buddy_theme_heading(pp.title);
    pp.subtitle = label(pp.page, margin, f + (WIDE ? 40 : 32), WIDTH - 2 * margin - button - dots_room, WIDE ? &buddy_language_font_16 : &buddy_language_font_14, BUDDY_COLOR_MUTED);
    /* The badge is as wide as its word in the display's language, plus a little air. */
    lv_point_t badge_size;
    lv_txt_get_size(&badge_size, BT(BT_PIN_LIVE_BADGE), &buddy_language_font_14, 1, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    const int badge_w = pp.badge_w = badge_size.x + (TINY ? 12 : 18);
    pp.badge = box(pp.page, 0, 0, badge_w, WIDE ? 22 : TINY ? 17 : 20);
    lv_obj_set_style_radius(pp.badge, buddy_theme_round(LV_RADIUS_CIRCLE), 0);
    lv_obj_set_style_bg_opa(pp.badge, LV_OPA_COVER, 0);
    lv_obj_set_style_text_letter_space(pp.badge, 1, 0);
    pp.badge_text = label(pp.badge, 0, 0, badge_w, &buddy_language_font_14, BUDDY_COLOR_BG);
    lv_obj_set_style_text_letter_space(pp.badge_text, 1, 0);
    lv_obj_set_style_text_align(pp.badge_text, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(pp.badge_text, BT(BT_PIN_LIVE_BADGE));
    lv_obj_align(pp.badge_text, LV_ALIGN_CENTER, 0, 0);

    /* The well: a step darker than the page, the picture inset so its corners stay square. */
    pp.well_w = WIDTH - 2 * side;
    pp.well_h = BODY - pp.header - (f ? 4 : TINY ? 3 : 6);
    pp.well = box(pp.page, side, pp.header, pp.well_w, pp.well_h);
    lv_obj_set_style_bg_color(pp.well, lv_color_hex(BUDDY_COLOR_SURFACE), 0);
    lv_obj_set_style_bg_opa(pp.well, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(pp.well, buddy_theme_round(TINY ? 6 : 10), 0);
    if (buddy_theme.outlined_cards) {
        lv_obj_set_style_border_width(pp.well, 1, 0);
        lv_obj_set_style_border_color(pp.well, lv_color_hex(BUDDY_COLOR_RULE), 0);
    }
    viewport_size(&pp.viewport_w, &pp.viewport_h);
    const int pad = TINY ? 2 : 4;
    pp.viewport = box(pp.well, pad, pad, pp.viewport_w, pp.viewport_h);
    lv_obj_add_flag(pp.viewport, LV_OBJ_FLAG_CLICKABLE);
    /* Swipes stop here rather than bubbling to the screen. */
    lv_obj_clear_flag(pp.viewport, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_scrollbar_mode(pp.viewport, LV_SCROLLBAR_MODE_ACTIVE);
    lv_obj_set_scroll_dir(pp.viewport, LV_DIR_ALL);
    lv_obj_clear_flag(pp.viewport, LV_OBJ_FLAG_SCROLL_ELASTIC);
    lv_obj_add_event_cb(pp.viewport, viewport_event, LV_EVENT_ALL, NULL);
    pp.image = lv_img_create(pp.viewport);
    lv_img_set_antialias(pp.image, false);
    lv_obj_clear_flag(pp.image, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(pp.image, LV_OBJ_FLAG_EVENT_BUBBLE);
    visible(pp.image, false);

    const int arrow = WIDE ? 48 : TINY ? 32 : 40;
    for (unsigned i = 0; i < 2; ++i) {
        pp.arrows[i] = round_button(pp.well, arrow, i ? LV_SYMBOL_RIGHT : LV_SYMBOL_LEFT, TINY ? &buddy_language_font_16 : &buddy_language_font_20,
                                    arrow_clicked, (void *)(intptr_t)(i ? 1 : -1));
        lv_obj_set_style_bg_color(pp.arrows[i], lv_color_hex(BUDDY_COLOR_BG), 0);
        lv_obj_set_style_bg_opa(pp.arrows[i], LV_OPA_80, 0);
        lv_obj_set_pos(pp.arrows[i], i ? pp.well_w - arrow - (TINY ? 4 : 10) : (TINY ? 4 : 10), (pp.well_h - arrow) / 2);
    }

    /* A pill near the well's foot for a picture that stopped changing, and the 1:1 chip in its corner. */
    const int status_w = pp.well_w - (WIDE ? 120 : TINY ? 12 : 24);
    /* The pill grows a line when the note wraps on a narrow screen. */
    pp.status = box(pp.well, 0, 0, status_w, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_ver(pp.status, TINY ? 4 : 7, 0);
    lv_obj_align(pp.status, LV_ALIGN_BOTTOM_MID, 0, TINY ? -6 : -12);
    lv_obj_set_style_radius(pp.status, buddy_theme_round(LV_RADIUS_CIRCLE), 0);
    lv_obj_set_style_bg_color(pp.status, lv_color_hex(BUDDY_COLOR_BG), 0);
    lv_obj_set_style_bg_opa(pp.status, LV_OPA_90, 0);
    pp.status_text = label(pp.status, 0, 0, status_w - 24, TINY ? &buddy_language_font_14 : &buddy_language_font_16, BUDDY_COLOR_TEXT);
    lv_obj_set_style_text_align(pp.status_text, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(pp.status_text, LV_LABEL_LONG_WRAP);
    lv_obj_align(pp.status_text, LV_ALIGN_TOP_MID, 0, 0);
    visible(pp.status, false);
    const int chip_w = TINY ? 34 : 44;
    pp.scale_chip = box(pp.well, 0, 0, chip_w, TINY ? 18 : 24);
    lv_obj_align(pp.scale_chip, LV_ALIGN_TOP_RIGHT, TINY ? -4 : -10, TINY ? 4 : 10);
    lv_obj_set_style_radius(pp.scale_chip, buddy_theme_round(LV_RADIUS_CIRCLE), 0);
    lv_obj_set_style_bg_color(pp.scale_chip, lv_color_hex(BUDDY_COLOR_BG), 0);
    lv_obj_set_style_bg_opa(pp.scale_chip, LV_OPA_80, 0);
    lv_obj_t *chip = label(pp.scale_chip, 0, 0, chip_w, &buddy_language_font_14, BUDDY_COLOR_TEXT);
    lv_obj_set_style_text_align(chip, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(chip, "1:1");
    lv_obj_align(chip, LV_ALIGN_CENTER, 0, 0);
    visible(pp.scale_chip, false);

    /* The empty, offline and no-picture states share one centred block. */
    pp.message = box(pp.page, margin, 0, WIDTH - 2 * margin, BODY);
    const int mark = WIDE ? 96 : TINY ? 48 : 72;
    pp.message_mark = box(pp.message, (WIDTH - 2 * margin - mark) / 2, 0, mark, mark);
    lv_obj_add_event_cb(pp.message_mark, draw_mark, LV_EVENT_DRAW_MAIN, NULL);
    pp.message_title = label(pp.message, 0, 0, WIDTH - 2 * margin, WIDE ? &buddy_language_font_24 : TINY ? &buddy_language_font_16 : &buddy_language_font_20, BUDDY_COLOR_TEXT);
    lv_obj_set_style_text_align(pp.message_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(pp.message_title, LV_LABEL_LONG_WRAP);
    buddy_theme_heading(pp.message_title);
    pp.message_body = label(pp.message, WIDE ? 80 : 0, 0, WIDE ? WIDTH - 2 * margin - 160 : WIDTH - 2 * margin,
                            TINY ? &buddy_language_font_14 : &buddy_language_font_16, BUDDY_COLOR_MUTED);
    lv_obj_set_style_text_align(pp.message_body, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(pp.message_body, LV_LABEL_LONG_WRAP);
    lv_obj_set_flex_flow(pp.message, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(pp.message, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(pp.message, WIDE ? 14 : TINY ? 6 : 10, 0);
    visible(pp.message, false);

    /* Remove asks first: the pin goes on the PC too. */
    pp.confirm = box(pp.page, 0, 0, WIDTH, BODY);
    lv_obj_add_flag(pp.confirm, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(pp.confirm, lv_color_hex(BUDDY_COLOR_BG), 0);
    lv_obj_set_style_bg_opa(pp.confirm, LV_OPA_80, 0);
    const int card_w = WIDE ? 460 : WIDTH - 2 * margin, card_h = WIDE ? 216 : TINY ? 150 : 200;
    pp.confirm_card = box(pp.confirm, (WIDTH - card_w) / 2, (BODY - card_h) / 2, card_w, card_h);
    lv_obj_set_style_bg_color(pp.confirm_card, lv_color_hex(BUDDY_COLOR_SURFACE), 0);
    lv_obj_set_style_bg_opa(pp.confirm_card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(pp.confirm_card, buddy_theme_round(TINY ? 10 : 16), 0);
    lv_obj_set_style_border_width(pp.confirm_card, 1, 0);
    lv_obj_set_style_border_color(pp.confirm_card, lv_color_hex(BUDDY_COLOR_RULE), 0);
    const int inner = TINY ? 12 : 24, buttons_h = TINY ? 36 : 48;
    pp.confirm_title = label(pp.confirm_card, inner, TINY ? 12 : 22, card_w - 2 * inner, TINY ? &buddy_language_font_16 : &buddy_language_font_24, BUDDY_COLOR_TEXT);
    lv_label_set_text(pp.confirm_title, BT(BT_PIN_REMOVE_TITLE));
    buddy_theme_heading(pp.confirm_title);
    pp.confirm_body = label(pp.confirm_card, inner, TINY ? 38 : 62, card_w - 2 * inner, TINY ? &buddy_language_font_14 : &buddy_language_font_16, BUDDY_COLOR_MUTED);
    lv_label_set_long_mode(pp.confirm_body, LV_LABEL_LONG_WRAP);
    const int bw = (card_w - 2 * inner - 12) / 2, by = card_h - inner - buttons_h + (TINY ? 6 : 0);
    pp.confirm_keep = confirm_button(pp.confirm_card, BT(BT_PIN_KEEP), false, inner, by, bw, buttons_h);
    pp.confirm_remove = confirm_button(pp.confirm_card, BT(BT_PIN_REMOVE), true, inner + bw + 12, by, bw, buttons_h);
    visible(pp.confirm, false);

    lv_timer_create(retry_timer, 500, NULL);
    refresh();
    return pp.page;
}

void buddy_pins_page_set_sender(buddy_pins_send_t send) { pp.send = send; }

void buddy_pins_page_update(const buddy_pins_t *pins, bool connected)
{
    if (!connected || !pins) {
        /* The PC starts every connection assuming no pin is on screen. */
        if (pp.connected) pp.reported = 0;
        pp.connected = false;
        pp.remove_pending = 0;
        refresh();
        return;
    }
    pp.connected = true;
    buddy_pins_t next = *pins;
    /* Pins removed here stay hidden until the PC stops listing them. */
    for (unsigned h = 0; h < BUDDY_PINS; ++h) {
        if (!pp.hidden[h]) continue;
        bool still = false;
        for (unsigned i = 0; i < next.count; ++i) {
            if (next.items[i].id != pp.hidden[h]) continue;
            still = true;
            memmove(&next.items[i], &next.items[i + 1], (next.count - i - 1) * sizeof(buddy_pin_t));
            --next.count;
            break;
        }
        if (!still) pp.hidden[h] = 0;
    }
    pp.pins = next;
    for (unsigned i = 0; i < BUDDY_PINS; ++i) {
        slot_t *slot = &pp.slots[i];
        if (!slot->jpeg) continue;
        if (listed(slot->id)) slot->listed = true;
        else if (slot->listed) slot_clear(slot);
    }
    refresh();
}

void buddy_pins_page_set_visible(bool shown)
{
    if (shown == pp.visible) return;
    pp.visible = shown;
    if (!shown) visible(pp.confirm, false);
    refresh();
}

void buddy_pins_page_show(uint8_t id)
{
    pp.selected = id;
    pp.full = false;
    refresh();
}

const char *buddy_pins_page_status(void)
{
    if (!pp.connected) return "";
    if (!pp.pins.count) snprintf(pp.status_line, sizeof(pp.status_line), "%s", BT(BT_PINS_NOTHING));
    else snprintf(pp.status_line, sizeof(pp.status_line), BT(BT_PINS_COUNT_U), (unsigned)pp.pins.count);
    return pp.status_line;
}

uint32_t buddy_pins_page_showing(void) { return showing_key; }

bool buddy_pins_page_put(uint8_t id, uint32_t frame, uint8_t *jpeg, size_t length, buddy_pin_picture_t *picture)
{
    for (unsigned h = 0; h < BUDDY_PINS; ++h) if (pp.hidden[h] == id) { free(jpeg); buddy_pin_picture_free(picture); return true; }
    slot_t *slot = slot_for(id);
    if (!slot) {
        for (unsigned i = 0; i < BUDDY_PINS && !slot; ++i) if (!pp.slots[i].jpeg) slot = &pp.slots[i];
        /* Full of pins the PC still lists: make room only from ones it never named. */
        for (unsigned i = 0; i < BUDDY_PINS && !slot; ++i) if (!listed(pp.slots[i].id)) { slot_clear(&pp.slots[i]); slot = &pp.slots[i]; }
        if (!slot) { free(jpeg); buddy_pin_picture_free(picture); return false; }
    }
    free(slot->jpeg);
    *slot = (slot_t){ .id = id, .listed = listed(id), .frame = frame, .arrived = lv_tick_get(), .jpeg = jpeg, .length = length };
    const buddy_pin_t *pin = current();
    if (pin && pin->id == id && pp.visible && picture && picture->pixels && picture->id == id && picture->full == pp.full) {
        /* Decoded already by the network task: swap it in without decoding here. */
        bool same = pp.shown_id == id;
        lv_img_set_src(pp.image, NULL);
        buddy_pin_picture_free(&pp.picture);
        pp.picture = *picture;
        memset(picture, 0, sizeof(*picture));
        pp.shown_id = id;
        pp.shown_frame = frame;
        place_picture(same);
        refresh();
        return true;
    }
    buddy_pin_picture_free(picture);
    if (pin && pin->id == id) refresh();
    return true;
}
