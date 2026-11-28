/* Compact compositions share the same objects, callbacks and state as the
 * wide layout. Content scrolls vertically; the Apps/Home footer stays fixed.
 * The 320 x 240 screen has 196 pixels above the footer, so each of its views is
 * composed to that height and scrolls a whole view at a time. */
#if BOARD_DISPLAY_WIDTH < 800
/* PC Monitor: title and connection on one line, then one view each: the pixel PC beside short CPU
 * and GPU cards, both memories, network and the history chart. */
static void tiny_monitor(void){
    int w=BOARD_DISPLAY_WIDTH,body=BOARD_DISPLAY_HEIGHT-44,W=w-24,top=36,view=body-top,card=view-10;
    kit_visible(ui.mascot,false);kit_small_text(ui.monitor_title,12,8,w-160,22,&buddy_language_font_16);
    kit_small_text(ui.status,w-148,10,136,20,&buddy_language_font_14);lv_obj_set_style_text_align(ui.status,LV_TEXT_ALIGN_RIGHT,0);
    kit_place(ui.overview,12,top,W,view);kit_scrollable(ui.overview);lv_obj_set_style_pad_bottom(ui.overview,10,0);
    int art=BUDDY_MONITOR_SCENE_CELLS*2,cards_x=art+12,half=(card-8)/2;
    buddy_monitor_scene_place(0,(card-art)/2,2);
    channel_layout(&ui.cpu,cards_x,0,W-cards_x,half,&buddy_language_font_24);
    channel_layout(&ui.gpu,cards_x,half+8,W-cards_x,half,&buddy_language_font_24);
    int tile=(card-8)/2;
    tile_layout(0,0,view,W,tile);tile_layout(1,0,view+tile+8,W,tile);
    for(int i=0;i<2;++i){lv_obj_t *value=i?ui.vram:ui.memory,*bar=i?ui.vram_bar:ui.memory_bar;
        lv_obj_set_y(value,30);lv_obj_set_height(value,26);lv_obj_set_style_text_font(value,&buddy_language_font_20,0);lv_obj_set_y(bar,tile-12);}
    tile_layout(2,0,2*view,W,card);chart_layout(0,3*view,W,card);
    lv_obj_t *stops[]={ui.cpu.button,ui.tiles[0],ui.tiles[2],ui.chart_card,ui.game_panel};
    kit_snap_views(ui.overview,stops,sizeof(stops)/sizeof(stops[0]));
}
static void compact_layout(void){
    int w=BOARD_DISPLAY_WIDTH,h=BOARD_DISPLAY_HEIGHT,body=h-44;bool tiny=h<400;
    lv_obj_t *pages[]={ui.chooser,ui.empty,ui.details};
    for(unsigned i=0;i<sizeof(pages)/sizeof(pages[0]);++i){kit_place(pages[i],0,0,w,body);kit_scrollable(pages[i]);kit_fit_labels(pages[i],w);}
    kit_place(ui.monitor_header,0,0,w,52);lv_obj_set_pos(ui.mascot,4,0);
    kit_small_text(ui.monitor_title,60,7,w-72,26,&buddy_language_font_20);kit_visible(ui.host,false);kit_visible(ui.date,false);kit_visible(ui.dot,false);
    kit_small_text(ui.clock,w-112,10,100,24,&buddy_language_font_20);kit_visible(ui.clock,false);
    kit_small_text(ui.status,60,32,w-72,18,&buddy_language_font_14);lv_obj_set_style_text_align(ui.status,LV_TEXT_ALIGN_LEFT,0);
    kit_place(ui.music_link,w-150,0,146,48);kit_small_text(ui.music_link_title,8,23,130,22,&buddy_language_font_14);
    kit_small_text(lv_obj_get_child(ui.music_link,0),8,3,130,20,&buddy_language_font_14);
    for(int i=0;i<3;++i)kit_visible(ui.music_link_bars[i],false);
    int content=tiny?36:56;
    if(tiny)tiny_monitor();
    else{
        kit_place(ui.overview,12,56,w-24,body-56);kit_scrollable(ui.overview);
        // The pixel PC stands beside the stacked CPU and GPU cards; memory tiles pair up below.
        int W=w-24,ch=120,tile=96,art=BUDDY_MONITOR_SCENE_CELLS*3,cards_x=art+12;
        buddy_monitor_scene_place(0,(2*ch+10-art)/2,3);
        channel_layout(&ui.cpu,cards_x,0,W-cards_x,ch,&buddy_language_font_24);
        channel_layout(&ui.gpu,cards_x,ch+10,W-cards_x,ch,&buddy_language_font_24);
        int ty=2*ch+20;
        tile_layout(0,0,ty,(W-10)/2,tile);tile_layout(1,(W-10)/2+10,ty,(W-10)/2,tile);tile_layout(2,0,ty+tile+10,W,tile);ty+=2*(tile+10);
        chart_layout(0,ty,W,110);
    }
    // Details and provisioning messages remain readable by vertical scrolling.
    kit_place(ui.details,12,content,w-24,body-content);
    for(uint32_t i=0;i<lv_obj_get_child_cnt(ui.details);++i){lv_obj_t *o=lv_obj_get_child(ui.details,i);if(lv_obj_get_x(o)>=490){lv_obj_set_x(o,0);lv_obj_set_y(o,lv_obj_get_y(o)+290);}}
    kit_fit_labels(ui.details,w-24);
    for(uint32_t i=0;i<lv_obj_get_child_cnt(ui.details);++i){lv_obj_t *o=lv_obj_get_child(ui.details,i);if(lv_obj_check_type(o,&lv_label_class)){lv_obj_set_style_text_font(o,&buddy_language_font_16,0);}}
    kit_place(ui.empty,12,content,w-24,body-content);kit_small_text(ui.empty_title,0,12,w-24,70,&buddy_language_font_24);kit_small_text(ui.empty_body,0,90,w-24,170,&buddy_language_font_16);kit_small_text(ui.empty_network,0,275,w-24,54,&buddy_language_font_14);
    // The app chooser's grid places itself; the smallest screen fits it without a heading.
    kit_small_text(ui.chooser_title,12,10,w-24,34,&buddy_language_font_24);if(tiny)kit_visible(ui.chooser_title,false);
    kit_place(ui.app_transition,(w-128)/2,body-104,128,104);
    kit_place(ui.apps_button,0,body,100,44);kit_place(ui.details_button,100,body,w-204,44);kit_small_text(ui.details_text,0,13,w-204,24,&buddy_language_font_14);
    kit_place(ui.nav_button,w-100,body,100,44);kit_small_text(ui.nav_text,0,13,88,24,&buddy_language_font_16);
}
#else
static void compact_layout(void){}
#endif
