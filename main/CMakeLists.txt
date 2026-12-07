idf_component_register(SRCS "main.c" "display.c" "motion.c" "face.c" "http_keepalive.c"
                       INCLUDE_DIRS "."
                       REQUIRES driver esp_timer vfs esp_wifi nvs_flash esp_netif esp_event
                       esp_http_client esp_websocket_client json mbedtls
                       EMBED_FILES "assets/ascii.bin"
                                   "assets/cjk_idx.bin"
                                   "assets/cjk_glyph.bin")
