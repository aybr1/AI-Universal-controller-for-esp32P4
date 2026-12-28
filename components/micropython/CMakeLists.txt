get_filename_component(MICROPY_DIR "${CMAKE_CURRENT_LIST_DIR}/../../third_party/micropython" ABSOLUTE)
set(MICROPY_PORT_DIR "${MICROPY_DIR}/ports/esp32")
set(MICROPY_BOARD_DIR "${CMAKE_CURRENT_LIST_DIR}/board")
set(MICROPY_BOARD "JC4880P443_CONTROLLER")
set(MICROPY_PY_TINYUSB OFF)
set(MICROPY_PY_BTREE OFF)
set(MICROPY_ROM_TEXT_COMPRESSION ON)

include(${MICROPY_DIR}/py/py.cmake)
if(NOT CMAKE_BUILD_EARLY_EXPANSION)
    include(${MICROPY_DIR}/py/usermod.cmake)
    include(${MICROPY_DIR}/extmod/extmod.cmake)
endif()

set(MICROPY_SOURCE_EXTMOD
    ${MICROPY_DIR}/shared/libc/abort_.c
    ${MICROPY_DIR}/shared/libc/printf.c
    ${MICROPY_DIR}/extmod/modjson.c
    ${MICROPY_DIR}/extmod/modos.c
    ${MICROPY_DIR}/extmod/modplatform.c
    ${MICROPY_DIR}/extmod/modrandom.c
    ${MICROPY_DIR}/extmod/modtime.c
    ${MICROPY_DIR}/extmod/os_dupterm.c
    ${MICROPY_DIR}/extmod/vfs.c
    ${MICROPY_DIR}/extmod/vfs_posix.c
    ${MICROPY_DIR}/extmod/vfs_posix_file.c
    ${MICROPY_DIR}/extmod/vfs_reader.c
)

list(APPEND MICROPY_QSTRDEFS_PORT ${MICROPY_PORT_DIR}/qstrdefsport.h)
list(APPEND MICROPY_SOURCE_SHARED
    ${MICROPY_DIR}/shared/readline/readline.c
    ${MICROPY_DIR}/shared/timeutils/timeutils.c
    ${MICROPY_DIR}/shared/runtime/interrupt_char.c
    ${MICROPY_DIR}/shared/runtime/stdout_helpers.c
    ${MICROPY_DIR}/shared/runtime/sys_stdio_mphal.c
    ${MICROPY_DIR}/shared/runtime/pyexec.c
)
list(APPEND MICROPY_SOURCE_LIB
    ${MICROPY_DIR}/shared/runtime/gchelper_native.c
    ${MICROPY_DIR}/shared/runtime/gchelper_rv32i.s
)
list(APPEND MICROPY_SOURCE_PORT
    ${MICROPY_PORT_DIR}/gccollect.c
    ${MICROPY_PORT_DIR}/help.c
    ${MICROPY_PORT_DIR}/modtime.c
    ${MICROPY_PORT_DIR}/mpthreadport.c
)
list(APPEND MICROPY_SOURCE_BOARD
    ${CMAKE_CURRENT_LIST_DIR}/mphalport.c
    ${CMAKE_CURRENT_LIST_DIR}/modcontroller.c
    ${CMAKE_CURRENT_LIST_DIR}/modpanel.c
    ${CMAKE_CURRENT_LIST_DIR}/modtraceback.c
    ${CMAKE_CURRENT_LIST_DIR}/runtime.c
    ${CMAKE_CURRENT_LIST_DIR}/../cloud/modai.c
)
list(APPEND MICROPY_SOURCE_QSTR
    ${MICROPY_SOURCE_PY}
    ${MICROPY_SOURCE_EXTMOD}
    ${MICROPY_SOURCE_USERMOD}
    ${MICROPY_SOURCE_SHARED}
    ${MICROPY_SOURCE_LIB}
    ${MICROPY_SOURCE_PORT}
    ${MICROPY_SOURCE_BOARD}
    ${CMAKE_CURRENT_LIST_DIR}/../cloud/modai.c
)

idf_component_register(
    SRCS
        ${MICROPY_SOURCE_PY}
        ${MICROPY_SOURCE_EXTMOD}
        ${MICROPY_SOURCE_SHARED}
        ${MICROPY_SOURCE_LIB}
        ${MICROPY_SOURCE_PORT}
        ${MICROPY_SOURCE_BOARD}
    INCLUDE_DIRS
        ${MICROPY_INC_CORE}
        ${MICROPY_INC_USERMOD}
        ${MICROPY_PORT_DIR}
        ${MICROPY_BOARD_DIR}
        ${CMAKE_CURRENT_LIST_DIR}/include
        ${CMAKE_CURRENT_LIST_DIR}/../cloud/include
        ${CMAKE_BINARY_DIR}
    REQUIRES
        app_ui
        board_jc4880p443
        cjson
        driver
        esp_driver_gpio
        esp_driver_i2c
        esp_driver_ledc
        esp_driver_uart
        esp_driver_spi
        esp_adc
        esp_common
        esp_hw_support
        esp_mm
        esp_psram
        esp_system
        esp_timer
        fatfs
        freertos
        heap
        log
        vfs
        workspace
)
set(MICROPY_TARGET ${COMPONENT_TARGET})
target_link_libraries(${MICROPY_TARGET} usermod)
target_compile_options(${MICROPY_TARGET} PUBLIC
    ${MICROPY_COMPILE_COMPONENT}
    -Wno-clobbered
    -Wno-deprecated-declarations
    -Wno-missing-field-initializers
)
foreach(comp ${__COMPONENT_NAMES_RESOLVED})
    micropy_gather_target_properties(__idf_${comp})
    micropy_gather_target_properties(${comp})
endforeach()
list(APPEND MICROPY_CPP_DEF_EXTRA "ESP_PLATFORM")
list(APPEND MICROPY_CPP_INC_EXTRA "${CMAKE_CURRENT_LIST_DIR}/../cloud/include")
list(APPEND MICROPY_CPP_INC_EXTRA "${CMAKE_CURRENT_LIST_DIR}/../app_ui/include")
list(APPEND MICROPY_CPP_INC_EXTRA "${CMAKE_CURRENT_LIST_DIR}/../../managed_components/espressif__cjson/cJSON")
include(${MICROPY_DIR}/py/mkrules.cmake)
