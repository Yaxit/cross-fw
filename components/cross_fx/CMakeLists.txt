idf_component_register(
    SRCS "cross_fx.cpp" "cross_fx_geometry.cpp"
    INCLUDE_DIRS "include"
    REQUIRES led_display
    PRIV_REQUIRES fastled_port freertos esp_timer
)

if(NOT CMAKE_BUILD_EARLY_EXPANSION)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE
        LOG_LOCAL_LEVEL=${CONFIG_CROSS_FX_LOG_LEVEL})
    # cross_fx.cpp includes FastLED.h, which isn't warning-clean under IDF
    # (same reasoning as led_display).
    target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-error)
endif()
