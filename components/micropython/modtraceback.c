#include "py/obj.h"
#include "py/stream.h"
#include "py/runtime.h"

static mp_obj_t traceback_print_exception(size_t n_args, const mp_obj_t *args)
{
    if (!mp_obj_is_exception_instance(args[0])) {
        mp_raise_TypeError(MP_ERROR_TEXT("exception instance required"));
    }
    if (n_args == 2) {
        mp_get_stream_raise(args[1], MP_STREAM_OP_WRITE);
        mp_print_t print = {MP_OBJ_TO_PTR(args[1]), mp_stream_write_adaptor};
        mp_obj_print_exception(&print, args[0]);
    } else {
        mp_obj_print_exception(&mp_plat_print, args[0]);
    }
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(traceback_print_exception_obj, 1, 2, traceback_print_exception);

static const mp_rom_map_elem_t traceback_module_globals_table[] = {
    {MP_ROM_QSTR(MP_QSTR___name__), MP_ROM_QSTR(MP_QSTR_traceback)},
    {MP_ROM_QSTR(MP_QSTR_print_exception), MP_ROM_PTR(&traceback_print_exception_obj)},
};
static MP_DEFINE_CONST_DICT(traceback_module_globals, traceback_module_globals_table);

const mp_obj_module_t traceback_user_cmodule = {
    .base = {&mp_type_module},
    .globals = (mp_obj_dict_t *)&traceback_module_globals,
};
MP_REGISTER_MODULE(MP_QSTR_traceback, traceback_user_cmodule);
