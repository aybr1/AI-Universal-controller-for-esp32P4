idf_component_register(
    SRCS "workspace.c"
    INCLUDE_DIRS "include"
    REQUIRES board_jc4880p443 micropython fatfs cjson
)
