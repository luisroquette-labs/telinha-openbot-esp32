if(NOT EXISTS "${CMAKE_CURRENT_LIST_DIR}/certs/ca.pem")
    message(FATAL_ERROR "main/certs/ca.pem missing: run `python -m bridge_openbot certs` in ../ponte, then copy ~/Library/Application Support/bridge-openbot/ca.pem here")
endif()
idf_component_register(
    SRCS "main.c" "diag.c" "reqset.c" "drafts.c" "inbox.c" "ws_frame.c" "timeutil.c" "idset.c" "kb_ptbr.c" "provision_rules.c" "ui_layout.c" "power.c" "fw_version.c" "ota.c" "panel_logic.c" "finished.c" "wifi_switch.c" "settings.c" "ui_settings.c" "board.c" "ch32v003_exio.c" "provision.c" "net.c" "avatar_cache.c" "backoff.c"
         "desk_model.c" "ui.c" "ui_sheet.c" "anim_cache.c" "lv_mem_psram.c"
         "fonts/inter_17.c" "fonts/inter_18.c" "fonts/inter_20_medium.c" "fonts/inter_20_semibold.c"
         "fonts/inter_31_semibold.c" "fonts/inter_24_semibold.c" "fonts/inter_44_semibold.c" "fonts/inter_34_bold.c"
    INCLUDE_DIRS "."
    EMBED_TXTFILES "certs/ca.pem"
    WHOLE_ARCHIVE
    REQUIRES esp_lcd esp_driver_i2c esp_driver_gpio esp_driver_uart esp_timer nvs_flash app_update esp_http_client mbedtls
             esp_wifi esp_event esp_netif esp_psram espcoredump)
target_compile_definitions(${COMPONENT_LIB} PRIVATE LV_LVGL_H_INCLUDE_SIMPLE)
if(DESK_TEST_IDLE)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE DESK_TEST_IDLE)
endif()
if(DESK_TEST_NO_SNAPSHOT)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE DESK_TEST_NO_SNAPSHOT)
endif()
