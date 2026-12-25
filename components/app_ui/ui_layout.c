#include "ui_layout.h"

static int s_width = 480;
static int s_height = 800;
static int s_left;
static int s_top;
static int s_right;
static int s_bottom;

void ui_layout_init(lv_display_t *display)
{
    if (display) {
        s_width = lv_display_get_horizontal_resolution(display);
        s_height = lv_display_get_vertical_resolution(display);
    }
}

void ui_layout_set_insets(int left, int top, int right, int bottom)
{
    s_left = left;
    s_top = top;
    s_right = right;
    s_bottom = bottom;
}

static int scale_value(int value)
{
    int x = (s_width - s_left - s_right) * 1000 / 480;
    int y = (s_height - s_top - s_bottom) * 1000 / 800;
    int scale = x < y ? x : y;
    return value * scale / 1000;
}

void ui_obj_set_size(lv_obj_t *obj, int width, int height)
{
    int w = scale_value(width);
    int h = scale_value(height);
    lv_obj_set_size(obj, w > 0 ? w : 1, h > 0 ? h : 1);
}

void ui_obj_set_pos(lv_obj_t *obj, int x, int y)
{
    lv_obj_set_pos(obj, s_left + scale_value(x), s_top + scale_value(y));
}

int ui_layout_width(void)
{
    return s_width - s_left - s_right;
}

int ui_layout_height(void)
{
    return s_height - s_top - s_bottom;
}
