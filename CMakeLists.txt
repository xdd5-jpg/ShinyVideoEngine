cmake_minimum_required(VERSION 3.21)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64")
set(CMAKE_CXX_VISIBILITY_PRESET hidden)

project(ShinyVideoEngine VERSION 1.1.0)

option(SHINY_BUILD_CORE_TESTS_ONLY "Build standalone C++ core + test suite without Geode SDK" OFF)

set(SHINY_CORE_SOURCES
    src/core/color_quantizer.cpp
    src/core/frame_processor.cpp
    src/core/media_decoder.cpp
    src/core/gd_level.cpp
    src/core/engine.cpp
)

if (SHINY_BUILD_CORE_TESTS_ONLY)
    add_executable(test_shiny_engine
        tests/test_shiny_engine.cpp
        ${SHINY_CORE_SOURCES}
    )
    target_include_directories(test_shiny_engine PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(test_shiny_engine PRIVATE z)
    return()
endif()

add_library(${PROJECT_NAME} SHARED
    ${SHINY_CORE_SOURCES}
    src/geode/main.cpp
    src/ui/ShinyEnginePopup.cpp
)

target_include_directories(${PROJECT_NAME} PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

if (ANDROID)
    target_link_libraries(${PROJECT_NAME} z mediandk log)
elseif (WIN32)
    target_link_libraries(${PROJECT_NAME} z mfplat mfreadwrite mfuuid windowscodecs ole32)
else()
    target_link_libraries(${PROJECT_NAME} z)
endif()

if (NOT DEFINED ENV{GEODE_SDK})
    message(FATAL_ERROR "Unable to find Geode SDK! Please define GEODE_SDK environment variable to point to Geode")
else()
    message(STATUS "Found Geode: $ENV{GEODE_SDK}")
endif()

add_subdirectory($ENV{GEODE_SDK} ${CMAKE_CURRENT_BINARY_DIR}/geode)
setup_geode_mod(${PROJECT_NAME})
