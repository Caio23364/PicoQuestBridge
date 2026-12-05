cmake_minimum_required(VERSION 3.22.1)
project(PicoQuestBridgeNative LANGUAGES C CXX ASM)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(FetchContent)

# ShadowHook (ByteDance inline hook) replaces ByteHook. Inline hooking never
# touches the PLT/GOT, so it cannot corrupt Zygisk's own lsplt::v2::CommitHook()
# state and crash the process during specialization.
FetchContent_Declare(
    shadowhook
    GIT_REPOSITORY https://github.com/bytedance/android-inline-hook.git
    GIT_TAG v2.0.1
    GIT_SHALLOW TRUE
)
# Only download the sources here; we build a static lib ourselves because the
# upstream CMakeLists.txt requires CMake 4.x and ships -Werror.
FetchContent_GetProperties(shadowhook)
if(NOT shadowhook_POPULATED)
    FetchContent_Populate(shadowhook)
endif()

set(SHADOWHOOK_CPP "${shadowhook_SOURCE_DIR}/shadowhook/src/main/cpp")
file(GLOB SHADOWHOOK_SRCS
    "${SHADOWHOOK_CPP}/*.c"
    "${SHADOWHOOK_CPP}/arch/arm64/*.c"
    "${SHADOWHOOK_CPP}/arch/arm64/*.S"
    "${SHADOWHOOK_CPP}/common/*.c"
    "${SHADOWHOOK_CPP}/third_party/xdl/*.c"
)
list(FILTER SHADOWHOOK_SRCS EXCLUDE REGEX "sh_jni\\.c$")

add_library(shadowhook_static STATIC ${SHADOWHOOK_SRCS})
target_compile_features(shadowhook_static PRIVATE c_std_11)
target_include_directories(shadowhook_static PUBLIC
    ${SHADOWHOOK_CPP}
    ${SHADOWHOOK_CPP}/include
    ${SHADOWHOOK_CPP}/arch/arm64
    ${SHADOWHOOK_CPP}/common
    ${SHADOWHOOK_CPP}/third_party/xdl
    ${SHADOWHOOK_CPP}/third_party/bsd
    ${SHADOWHOOK_CPP}/third_party/lss
)
target_compile_options(shadowhook_static PRIVATE -Os -ffunction-sections -fdata-sections -Wno-everything)
target_link_libraries(shadowhook_static PUBLIC log)

add_library(pqb_common STATIC
    common/logger.cpp
    common/config.cpp
)
target_include_directories(pqb_common PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/common)
target_link_libraries(pqb_common PUBLIC log)

add_library(zygisk_pico_quest SHARED
    zygisk/main.cpp
    zygisk/dlopen_hook.cpp
)
target_include_directories(zygisk_pico_quest PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/zygisk
    ${CMAKE_CURRENT_SOURCE_DIR}/common
)
target_link_libraries(zygisk_pico_quest PRIVATE
    pqb_common
    shadowhook_static
    log
    dl
)
target_link_options(zygisk_pico_quest PRIVATE -Wl,-z,max-page-size=16384)

add_library(pico_ovr_shim SHARED
    ovr_shim/ovr_platform_shim.cpp
)
target_include_directories(pico_ovr_shim PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/common
)
target_link_libraries(pico_ovr_shim PRIVATE
    pqb_common
    log
)

add_library(pico_openxr_layer SHARED
    openxr_layer/openxr_layer.cpp
)
target_include_directories(pico_openxr_layer PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/common
)
target_link_libraries(pico_openxr_layer PRIVATE
    pqb_common
    log
)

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
target_compile_options(pico_vrapi_shim PRIVATE -Wno-everything)
target_link_libraries(pico_vrapi_shim PRIVATE
    pxr_api
    GLESv3
    EGL
    android
    log
    m
)
