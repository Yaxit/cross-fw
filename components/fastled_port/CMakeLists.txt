# FastLED is vendored as a git submodule in components/FastLED. Its own
# CMakeLists.txt requires arduino-esp32 so it is excluded from the build (see
# top-level CMakeLists.txt) and compiled here instead, as a plain ESP-IDF
# component. FastLED is built from its "unity" files in src/fl/build/.
set(FASTLED_ROOT ${CMAKE_CURRENT_LIST_DIR}/../FastLED)

file(GLOB FASTLED_SRCS ${FASTLED_ROOT}/src/fl/build/*.cpp)

# Modules not needed, plus the all-platforms unity file that is
# replaced by fastled_platforms.cpp.
list(FILTER FASTLED_SRCS EXCLUDE REGEX "fl\\.(audio|codec|video|test|net\\.ota|remote|log)\\+\\.cpp$|platforms\\+\\.cpp$")
list(APPEND FASTLED_SRCS ${CMAKE_CURRENT_LIST_DIR}/fastled_platforms.cpp
                         ${CMAKE_CURRENT_LIST_DIR}/fastled_log.cpp)

idf_component_register(
    SRCS ${FASTLED_SRCS}
    INCLUDE_DIRS ${FASTLED_ROOT}/src
    REQUIRES esp_driver_gpio esp_driver_ledc esp_driver_uart esp_driver_i2s esp_driver_rmt
             esp_driver_spi esp_driver_mcpwm esp_driver_gptimer esp_driver_usb_serial_jtag
             esp_driver_i2c esp_adc esp_http_server esp_wifi esp_netif esp_lcd
             esp_mm app_update esp_timer esp_rom esp_hw_support soc
)

if(NOT CMAKE_BUILD_EARLY_EXPANSION)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE
        LOG_LOCAL_LEVEL=${CONFIG_FASTLED_PORT_LOG_LEVEL})
    if(CONFIG_FASTLED_PORT_LOG_LEVEL GREATER_EQUAL 2)
        set(FASTLED_LOG_LEVEL 2)
    elseif(CONFIG_FASTLED_PORT_LOG_LEVEL EQUAL 1)
        set(FASTLED_LOG_LEVEL 1)
    else()
        set(FASTLED_LOG_LEVEL 0)
    endif()

    # Normally provided by the Arduino core.
    target_compile_definitions(${COMPONENT_LIB} PUBLIC ESP32
        F_CPU=${CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ}000000UL
        FASTLED_NO_PINMAP FL_LOG_LEVEL=${FASTLED_LOG_LEVEL}) # no Arduino digitalPinToPort()
    if(CONFIG_FASTLED_PORT_LOG_LEVEL LESS 4)
        target_compile_definitions(${COMPONENT_LIB} PUBLIC FASTLED_DISABLE_DBG=1)
    endif()
    # FastLED 3.10.8 expects soc_caps macros that IDF 6 moved into the HAL.
    # These are needed for RMT driver support on all ESP32 variants.
    target_compile_definitions(${COMPONENT_LIB} PRIVATE
        SOC_RMT_TX_CANDIDATES_PER_GROUP=2 SOC_RMT_RX_CANDIDATES_PER_GROUP=2)
    # fastpin_esp32.h uses GPIO_OUT_REG & co. without including them (the Arduino core did).
    target_compile_options(${COMPONENT_LIB} PUBLIC
        "$<$<COMPILE_LANGUAGE:CXX>:SHELL:-include soc/gpio_reg.h>"
        "$<$<COMPILE_LANGUAGE:CXX>:SHELL:-include ${CMAKE_CURRENT_LIST_DIR}/fastled_log_config.h>")
    # Third-party code: keep its warnings, but don't fail our build on them.
    target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-error)
endif()
