add_executable(wasapi_unit_tests
    test_format_converter.cpp
)
target_link_libraries(wasapi_unit_tests PRIVATE wasapi::wasapi)
target_include_directories(wasapi_unit_tests PRIVATE
    "${PROJECT_SOURCE_DIR}/src"
)
wasapi_enable_warnings(wasapi_unit_tests)
add_test(NAME WasapiFormatConverter COMMAND wasapi_unit_tests)

foreach(test_name IN ITEMS
    types
    format_negotiation
    audio_ring_buffer
    clock_sync
    stream_recovery
)
    set(target "wasapi_${test_name}_tests")
    add_executable("${target}" "test_${test_name}.cpp")
    target_link_libraries("${target}" PRIVATE wasapi::wasapi)
    wasapi_enable_warnings("${target}")
    add_test(NAME "Wasapi_${test_name}" COMMAND "${target}")
endforeach()
