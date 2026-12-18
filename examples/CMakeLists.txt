foreach(example IN ITEMS
    enumerate_devices
    playback_simple
    record_microphone
    record_loopback
    full_duplex_echo
    hot_plug_demo
    peak_meter
    session_events
)
    set(target "wasapi_example_${example}")
    add_executable("${target}" "${example}.cpp")
    target_link_libraries("${target}" PRIVATE wasapi::wasapi)
    wasapi_enable_warnings("${target}")
endforeach()
