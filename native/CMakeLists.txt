cmake_minimum_required(VERSION 3.22.1)
project(PicoQuestBridgeNative LANGUAGES C CXX ASM)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)


add_library(pqb_common STATIC
    common/logger.cpp
    common/config.cpp
)
target_include_directories(pqb_common PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/common)
target_link_libraries(pqb_common PUBLIC log)

add_library(zygisk_pico_quest SHARED
    zygisk/main.cpp
    zygisk/dlopen_hook.cpp
    openxr_layer/openxr_layer.cpp
    openxr_layer/controller_mesh.cpp
    openxr_layer/vk_overlay.cpp
)
target_include_directories(zygisk_pico_quest PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/zygisk
    ${CMAKE_CURRENT_SOURCE_DIR}/common
    ${CMAKE_CURRENT_SOURCE_DIR}/openxr_layer
)
target_link_libraries(zygisk_pico_quest PRIVATE
    pqb_common
    log
    dl
)
target_link_options(zygisk_pico_quest PRIVATE -Wl,-z,max-page-size=16384)

add_library(pxr_api SHARED IMPORTED)
set_target_properties(pxr_api PROPERTIES
    IMPORTED_LOCATION ${CMAKE_CURRENT_SOURCE_DIR}/vrapi_shim/libpxr_api.so
)

add_library(pico_vrapi_shim SHARED
    vrapi_shim/vrapi_shim.c
)
target_include_directories(pico_vrapi_shim PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/vrapi_shim
    ${CMAKE_CURRENT_SOURCE_DIR}/vrapi_shim/Headers
)
target_compile_options(pico_vrapi_shim PRIVATE -Wall -Wextra -Wno-unused-parameter -Werror=return-type)
target_link_options(pico_vrapi_shim PRIVATE -Wl,-z,max-page-size=16384)
target_link_libraries(pico_vrapi_shim PRIVATE
    pxr_api
    GLESv3
    EGL
    android
    log
    m
)
