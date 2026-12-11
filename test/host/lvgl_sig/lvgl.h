#pragma once
// Signature-level stand-in for LVGL 9.2, only to type-check ui.c on a host.
#include <stdint.h>
#include <stdbool.h>
typedef struct lv_obj_t lv_obj_t; typedef struct lv_event_t lv_event_t; typedef struct lv_display_t lv_display_t;
typedef struct { const void *p; const struct lv_font_t_ *fallback_dummy; const void *fallback; } lv_font_t;
typedef struct { uint8_t blue, green, red; } lv_color_t;
typedef uint32_t lv_part_t; typedef uint32_t lv_style_selector_t; typedef uint8_t lv_opa_t; typedef int32_t lv_coord_t;
typedef struct { lv_color_t color; } lv_chart_series_t;
typedef enum { LV_CHART_AXIS_PRIMARY_Y=0, LV_CHART_AXIS_SECONDARY_Y=1 } lv_chart_axis_t;
typedef enum { LV_CHART_TYPE_LINE=1 } lv_chart_type_t; typedef enum { LV_CHART_UPDATE_MODE_SHIFT=0 } lv_chart_update_mode_t;
typedef enum { LV_ALIGN_CENTER=9, LV_ALIGN_BOTTOM_MID=5, LV_ALIGN_OUT_BOTTOM_MID=15, LV_ALIGN_OUT_LEFT_MID=17, LV_ALIGN_RIGHT_MID=8 } lv_align_t;
typedef enum { LV_ANIM_OFF=0, LV_ANIM_ON=1 } lv_anim_enable_t; typedef enum { LV_DIR_HOR=3 } lv_dir_t;
typedef enum { LV_EVENT_PRESSED=1, LV_EVENT_PRESSING=2, LV_EVENT_CLICKED=7, LV_EVENT_RELEASED=8, LV_EVENT_SCROLL_BEGIN=10, LV_EVENT_SCROLL_END=11, LV_EVENT_SCROLL_THROW_BEGIN=12, LV_EVENT_VALUE_CHANGED=35 } lv_event_code_t;
typedef enum { LV_OBJ_FLAG_HIDDEN=1, LV_OBJ_FLAG_CLICKABLE=2, LV_OBJ_FLAG_SCROLLABLE=16 } lv_obj_flag_t;
typedef enum { LV_SCROLLBAR_MODE_OFF=0 } lv_scrollbar_mode_t; typedef enum { LV_TEXT_ALIGN_CENTER=2 } lv_text_align_t;
#define LV_PART_MAIN 0x000000u
#define LV_PART_INDICATOR 0x020000u
#define LV_PART_KNOB 0x030000u
#define LV_PART_ITEMS 0x050000u
#define LV_OPA_COVER 255
#define LV_OPA_60 153
#define LV_OPA_TRANSP 0
#define LV_CHART_POINT_NONE INT32_MAX
#define LV_SYMBOL_BATTERY_FULL "\xEF\x89\x80"
#define LV_SYMBOL_BATTERY_3 "\xEF\x89\x81"
#define LV_SYMBOL_BATTERY_2 "\xEF\x89\x82"
#define LV_SYMBOL_BATTERY_1 "\xEF\x89\x83"
#define LV_SYMBOL_BATTERY_EMPTY "\xEF\x89\x84"
#define LV_SYMBOL_CHARGE "\xEF\x83\xA7"
#define LV_SYMBOL_USB "\xEF\x8a\x87"
typedef void (*lv_event_cb_t)(lv_event_t*);
lv_color_t lv_color_hex(uint32_t c);
lv_obj_t *lv_arc_create(lv_obj_t*); void lv_arc_set_bg_angles(lv_obj_t*,int32_t,int32_t); void lv_arc_set_range(lv_obj_t*,int32_t,int32_t);
void lv_arc_set_rotation(lv_obj_t*,int32_t); void lv_arc_set_value(lv_obj_t*,int32_t);
lv_chart_series_t *lv_chart_add_series(lv_obj_t*,lv_color_t,lv_chart_axis_t); lv_obj_t *lv_chart_create(lv_obj_t*);
void lv_chart_set_div_line_count(lv_obj_t*,uint32_t,uint32_t); void lv_chart_set_point_count(lv_obj_t*,uint32_t);
void lv_chart_set_range(lv_obj_t*,lv_chart_axis_t,int32_t,int32_t); void lv_chart_set_type(lv_obj_t*,lv_chart_type_t);
void lv_chart_set_update_mode(lv_obj_t*,lv_chart_update_mode_t); void lv_chart_set_value_by_id(lv_obj_t*,lv_chart_series_t*,uint32_t,int32_t);
uint32_t lv_display_get_inactive_time(lv_display_t*); void lv_display_trigger_activity(lv_display_t*);
lv_obj_t *lv_label_create(lv_obj_t*); char *lv_label_get_text(const lv_obj_t*); void lv_label_set_text(lv_obj_t*,const char*);
lv_obj_t *lv_layer_top(void); void *lv_obj_add_event_cb(lv_obj_t*,lv_event_cb_t,lv_event_code_t,void*);
void lv_obj_add_flag(lv_obj_t*,lv_obj_flag_t); void lv_obj_remove_flag(lv_obj_t*,lv_obj_flag_t); bool lv_obj_has_flag(const lv_obj_t*,lv_obj_flag_t); lv_obj_t *lv_obj_get_parent(const lv_obj_t*);
void lv_obj_align(lv_obj_t*,lv_align_t,int32_t,int32_t); void lv_obj_align_to(lv_obj_t*,const lv_obj_t*,lv_align_t,int32_t,int32_t);
void lv_obj_center(lv_obj_t*); lv_obj_t *lv_obj_create(lv_obj_t*); lv_obj_t *lv_obj_get_child(const lv_obj_t*,int32_t);
lv_color_t lv_obj_get_style_arc_color(const lv_obj_t*,lv_part_t); lv_color_t lv_obj_get_style_text_color(const lv_obj_t*,lv_part_t);
void lv_obj_remove_style(lv_obj_t*,void*,lv_style_selector_t); void lv_obj_remove_style_all(lv_obj_t*);
void lv_obj_set_scrollbar_mode(lv_obj_t*,lv_scrollbar_mode_t); void lv_obj_set_size(lv_obj_t*,int32_t,int32_t);
#define S(n,t) void lv_obj_set_style_##n(lv_obj_t*,t,lv_style_selector_t);
S(arc_color,lv_color_t) S(arc_rounded,bool) S(arc_width,int32_t) S(bg_color,lv_color_t) S(bg_opa,lv_opa_t) S(border_width,int32_t)
S(height,int32_t) S(line_color,lv_color_t) S(line_width,int32_t) S(pad_all,int32_t) S(pad_bottom,int32_t) S(pad_hor,int32_t)
S(pad_left,int32_t) S(pad_right,int32_t) S(pad_top,int32_t) S(radius,int32_t) S(text_align,lv_text_align_t) S(text_color,lv_color_t)
S(text_font,const lv_font_t*) S(width,int32_t)
#undef S
typedef enum { LV_FLEX_FLOW_ROW=0 } lv_flex_flow_t;
typedef enum { LV_FLEX_ALIGN_START=0, LV_FLEX_ALIGN_END=1, LV_FLEX_ALIGN_CENTER=2 } lv_flex_align_t;
#define LV_SIZE_CONTENT 2001
void lv_obj_set_flex_flow(lv_obj_t*,lv_flex_flow_t);
void lv_obj_set_flex_align(lv_obj_t*,lv_flex_align_t,lv_flex_align_t,lv_flex_align_t);
void lv_obj_set_style_pad_column(lv_obj_t*,int32_t,lv_style_selector_t);
// fork.7 (LVGL 9.5: lv_area.h, lv_indev.h, lv_anim.h, lv_event.h)
typedef struct { int32_t x; int32_t y; } lv_point_t;
typedef struct _lv_indev_t lv_indev_t;
typedef enum { LV_INDEV_STATE_RELEASED=0, LV_INDEV_STATE_PRESSED=1 } lv_indev_state_t;
lv_indev_t *lv_indev_active(void);
void lv_indev_get_point(const lv_indev_t*,lv_point_t*);
lv_indev_state_t lv_indev_get_state(const lv_indev_t*);
typedef struct { void *var; int32_t start_value; int32_t current_value; int32_t end_value; int32_t duration; } lv_anim_t;
void lv_anim_set_duration(lv_anim_t*,uint32_t);
void *lv_event_get_param(lv_event_t*);
lv_obj_t *lv_screen_active(void); lv_obj_t *lv_tileview_add_tile(lv_obj_t*,uint8_t,uint8_t,lv_dir_t); lv_obj_t *lv_tileview_create(lv_obj_t*);
lv_obj_t *lv_tileview_get_tile_active(lv_obj_t*); void lv_tileview_set_tile_by_index(lv_obj_t*,uint32_t,uint32_t,lv_anim_enable_t);
uint32_t lv_tick_get(void);
/* fork.8: swipe-down panel */
enum { LV_STATE_PRESSED = 0x0020 };
typedef enum { LV_LABEL_LONG_MODE_WRAP, LV_LABEL_LONG_MODE_DOTS } lv_label_long_mode_t;
typedef void (*lv_anim_exec_xcb_t)(void*,int32_t); typedef int32_t (*lv_anim_path_cb_t)(const lv_anim_t*);
typedef void (*lv_anim_completed_cb_t)(lv_anim_t*);
void lv_anim_init(lv_anim_t*); void lv_anim_set_var(lv_anim_t*,void*); void lv_anim_set_exec_cb(lv_anim_t*,lv_anim_exec_xcb_t);
void lv_anim_set_values(lv_anim_t*,int32_t,int32_t); void lv_anim_set_path_cb(lv_anim_t*,lv_anim_path_cb_t);
void lv_anim_set_completed_cb(lv_anim_t*,lv_anim_completed_cb_t); lv_anim_t *lv_anim_start(const lv_anim_t*);
bool lv_anim_delete(void*,lv_anim_exec_xcb_t); int32_t lv_anim_path_ease_out(const lv_anim_t*);
lv_obj_t *lv_button_create(lv_obj_t*); lv_obj_t *lv_slider_create(lv_obj_t*);
void lv_slider_set_range(lv_obj_t*,int32_t,int32_t); void lv_slider_set_value(lv_obj_t*,int32_t,lv_anim_enable_t); int32_t lv_slider_get_value(const lv_obj_t*);
lv_event_code_t lv_event_get_code(lv_event_t*); void lv_label_set_long_mode(lv_obj_t*,lv_label_long_mode_t);
int32_t lv_obj_get_scroll_x(const lv_obj_t*); int32_t lv_obj_get_y(const lv_obj_t*); void lv_obj_set_y(lv_obj_t*,int32_t);
void lv_obj_set_width(lv_obj_t*,int32_t); void lv_obj_set_ext_click_area(lv_obj_t*,int32_t); uint32_t lv_tick_elaps(uint32_t);
void lv_obj_set_style_shadow_width(lv_obj_t*,int32_t,lv_style_selector_t); void lv_obj_set_style_text_line_space(lv_obj_t*,int32_t,lv_style_selector_t);
/* fork.8.1: backdrop blur */
void lv_obj_set_style_blur_radius(lv_obj_t*,int32_t,lv_style_selector_t); void lv_obj_set_style_blur_backdrop(lv_obj_t*,bool,lv_style_selector_t);
/* fork.9: clock mode, PM focus, finger tracking, backdrop */
typedef struct { int32_t x1, y1, x2, y2; } lv_area_t;
#define LV_MIN(a,b) ((a)<(b)?(a):(b))
void lv_chart_refresh(lv_obj_t*); void lv_chart_set_series_color(lv_obj_t*,lv_chart_series_t*,lv_color_t);
void *lv_event_get_target(lv_event_t*); lv_obj_t *lv_image_create(lv_obj_t*);
void lv_obj_get_coords(const lv_obj_t*,lv_area_t*); void lv_obj_set_pos(lv_obj_t*,int32_t,int32_t);
/* fork.9.1 */
#define LV_STDLIB_BUILTIN 0
#define LV_STDLIB_CLIB 1
#ifndef LV_USE_STDLIB_MALLOC
#define LV_USE_STDLIB_MALLOC LV_STDLIB_CLIB
#endif
