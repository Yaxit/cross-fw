set(srcs
    "app_main.cpp"
    "audio_capture.c"
    "audio_dsp.c"
    "feature_fifo.c"
    "mfcc_self_test.c"
    "mfcc_extractor.c"
    "model_inference.cpp")

set(requires
    esp-dl
    esp-dsp
    esp_driver_gpio
    esp_driver_i2s
    led_display
    cross_fx)

option(HOTWORD_MFCC_SELF_TEST "Force MFCC self-test mode for this build" OFF)

idf_build_get_property(component_targets __COMPONENT_TARGETS)
if ("___idf_espressif__esp-dl" IN_LIST component_targets)
   idf_component_get_property(espdl_dir espressif__esp-dl COMPONENT_DIR)
elseif("___idf_esp-dl" IN_LIST component_targets)
   idf_component_get_property(espdl_dir esp-dl COMPONENT_DIR)
endif()
set(cmake_dir ${espdl_dir}/fbs_loader/cmake)
include(${cmake_dir}/utilities.cmake)
set(embed_files ${CMAKE_CURRENT_LIST_DIR}/../keyword_detector.espdl)

idf_component_register(SRCS ${srcs}
                       INCLUDE_DIRS "."
                       REQUIRES ${requires})

if(HOTWORD_MFCC_SELF_TEST)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE HOTWORD_MFCC_SELF_TEST_OVERRIDE=1)
endif()

target_add_aligned_binary_data(${COMPONENT_LIB} ${embed_files} BINARY)
