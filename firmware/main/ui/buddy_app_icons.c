#include "buddy_theme.h"
#include "buddy_app_icons.h"
#include "buddy_home_logos.h"
#include "buddy_app.h"

/* Media icons wear Spotify's logo only while Spotify is the player; any other player gets the line icon. */
static lv_obj_t *media_icons[4];
static bool media_spotify;

static void draw_icon(lv_event_t *event)
{
    lv_obj_t *obj=lv_event_get_target(event);
    lv_draw_ctx_t *ctx=lv_event_get_draw_ctx(event);
    buddy_app_t app=(buddy_app_t)(uintptr_t)lv_event_get_user_data(event);
    if(app==BUDDY_APP_MUSIC&&media_spotify)return;
    lv_area_t a;lv_obj_get_coords(obj,&a);
    int size=lv_obj_get_width(obj);
    lv_draw_line_dsc_t line;lv_draw_line_dsc_init(&line);
    line.color=lv_color_hex(app==BUDDY_APP_WEATHER?BUDDY_COLOR_WEATHER_APP:BUDDY_COLOR_ACCENT);line.width=size>=48?3:2;line.round_start=line.round_end=1;
    lv_draw_rect_dsc_t rect;lv_draw_rect_dsc_init(&rect);
    rect.bg_opa=LV_OPA_TRANSP;rect.border_color=line.color;rect.border_width=line.width;
#define POINT(x,y) (lv_point_t){a.x1+(x)*size/100,a.y1+(y)*size/100}
#define LINE(x1,y1,x2,y2) do {lv_point_t p=POINT(x1,y1),q=POINT(x2,y2);lv_draw_line(ctx,&line,&p,&q);}while(0)
#define BOX(x,y,w,h,r) do {lv_area_t b={a.x1+(x)*size/100,a.y1+(y)*size/100,a.x1+((x)+(w))*size/100,a.y1+((y)+(h))*size/100};rect.radius=r;lv_draw_rect(ctx,&rect,&b);}while(0)
    if(app==BUDDY_APP_MONITOR){BOX(12,17,76,51,3);LINE(50,70,50,84);LINE(31,86,69,86);}
    else if(app==BUDDY_APP_HOME){LINE(12,45,50,13);LINE(50,13,88,45);LINE(23,38,23,85);LINE(77,38,77,85);LINE(23,85,77,85);LINE(43,85,43,60);LINE(43,60,59,60);LINE(59,60,59,85);}
    else if(app==BUDDY_APP_WEATHER){BOX(13,12,38,38,LV_RADIUS_CIRCLE);rect.bg_opa=LV_OPA_COVER;rect.bg_color=lv_color_hex(BUDDY_COLOR_BG);BOX(20,47,64,34,16);BOX(34,33,36,42,18);rect.border_width=0;BOX(27,57,47,20,0);}
    /* A play mark in a rounded frame, nudged right so the triangle looks centred. */
    else if(app==BUDDY_APP_MUSIC){BOX(13,17,74,66,size/6);LINE(43,36,43,64);LINE(43,36,64,50);LINE(43,64,64,50);}
    /* Three faders at different levels, the mixer's own mark. */
    else if(app==BUDDY_APP_AUDIO){LINE(26,14,26,86);LINE(50,14,50,86);LINE(74,14,74,86);rect.bg_opa=LV_OPA_COVER;rect.bg_color=line.color;
        int r=size/16;BOX(16,54,20,14,r);BOX(40,24,20,14,r);BOX(64,64,20,14,r);}
    /* A printer: the frame, the gantry with its nozzle and a part growing on the bed. */
    else if(app==BUDDY_APP_PRINTER){BOX(12,10,76,80,size/12);LINE(12,30,88,30);LINE(44,30,44,44);LINE(56,30,56,44);LINE(44,44,50,52);LINE(56,44,50,52);LINE(26,78,74,78);rect.bg_opa=LV_OPA_COVER;rect.bg_color=line.color;BOX(40,64,20,14,size/24);}
    /* Pins: a screen with a selection's corners on it, the PC app's own gesture. */
    else if(app==BUDDY_APP_PINS){BOX(10,18,80,60,size/12);LINE(30,36,40,36);LINE(30,36,30,44);LINE(70,36,60,36);LINE(70,36,70,44);
        LINE(30,62,40,62);LINE(30,62,30,54);LINE(70,62,60,62);LINE(70,62,70,54);LINE(36,88,64,88);}
    else if(app==BUDDY_APP_SHORTCUTS){int r=size/12;BOX(14,14,32,32,r);BOX(54,14,32,32,r);BOX(14,54,32,32,r);BOX(54,54,32,32,r);}
    else {BOX(17,19,66,66,LV_RADIUS_CIRCLE);LINE(50,52,50,32);LINE(50,52,67,60);if(app==BUDDY_APP_TIMER){LINE(40,8,60,8);LINE(50,8,50,16);LINE(79,17,87,25);}}
#undef BOX
#undef LINE
#undef POINT
}

static lv_obj_t *logo(lv_obj_t *icon,const lv_img_dsc_t *source,int size)
{
    lv_obj_t *image=lv_img_create(icon);lv_img_set_src(image,source);
    lv_img_set_pivot(image,0,0);lv_img_set_zoom(image,(uint16_t)(256*size/56));
    lv_obj_clear_flag(image,LV_OBJ_FLAG_CLICKABLE);
    return image;
}

lv_obj_t *buddy_app_icon_create(lv_obj_t *parent,buddy_app_t app,int x,int y,int size)
{
    lv_obj_t *icon=lv_obj_create(parent);lv_obj_remove_style_all(icon);
    lv_obj_set_pos(icon,x,y);lv_obj_set_size(icon,size,size);
    lv_obj_clear_flag(icon,LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE);
    if(app==BUDDY_APP_CODEX || app==BUDDY_APP_CLAUDE)logo(icon,app==BUDDY_APP_CLAUDE?&buddy_logo_claude:&buddy_logo_codex,size);
    else lv_obj_add_event_cb(icon,draw_icon,LV_EVENT_DRAW_MAIN,(void *)(uintptr_t)app);
    if(app==BUDDY_APP_MUSIC){
        lv_obj_t *spotify=logo(icon,&buddy_logo_spotify,size);if(!media_spotify)lv_obj_add_flag(spotify,LV_OBJ_FLAG_HIDDEN);
        for(unsigned i=0;i<sizeof(media_icons)/sizeof(media_icons[0]);++i)if(!media_icons[i]){media_icons[i]=icon;break;}
    }
    return icon;
}

void buddy_app_icons_set_spotify(bool spotify)
{
    if(spotify==media_spotify)return;
    media_spotify=spotify;
    for(unsigned i=0;i<sizeof(media_icons)/sizeof(media_icons[0]);++i){
        if(!media_icons[i])continue;
        lv_obj_t *image=lv_obj_get_child(media_icons[i],0);
        if(spotify)lv_obj_clear_flag(image,LV_OBJ_FLAG_HIDDEN);else lv_obj_add_flag(image,LV_OBJ_FLAG_HIDDEN);
        lv_obj_invalidate(media_icons[i]);
    }
}

/* The same arithmetic as the icon macros above, for apps that draw their own icon. */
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
