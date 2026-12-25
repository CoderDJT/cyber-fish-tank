cmake_minimum_required(VERSION 3.16)
set(IDF_TARGET esp32s3)

set(lovyangfx_dir "${CMAKE_BINARY_DIR}/_deps/LovyanGFX")
if(NOT EXISTS "${lovyangfx_dir}/CMakeLists.txt")
    include(FetchContent)
    FetchContent_Declare(
        LovyanGFX
        URL https://codeload.github.com/lovyan03/LovyanGFX/zip/refs/tags/1.2.29
        URL_HASH SHA256=4f5043ce2c75ac20249266351b50429057ef513b3c30c4d305ed36588c9cca83
        SOURCE_DIR "${lovyangfx_dir}"
        SOURCE_SUBDIR idf_component_only
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
    FetchContent_MakeAvailable(LovyanGFX)
endif()
list(APPEND EXTRA_COMPONENT_DIRS "${lovyangfx_dir}")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
idf_build_set_property(MINIMAL_BUILD ON)
set(PROJECT_VER "2.2.0")
project(prism_aquarium_s3)
