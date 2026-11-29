if(IDF_TARGET STREQUAL "linux")
    idf_component_register(SRCS "src/board_setup_host.c" "src/board_setup_form.c" "src/board_setup_settings.c"
                           INCLUDE_DIRS "include" PRIV_INCLUDE_DIRS "src" PRIV_REQUIRES nvs_flash)
    return()
endif()
if(NOT CMAKE_BUILD_EARLY_EXPANSION AND NOT CONFIG_BOARD_SETUP_BLE)
    message(FATAL_ERROR "board-setup takes the network over BLE, and ${IDF_TARGET} has none")
endif()
idf_component_register(SRCS "src/board_setup.c" "src/board_setup_phone.c" "src/board_setup_qr.c"
                            "src/board_setup_form.c" "src/board_setup_settings.c" "src/board_setup_page.c" "src/board_setup_screen.c" "src/qrcodegen/qrcodegen.c"
                       INCLUDE_DIRS "include"
                       PRIV_INCLUDE_DIRS "src"
                       PRIV_REQUIRES bt esp_event esp_http_server esp_netif esp_timer esp_wifi nvs_flash pthread)
if(NOT CMAKE_BUILD_EARLY_EXPANSION AND NOT CONFIG_BT_NIMBLE_ENABLED)
    message(WARNING "board-setup: CONFIG_BT_NIMBLE_ENABLED=y in sdkconfig.defaults takes less flash and RAM than Bluedroid")
endif()
