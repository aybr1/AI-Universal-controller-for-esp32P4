#include <string.h>

#include "app_ui.h"
#include "py/obj.h"
#include "py/runtime.h"

typedef struct {
    mp_obj_base_t base;
    int id;
} panel_widget_t;

static const mp_obj_type_t panel_widget_type;

static panel_widget_t *widget_new(int id)
{
    panel_widget_t *self = mp_obj_malloc(panel_widget_t, &panel_widget_type);
    self->id = id;
    return self;
}

static void check_result(esp_err_t ret)
{
    if (ret == ESP_OK) {
        return;
    }
    if (ret == ESP_ERR_NO_MEM) {
        mp_raise_msg(&mp_type_MemoryError, MP_ERROR_TEXT("panel widget or memory limit reached"));
    }
    mp_raise_msg_varg(&mp_type_RuntimeError, MP_ERROR_TEXT("panel operation failed: %s"), esp_err_to_name(ret));
}

static mp_obj_t panel_add(size_t n_args, const mp_obj_t *args)
{
    int id;
    const char *text = n_args == 2 ? mp_obj_str_get_str(args[1]) : "";
    check_result(app_ui_panel_add(mp_obj_get_int(args[0]), text, &id));
    return MP_OBJ_FROM_PTR(widget_new(id));
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(panel_add_obj, 1, 2, panel_add);

static mp_obj_t panel_clear(void)
{
    app_ui_panel_reset();
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_0(panel_clear_obj, panel_clear);

static mp_obj_t panel_poll(void)
{
    int id;
    int value;
    if (app_ui_panel_read_event(&id, &value) != ESP_OK) {
        return mp_const_none;
    }
    mp_obj_t tuple[2] = {MP_OBJ_NEW_SMALL_INT(id), MP_OBJ_NEW_SMALL_INT(value)};
    return mp_obj_new_tuple(2, tuple);
}
static MP_DEFINE_CONST_FUN_OBJ_0(panel_poll_obj, panel_poll);

static mp_obj_t widget_set_text(mp_obj_t self_in, mp_obj_t text)
{
    panel_widget_t *self = MP_OBJ_TO_PTR(self_in);
    check_result(app_ui_panel_set_text(self->id, mp_obj_str_get_str(text)));
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_2(widget_set_text_obj, widget_set_text);

static mp_obj_t widget_get_text(mp_obj_t self_in)
{
    panel_widget_t *self = MP_OBJ_TO_PTR(self_in);
    char *text = m_new(char, 8193);
    esp_err_t ret = app_ui_panel_get_text(self->id, text, 8193);
    if (ret != ESP_OK) {
        m_del(char, text, 8193);
        check_result(ret);
    }
    mp_obj_t result = mp_obj_new_str(text, strlen(text));
    m_del(char, text, 8193);
    return result;
}
static MP_DEFINE_CONST_FUN_OBJ_1(widget_get_text_obj, widget_get_text);

static mp_obj_t widget_set_value(mp_obj_t self_in, mp_obj_t value)
{
    panel_widget_t *self = MP_OBJ_TO_PTR(self_in);
    check_result(app_ui_panel_set_value(self->id, mp_obj_get_int(value)));
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_2(widget_set_value_obj, widget_set_value);

static mp_obj_t widget_get_value(mp_obj_t self_in)
{
    panel_widget_t *self = MP_OBJ_TO_PTR(self_in);
    int value;
    check_result(app_ui_panel_get_value(self->id, &value));
    return MP_OBJ_NEW_SMALL_INT(value);
}
static MP_DEFINE_CONST_FUN_OBJ_1(widget_get_value_obj, widget_get_value);

static mp_obj_t widget_id(mp_obj_t self_in)
{
    panel_widget_t *self = MP_OBJ_TO_PTR(self_in);
    return MP_OBJ_NEW_SMALL_INT(self->id);
}
static MP_DEFINE_CONST_FUN_OBJ_1(widget_id_obj, widget_id);

static const mp_rom_map_elem_t widget_locals_table[] = {
    { MP_ROM_QSTR(MP_QSTR_id), MP_ROM_PTR(&widget_id_obj) },
    { MP_ROM_QSTR(MP_QSTR_set_text), MP_ROM_PTR(&widget_set_text_obj) },
    { MP_ROM_QSTR(MP_QSTR_get_text), MP_ROM_PTR(&widget_get_text_obj) },
    { MP_ROM_QSTR(MP_QSTR_set_value), MP_ROM_PTR(&widget_set_value_obj) },
    { MP_ROM_QSTR(MP_QSTR_get_value), MP_ROM_PTR(&widget_get_value_obj) },
};
static MP_DEFINE_CONST_DICT(widget_locals, widget_locals_table);

static MP_DEFINE_CONST_OBJ_TYPE(
    panel_widget_type,
    MP_QSTR_Widget,
    MP_TYPE_FLAG_NONE,
    locals_dict, &widget_locals
);

static const mp_rom_map_elem_t panel_globals_table[] = {
    { MP_ROM_QSTR(MP_QSTR___name__), MP_ROM_QSTR(MP_QSTR_panel) },
    { MP_ROM_QSTR(MP_QSTR_LABEL), MP_OBJ_NEW_SMALL_INT(APP_PANEL_LABEL) },
    { MP_ROM_QSTR(MP_QSTR_BUTTON), MP_OBJ_NEW_SMALL_INT(APP_PANEL_BUTTON) },
    { MP_ROM_QSTR(MP_QSTR_SWITCH), MP_OBJ_NEW_SMALL_INT(APP_PANEL_SWITCH) },
    { MP_ROM_QSTR(MP_QSTR_SLIDER), MP_OBJ_NEW_SMALL_INT(APP_PANEL_SLIDER) },
    { MP_ROM_QSTR(MP_QSTR_INPUT), MP_OBJ_NEW_SMALL_INT(APP_PANEL_INPUT) },
    { MP_ROM_QSTR(MP_QSTR_DROPDOWN), MP_OBJ_NEW_SMALL_INT(APP_PANEL_DROPDOWN) },
    { MP_ROM_QSTR(MP_QSTR_PROGRESS), MP_OBJ_NEW_SMALL_INT(APP_PANEL_PROGRESS) },
    { MP_ROM_QSTR(MP_QSTR_LOG), MP_OBJ_NEW_SMALL_INT(APP_PANEL_LOG) },
    { MP_ROM_QSTR(MP_QSTR_add), MP_ROM_PTR(&panel_add_obj) },
    { MP_ROM_QSTR(MP_QSTR_clear), MP_ROM_PTR(&panel_clear_obj) },
    { MP_ROM_QSTR(MP_QSTR_poll), MP_ROM_PTR(&panel_poll_obj) },
};
static MP_DEFINE_CONST_DICT(panel_globals, panel_globals_table);

const mp_obj_module_t panel_module = {
    .base = {&mp_type_module},
    .globals = (mp_obj_dict_t *)&panel_globals,
};
MP_REGISTER_MODULE(MP_QSTR_panel, panel_module);
