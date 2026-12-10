// Headless check of the swipe and edge-tap handling (fork.7) with a scripted
// finger: the real ui.c on LVGL with no display. Built by build_headless.sh
// as sim/build_headless/swipe_test; every line should match its "expect".
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include "lvgl.h"
#include "air.h"
#include "history.h"
#include "ui.h"
#include "fonts.h"
static uint32_t g_ms; static uint32_t tick(void){return g_ms;}
static void flush(lv_display_t*d,const lv_area_t*a,uint8_t*p){(void)a;(void)p;lv_display_flush_ready(d);}
static lv_point_t P; static bool PR;
static void rd(lv_indev_t*i,lv_indev_data_t*d){(void)i;d->point=P;d->state=PR?LV_INDEV_STATE_PRESSED:LV_INDEV_STATE_RELEASED;}
static air_history_t H;
static void run(int ms){for(int t=0;t<ms;t+=5){g_ms+=5;lv_timer_handler();}}
static int page(void){ lv_obj_t*scr=lv_screen_active(); lv_obj_t*tv=lv_obj_get_child(scr,0);
  lv_obj_t*act=lv_tileview_get_tile_active(tv); for(uint32_t i=0;i<lv_obj_get_child_count(tv);i++) if(lv_obj_get_child(tv,i)==act) return i; return -1;}
static int scrollx(void){return lv_obj_get_scroll_x(lv_obj_get_child(lv_screen_active(),0));}
// drag from x0 to x1 in `steps` frames of 16 ms, then release
static void swipe(int x0,int x1,int steps){P.x=x0;P.y=233;PR=true;run(32);
  for(int i=1;i<=steps;i++){P.x=x0+(x1-x0)*i/steps;run(16);} PR=false; run(5);}
// fork.7.1: starts 40 px straight down, then goes sideways
static void diag(int x0,int x1,int steps){P.x=x0;P.y=233;PR=true;run(32);
  P.y=253;run(16);P.y=273;run(16); for(int i=1;i<=steps;i++){P.x=x0+(x1-x0)*i/steps;P.y=273+i;run(16);} PR=false; run(5);}
// vertical drag (future swipe-down panel): must not change page
static void vdragy(int x,int y0,int dy){P.x=x;P.y=y0;PR=true;run(32);for(int i=1;i<=8;i++){P.y=y0+dy*i/8;run(16);}PR=false;run(5);}
static void vdrag(int x){vdragy(x,250,160);}
// fork.7.1: same as swipe() but at a given height (y=333 is the chart band)
static void swipey(int x0,int x1,int y,int steps){P.x=x0;P.y=y;PR=true;run(32);
  for(int i=1;i<=steps;i++){P.x=x0+(x1-x0)*i/steps;run(16);} PR=false; run(5);}
static void tap(int x){P.x=x;P.y=233;PR=true;run(60);PR=false;run(10);}
static void tapxy(int x,int y){P.x=x;P.y=y;PR=true;run(60);PR=false;run(10);}
int main(void){
  lv_init(); lv_tick_set_cb(tick); ui_fonts_init();
  lv_display_t*d=lv_display_create(466,466); static uint8_t buf[466*466*4];
  lv_display_set_buffers(d,buf,NULL,sizeof buf,LV_DISPLAY_RENDER_MODE_FULL); lv_display_set_flush_cb(d,flush);
  lv_indev_t*in=lv_indev_create(); lv_indev_set_type(in,LV_INDEV_TYPE_POINTER); lv_indev_set_read_cb(in,rd);
  air_history_init(&H,60);
  ui_config_t c={.pages_mask=0x1F,.chart_span_min=60,.brightness=200,.night_brightness=20,.screen_timeout_s=0,.show_units=true};
  ui_init(&H,&c,NULL);
  static uint8_t *bd; bd=malloc(ui_backdrop_bytes()); ui_set_backdrop_buffer(bd,ui_backdrop_bytes()); /* fork.9 frozen backdrop */
  run(200);
  swipe(300,240,15); run(600); printf("60px slow swipe: page %d (expect 1)\n",page()); swipe(150,210,15); run(600);
  swipe(300,280,3); run(600); printf("20px swipe (below threshold): page %d (expect 0)\n",page());
  swipe(300,250,3); uint32_t t0=g_ms; int pg=-1; while(g_ms-t0<1000){run(5); if(scrollx()==466){pg=page();break;}}
  printf("50px quick swipe: page %d (expect 1), reached in %u ms\n",page(),g_ms-t0); run(300);
  swipe(300,100,12); run(600); printf("long slow swipe: page %d (expect 2)\n",page());
  swipe(150,200,3); run(600); printf("50px swipe right: page %d (expect 1)\n",page());
  tap(440); run(600); printf("tap right edge: page %d (expect 2)\n",page());
  tap(20); run(600); printf("tap left edge: page %d (expect 1)\n",page());
  tap(233); run(600); printf("tap centre: page %d (expect 1)\n",page());
  tap(20); run(600); tap(20); run(600); printf("left edge x2 from 1 (wraps): page %d (expect 4)\n",page());
  tap(440); run(600); printf("right edge from last (wraps): page %d (expect 0)\n",page());
  swipe(150,250,4); run(600); printf("swipe right on first page (no wrap): page %d (expect 0)\n",page());
  diag(300,220,6); run(600); printf("swipe starting vertically, then 80 px left: page %d (expect 1)\n",page());
  vdrag(233); run(600); printf("vertical drag: page %d (expect 1)\n",page());
  vdrag(30); run(600); printf("vertical drag at left edge: page %d (expect 1)\n",page());
  swipe(150,250,4); run(600);
  swipe(300,240,15); run(600); /* to page 1 (CO2, has a chart) */
  tap(233); run(300); swipey(300,240,333,15); run(600); printf("60px slow swipe on the chart band: page %d (expect 2)\n",page());
  tap(233); run(300); swipey(150,200,333,3); run(600); printf("50px swipe right on the chart band: page %d (expect 1)\n",page());
  swipe(150,250,4); run(600);
  /* fork.8: swipe-down panel */
  vdragy(233,100,120); run(400); printf("drag down from the top: panel %d (expect 1), page %d (expect 0)\n",ui_panel_is_open(),page());
  tap(440); run(400); printf("edge tap with the panel open: page %d (expect 0)\n",page());
  vdragy(233,330,-120); run(400); printf("swipe up on the panel: panel %d (expect 0)\n",ui_panel_is_open());
  vdragy(233,260,120); run(400); printf("drag down from the middle: panel %d (expect 0)\n",ui_panel_is_open());
  vdragy(233,100,20); run(400); printf("short drag down from the top: panel %d (expect 0)\n",ui_panel_is_open());
  /* fork.9: finger tracking. Half-way and released: it springs back. */
  vdragy(233,100,24); run(400); printf("drag down 24 px and release (springs back): panel %d (expect 0)\n",ui_panel_is_open());
  vdragy(233,100,36); run(400); printf("drag down 36 px and release (opens): panel %d (expect 1)\n",ui_panel_is_open());
  vdragy(233,330,-36); run(400); printf("drag the panel up 36 px (closes): panel %d (expect 0)\n",ui_panel_is_open());
  /* fork.9: clock mode */
  tapxy(233,81); run(300); printf("tap the clock: clock mode %d (expect 1)\n",ui_clock_is_on());
  tapxy(400,233); run(300); printf("tap in clock mode: clock mode %d (expect 0), page %d (expect 0)\n",ui_clock_is_on(),page());
  tapxy(233,81); run(300); vdragy(233,90,140); run(400);
  printf("drag down in clock mode: panel %d (expect 1), clock mode %d (expect 1)\n",ui_panel_is_open(),ui_clock_is_on());
  vdragy(233,330,-140); run(400); tapxy(233,300); run(300);
  printf("close panel, tap: panel %d (expect 0), clock mode %d (expect 0)\n",ui_panel_is_open(),ui_clock_is_on());
  /* fork.9: PM focus (page 2) */
  tap(440); run(300); tap(440); run(300);
  printf("on the PM page: page %d (expect 2), focus %d (expect 1)\n",page(),ui_debug_pm_focus());
  tapxy(233-112,233+75); run(300); printf("tap PM1.0: focus %d (expect 0), page %d (expect 2)\n",ui_debug_pm_focus(),page());
  tapxy(233-112,233+75); run(300); printf("tap PM1.0 again: focus %d (expect 0)\n",ui_debug_pm_focus());
  tapxy(233+112,233+90); run(300); printf("tap PM10: focus %d (expect 3)\n",ui_debug_pm_focus());
  tapxy(233,233-50); run(300); printf("tap the big PM2.5: focus %d (expect 1)\n",ui_debug_pm_focus());
  tap(20); run(300); tap(20); run(300);
  /* fork.9.1: clock mode on battery goes black after 3 min, a tap brings it back */
  { uint32_t idl; bool dim, idv;
    tapxy(233,81); run(300); ui_set_on_battery(true);
    for(int i=0;i<170;i++){run(1000);ui_tick_1s();} ui_idle_debug(&idl,&dim,&idv);
    printf("clock mode on battery, 170 s: dimmed %d (expect 0)\n",dim);
    for(int i=0;i<15;i++){run(1000);ui_tick_1s();} ui_idle_debug(&idl,&dim,&idv);
    printf("clock mode on battery, 185 s: dimmed %d (expect 1)\n",dim);
    tapxy(233,300); run(300); ui_tick_1s(); ui_idle_debug(&idl,&dim,&idv);
    printf("tap: dimmed %d (expect 0), clock mode %d (expect 1)\n",dim,ui_clock_is_on());
    ui_set_on_battery(false); tapxy(233,300); run(300);
    printf("tap again: clock mode %d (expect 0)\n",ui_clock_is_on()); }
  ui_set_alarm(true,"x"); tap(440); run(600); printf("edge tap while the alarm rings: page %d (expect 0)\n",page()); ui_set_alarm(false,"");
  
  return 0; }
