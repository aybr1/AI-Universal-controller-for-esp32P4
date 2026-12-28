idf_component_register(
    SRCS "cloud_config.c" "cloud_client.c" "agent.c" "session.c"
    INCLUDE_DIRS "include"
    REQUIRES board_jc4880p443 micropython workspace esp_http_client mbedtls cjson
    EMBED_TXTFILES "AGENT_MICROPYTHON.md"
)
