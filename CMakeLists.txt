if(IDF_TARGET STREQUAL "linux")
    idf_component_register(SRCS "src/board_setup_host.c" "src/board_setup_form.c" "src/board_setup_settings.c"
                           INCLUDE_DIRS "include" PRIV_INCLUDE_DIRS "src" PRIV_REQUIRES nvs_flash)
    return()
endif()
set(srcs "src/board_setup.c" "src/board_setup_qr.c" "src/board_setup_form.c" "src/board_setup_settings.c" "src/board_setup_http.c"
         "src/board_setup_page.c" "src/board_setup_portal_text.c" "src/board_setup_screen.c" "src/qrcodegen/qrcodegen.c")
set(requires esp_event esp_http_server esp_netif esp_timer esp_wifi nvs_flash pthread)
# the way of the setup, chosen in menuconfig: only its own files and components are built in
if(CONFIG_BOARD_SETUP_BLE)
    list(APPEND srcs "src/board_setup_phone.c")
    list(APPEND requires bt network_provisioning)
endif()
if(CONFIG_BOARD_SETUP_BY_AP)
    list(APPEND srcs "src/board_setup_portal.c")
    list(APPEND requires lwip)
endif()
idf_component_register(SRCS ${srcs}
                       INCLUDE_DIRS "include"
                       PRIV_INCLUDE_DIRS "src"
                       PRIV_REQUIRES ${requires})
if(NOT CMAKE_BUILD_EARLY_EXPANSION AND CONFIG_BOARD_SETUP_BLE AND NOT CONFIG_BT_NIMBLE_ENABLED)
    message(WARNING "board-setup: CONFIG_BT_NIMBLE_ENABLED=y in sdkconfig.defaults takes less flash and RAM than Bluedroid")
endif()
