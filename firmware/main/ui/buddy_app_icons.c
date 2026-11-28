#include "buddy_theme.h"
#include "buddy_app_icons.h"
#include "buddy_app.h"

/* Line art on a 100 x 100 grid in the accent colour; the app's icon hook draws it. */
static void draw_icon(lv_event_t *event)
{
    lv_obj_t *obj=lv_event_get_target(event);
    const buddy_app_def_t *app=lv_event_get_user_data(event);
    buddy_icon_pen_t pen={.ctx=lv_event_get_draw_ctx(event),.size=lv_obj_get_width(obj)};
    lv_obj_get_coords(obj,&pen.area);
    lv_draw_line_dsc_init(&pen.line);
    pen.line.color=lv_color_hex(BUDDY_COLOR_ACCENT);pen.line.width=pen.size>=48?3:2;pen.line.round_start=pen.line.round_end=1;
    lv_draw_rect_dsc_init(&pen.rect);
    pen.rect.bg_opa=LV_OPA_TRANSP;pen.rect.border_color=pen.line.color;pen.rect.border_width=pen.line.width;
    app->icon(&pen);
}

lv_obj_t *buddy_app_icon_logo(lv_obj_t *icon,const lv_img_dsc_t *source,int size)
{
    lv_obj_t *image=lv_img_create(icon);lv_img_set_src(image,source);
    lv_img_set_pivot(image,0,0);lv_img_set_zoom(image,(uint16_t)(256*size/56));
    lv_obj_clear_flag(image,LV_OBJ_FLAG_CLICKABLE);
    return image;
}

lv_obj_t *buddy_app_icon_create(lv_obj_t *parent,buddy_app_t id,int x,int y,int size)
{
    lv_obj_t *icon=lv_obj_create(parent);lv_obj_remove_style_all(icon);
    lv_obj_set_pos(icon,x,y);lv_obj_set_size(icon,size,size);
    lv_obj_clear_flag(icon,LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE);
    const buddy_app_def_t *app=buddy_apps_find(id);
    if(!app)return icon;
    if(app->logo)buddy_app_icon_logo(icon,app->logo,size);
    else if(app->icon)lv_obj_add_event_cb(icon,draw_icon,LV_EVENT_DRAW_MAIN,(void *)app);
    if(app->icon_made)app->icon_made(icon,size);
    return icon;
}

/* The same arithmetic the icons always used, for the apps' icon hooks. */
void buddy_icon_line(buddy_icon_pen_t *pen, int x1, int y1, int x2, int y2)
{
    lv_point_t p = {pen->area.x1 + x1 * pen->size / 100, pen->area.y1 + y1 * pen->size / 100};
    lv_point_t q = {pen->area.x1 + x2 * pen->size / 100, pen->area.y1 + y2 * pen->size / 100};
    lv_draw_line(pen->ctx, &pen->line, &p, &q);
}

void buddy_icon_box(buddy_icon_pen_t *pen, int x, int y, int w, int h, int radius)
{
    lv_area_t b = {pen->area.x1 + x * pen->size / 100, pen->area.y1 + y * pen->size / 100,
                   pen->area.x1 + (x + w) * pen->size / 100, pen->area.y1 + (y + h) * pen->size / 100};
    pen->rect.radius = radius;
    lv_draw_rect(pen->ctx, &pen->rect, &b);
}
