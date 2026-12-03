set(gti_audio_assets)
foreach(asset IN ITEMS "startup.pcm" "assets/warm_alert.ulaw" "assets/high_alert.ulaw")
    get_filename_component(name "${asset}" NAME)
    if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/local_media/${name}")
        list(APPEND gti_audio_assets "local_media/${name}")
    else()
        list(APPEND gti_audio_assets "${asset}")
    endif()
endforeach()

idf_component_register(SRCS "app_main.cpp" "ble_link.cpp" "companion.cpp" "recorder.cpp" "dashboard.cpp" "dashboard_art.cpp" "dashboard_boot.cpp" "dashboard_main.cpp" "dashboard_pages.cpp" "dashboard_info.cpp" "dashboard_tpms.cpp" "dashboard_setup.cpp" "dashboard_assistant.cpp" "sound.cpp" "voice.cpp" "assistant_assets.cpp" "fonts/gti_digits_84.c" "fonts/gti_digits_96.c" "fonts/gti_digits_48.c" "../core/protocol.cpp" "../core/engine.cpp" "../core/elm.cpp"
 EMBED_FILES ${gti_audio_assets}
 INCLUDE_DIRS "." "../core"
 REQUIRES bt nvs_flash esp_timer esp_system esp_partition spi_flash spiffs esp_driver_usb_serial_jtag esp_driver_i2s)
target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_17)
target_compile_definitions(${COMPONENT_LIB} PRIVATE LV_LVGL_H_INCLUDE_SIMPLE=1)
