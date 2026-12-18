cmake_minimum_required(VERSION 3.20)

project(wasapi-package-consumer LANGUAGES CXX)

include(CTest)
find_package(wasapi CONFIG REQUIRED)

add_executable(wasapi_package_consumer main.cpp)
target_link_libraries(wasapi_package_consumer PRIVATE wasapi::wasapi)
if(MSVC)
    target_compile_options(wasapi_package_consumer PRIVATE
        /W4 /WX /permissive- /Zc:__cplusplus /utf-8
    )
else()
    target_compile_options(wasapi_package_consumer PRIVATE
        -Wall -Wextra -Werror -pedantic
    )
endif()

if(BUILD_TESTING)
    add_test(NAME WasapiInstalledPackage COMMAND wasapi_package_consumer)
endif()
