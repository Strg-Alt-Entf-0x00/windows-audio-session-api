cmake_minimum_required(VERSION 3.20)

project(wasapi
    VERSION 1.0.0
    LANGUAGES CXX
    DESCRIPTION "Windows Audio Session API infrastructure library"
)

set(WASAPI_IS_TOP_LEVEL OFF)
if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
    set(WASAPI_IS_TOP_LEVEL ON)
endif()

if(NOT WIN32)
    message(FATAL_ERROR "wasapi requires Windows.")
endif()

include(CTest)
include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(WASAPI_ARCHITECTURE "" CACHE STRING "Target architecture")
set_property(CACHE WASAPI_ARCHITECTURE PROPERTY STRINGS x86 x64 arm64)

function(wasapi_normalize_architecture value output_variable)
    string(TOLOWER "${value}" _architecture)
    if(_architecture STREQUAL "win32" OR
       _architecture MATCHES "^(x86|i[3-6]86)$")
        set(_architecture "x86")
    elseif(_architecture MATCHES "^(x64|amd64|x86_64)$")
        set(_architecture "x64")
    elseif(_architecture MATCHES "^(arm64|aarch64)$")
        set(_architecture "arm64")
    else()
        set(_architecture "")
    endif()
    set(${output_variable} "${_architecture}" PARENT_SCOPE)
endfunction()

if(CMAKE_VS_PLATFORM_NAME)
    wasapi_normalize_architecture("${CMAKE_VS_PLATFORM_NAME}" _platform_architecture)
    if(NOT _platform_architecture)
        message(FATAL_ERROR
            "Unsupported Visual Studio platform '${CMAKE_VS_PLATFORM_NAME}'.")
    endif()
    if(WASAPI_ARCHITECTURE)
        wasapi_normalize_architecture("${WASAPI_ARCHITECTURE}" _requested_architecture)
        if(NOT _requested_architecture STREQUAL _platform_architecture)
            message(FATAL_ERROR
                "WASAPI_ARCHITECTURE (${WASAPI_ARCHITECTURE}) does not match the Visual Studio platform (${CMAKE_VS_PLATFORM_NAME}).")
        endif()
    endif()
    set(WASAPI_ARCHITECTURE "${_platform_architecture}" CACHE STRING
        "Target architecture" FORCE)
elseif(NOT WASAPI_ARCHITECTURE)
    set(_detected_architecture "${CMAKE_SYSTEM_PROCESSOR}")
    if(NOT _detected_architecture AND CMAKE_SIZEOF_VOID_P EQUAL 4)
        set(_detected_architecture "x86")
    elseif(NOT _detected_architecture AND CMAKE_SIZEOF_VOID_P EQUAL 8)
        set(_detected_architecture "x64")
    endif()
    wasapi_normalize_architecture("${_detected_architecture}" WASAPI_ARCHITECTURE)
endif()

wasapi_normalize_architecture("${WASAPI_ARCHITECTURE}" _normalized_architecture)
if(NOT _normalized_architecture)
    message(FATAL_ERROR
        "Unable to determine target architecture. Set WASAPI_ARCHITECTURE to x86, x64, or arm64.")
endif()
set(WASAPI_ARCHITECTURE "${_normalized_architecture}" CACHE STRING
    "Target architecture" FORCE)

option(WASAPI_BUILD_EXAMPLES "Build the WASAPI examples" OFF)
option(WASAPI_BUILD_TESTS "Build the WASAPI tests" ${WASAPI_IS_TOP_LEVEL})
option(WASAPI_BUILD_BENCHMARKS "Build the WASAPI benchmarks" OFF)

add_library(wasapi STATIC
    src/clock_sync.cpp
    src/device.cpp
    src/device_enumerator.cpp
    src/device_watcher.cpp
    src/format_converter.cpp
    src/format_negotiation.cpp
    src/format_negotiator.cpp
    src/logger.cpp
    src/stream_recovery.cpp
    src/com_initializer.h
    src/format_converter.h
    src/format_negotiator.h
    src/wasapi_log.h
)
add_library(wasapi::wasapi ALIAS wasapi)

target_compile_features(wasapi PUBLIC cxx_std_20)
target_include_directories(wasapi
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
)
target_compile_definitions(wasapi
    PUBLIC
        UNICODE
        _UNICODE
        NOMINMAX
        WIN32_LEAN_AND_MEAN
)
target_link_libraries(wasapi
    PUBLIC
        Ole32
        Avrt
)
set_target_properties(wasapi PROPERTIES
    CXX_EXTENSIONS OFF
    EXPORT_NAME wasapi
    OUTPUT_NAME wasapi
)

function(wasapi_enable_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE
            /W4
            /WX
            /permissive-
            /Zc:__cplusplus
            /Zc:preprocessor
            /utf-8
        )
    else()
        target_compile_options(${target} PRIVATE
            -Wall
            -Wextra
            -Werror
            -pedantic
        )
    endif()
endfunction()

wasapi_enable_warnings(wasapi)

if(WASAPI_BUILD_EXAMPLES)
    add_subdirectory(examples)
endif()

if(WASAPI_BUILD_TESTS AND BUILD_TESTING)
    add_subdirectory(tests)
endif()

if(WASAPI_BUILD_BENCHMARKS)
    add_subdirectory(benchmarks)
endif()

if(WASAPI_IS_TOP_LEVEL)
    install(TARGETS wasapi
        EXPORT wasapi-targets
        ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
        LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
        RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
        INCLUDES DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}"
    )
    install(DIRECTORY include/wasapi
        DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}"
        FILES_MATCHING PATTERN "*.h"
    )
    install(FILES README.md LICENSE CHANGELOG.md
        DESTINATION "${CMAKE_INSTALL_DATADIR}/doc/wasapi"
    )

    set(_wasapi_cmake_package_directory
        "${CMAKE_INSTALL_LIBDIR}/cmake/wasapi")
    install(EXPORT wasapi-targets
        FILE wasapi-targets.cmake
        NAMESPACE wasapi::
        DESTINATION "${_wasapi_cmake_package_directory}"
    )

    configure_package_config_file(
        cmake/wasapi-config.cmake.in
        "${CMAKE_CURRENT_BINARY_DIR}/wasapi-config.cmake"
        INSTALL_DESTINATION "${_wasapi_cmake_package_directory}"
    )
    write_basic_package_version_file(
        "${CMAKE_CURRENT_BINARY_DIR}/wasapi-config-version.cmake"
        VERSION "${PROJECT_VERSION}"
        COMPATIBILITY SameMajorVersion
    )
    install(FILES
        "${CMAKE_CURRENT_BINARY_DIR}/wasapi-config.cmake"
        "${CMAKE_CURRENT_BINARY_DIR}/wasapi-config-version.cmake"
        DESTINATION "${_wasapi_cmake_package_directory}"
    )

    set(CPACK_GENERATOR ZIP)
    set(CPACK_PACKAGE_NAME "wasapi")
    set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
    set(CPACK_PACKAGE_FILE_NAME
        "wasapi-${PROJECT_VERSION}-${WASAPI_ARCHITECTURE}")
    set(CPACK_INCLUDE_TOPLEVEL_DIRECTORY ON)
    include(CPack)
endif()

if(WASAPI_IS_TOP_LEVEL)
    message(STATUS "${PROJECT_NAME} ${PROJECT_VERSION}")
    message(STATUS "  C++ standard: C++${CMAKE_CXX_STANDARD}")
    message(STATUS "  Architecture: ${WASAPI_ARCHITECTURE}")
    message(STATUS "  Examples: ${WASAPI_BUILD_EXAMPLES}")
    message(STATUS "  Tests: ${WASAPI_BUILD_TESTS}")
    message(STATUS "  Benchmarks: ${WASAPI_BUILD_BENCHMARKS}")
endif()
