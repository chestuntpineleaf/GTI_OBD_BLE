idf_component_register(SRCS "app_main.cpp" "ble_link.cpp" "companion.cpp" "recorder.cpp" "dashboard.cpp" "dashboard_main.cpp" "dashboard_pages.cpp" "dashboard_info.cpp" "dashboard_tpms.cpp" "dashboard_setup.cpp" "sound.cpp" "fonts/gti_digits_84.c" "../core/protocol.cpp" "../core/engine.cpp" "../core/elm.cpp"
 INCLUDE_DIRS "." "../core"
 REQUIRES bt nvs_flash esp_timer esp_system esp_partition spi_flash spiffs esp_driver_usb_serial_jtag esp_driver_i2s)
target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_17)
target_compile_definitions(${COMPONENT_LIB} PRIVATE LV_LVGL_H_INCLUDE_SIMPLE=1)
