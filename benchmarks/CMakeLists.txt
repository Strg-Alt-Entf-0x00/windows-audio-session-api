add_executable(wasapi_benchmarks
    bench_audio_infra.cpp
)
target_link_libraries(wasapi_benchmarks PRIVATE wasapi::wasapi)
target_include_directories(wasapi_benchmarks PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../src"
)
wasapi_enable_warnings(wasapi_benchmarks)
