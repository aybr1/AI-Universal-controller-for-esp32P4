set(RESOURCE_BUNDLE "${CMAKE_BINARY_DIR}/resource_bundle.bin")
idf_component_register(
    SRCS "app_main.c" "c6_update.c" "resource_installer.c" "provisioning.c"
    INCLUDE_DIRS "."
    EMBED_FILES "${CMAKE_CURRENT_LIST_DIR}/../c6/build/network_adapter.bin" "${RESOURCE_BUNDLE}"
    REQUIRES board_jc4880p443 app_ui cloud cjson micropython workspace esp_driver_usb_serial_jtag esp_hosted esp_lvgl_port lvgl nvs_flash esp_psram freertos
)

file(GLOB_RECURSE RESOURCE_FILES CONFIGURE_DEPENDS "${CMAKE_CURRENT_LIST_DIR}/../resources/sdcard/*")
add_custom_command(
    OUTPUT "${RESOURCE_BUNDLE}"
    COMMAND python3 "${CMAKE_CURRENT_LIST_DIR}/../tools/build_resource_bundle.py"
            "${CMAKE_CURRENT_LIST_DIR}/../resources/sdcard" "${RESOURCE_BUNDLE}"
    DEPENDS "${CMAKE_CURRENT_LIST_DIR}/../tools/build_resource_bundle.py" ${RESOURCE_FILES}
)
add_custom_target(resource_bundle ALL DEPENDS "${RESOURCE_BUNDLE}")
add_dependencies(${COMPONENT_LIB} resource_bundle)
