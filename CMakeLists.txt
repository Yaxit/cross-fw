# The following five lines of boilerplate have to be in your project's
# CMakeLists in this exact order for cmake to work correctly
cmake_minimum_required(VERSION 3.16)

# FastLED's CMakeLists.txt requires arduino-esp32, so we exclude it and build
# via fastled_port component instead (plain IDF component, no Arduino needed).
set(EXCLUDE_COMPONENTS FastLED)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)

project(blink)
