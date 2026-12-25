#pragma once

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

void ui_layout_init(lv_display_t *display);
void ui_layout_set_insets(int left, int top, int right, int bottom);
void ui_obj_set_size(lv_obj_t *obj, int width, int height);
void ui_obj_set_pos(lv_obj_t *obj, int x, int y);
int ui_layout_width(void);
int ui_layout_height(void);

#ifdef __cplusplus
}
#endif
