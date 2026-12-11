add_executable(test_config
    test_config.cpp
)
target_link_libraries(test_config PRIVATE pqb_config)
add_test(NAME config_contract COMMAND test_config)

add_executable(test_openxr_modules
    test_openxr_modules.cpp
    test_logger.cpp
    ../openxr_layer/xr_haptics_touch.cpp
    ../openxr_layer/xr_social_tracking.cpp
)
target_include_directories(test_openxr_modules PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../openxr_layer
    ${CMAKE_CURRENT_SOURCE_DIR}/../common
)
target_link_libraries(test_openxr_modules PRIVATE pqb_config)
add_test(NAME openxr_module_helpers COMMAND test_openxr_modules)

add_executable(test_ovr_platform_shim
    test_ovr_platform_shim.cpp
    ../ovr_platform_shim/ovr_platform_store.cpp
)
target_include_directories(test_ovr_platform_shim PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../ovr_platform_shim
)
add_test(NAME ovr_platform_store COMMAND test_ovr_platform_shim)
