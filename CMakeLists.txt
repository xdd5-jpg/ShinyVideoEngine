cmake_minimum_required(VERSION 3.21)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64")
set(CMAKE_CXX_VISIBILITY_PRESET hidden)

project(ShinyConsGeneratorLevels VERSION 0.2.4)

add_library(${PROJECT_NAME} SHARED src/main.cpp)

if (NOT DEFINED ENV{GEODE_SDK})
    message(FATAL_ERROR "Falta la variable de entorno GEODE_SDK")
endif()
add_subdirectory($ENV{GEODE_SDK} ${CMAKE_CURRENT_BINARY_DIR}/geode)

# decodificador MP4 de Android (MediaCodec / MediaExtractor del NDK)
if (ANDROID)
    target_link_libraries(${PROJECT_NAME} mediandk android)
endif()

setup_geode_mod(${PROJECT_NAME})
