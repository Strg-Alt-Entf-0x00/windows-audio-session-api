add_executable(wasapi_unit_tests
    test_format_converter.cpp
)
target_link_libraries(wasapi_unit_tests PRIVATE wasapi::wasapi)
target_include_directories(wasapi_unit_tests PRIVATE
    "${PROJECT_SOURCE_DIR}/src"
)
wasapi_enable_warnings(wasapi_unit_tests)

add_test(NAME WasapiFormatConverter COMMAND wasapi_unit_tests)

add_executable(wasapi_types_tests
    test_types.cpp
)
target_link_libraries(wasapi_types_tests PRIVATE wasapi::wasapi)
wasapi_enable_warnings(wasapi_types_tests)

add_test(NAME WasapiPublicTypes COMMAND wasapi_types_tests)
