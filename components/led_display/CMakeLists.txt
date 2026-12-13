idf_component_register(
    SRCS "led_display.cpp"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES fastled_port freertos esp_driver_gpio
)

if(NOT CMAKE_BUILD_EARLY_EXPANSION)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE
        LOG_LOCAL_LEVEL=${CONFIG_LED_DISPLAY_LOG_LEVEL})
    # FastLED's headers are not warning-clean under ESP-IDF's -Werror=all.
    target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-error)
endif()
