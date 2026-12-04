cmake_minimum_required(VERSION 3.28)

project(p2p-storefront VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(project_options INTERFACE)
if(MSVC)
    target_compile_options(project_options INTERFACE
        /W4
        /WX
        /bigobj
        /permissive-
        /Zc:__cplusplus
        /utf-8
        /external:anglebrackets
        /external:W0
    )
    target_compile_definitions(project_options INTERFACE
        WIN32_LEAN_AND_MEAN
        NOMINMAX
        _WIN32_WINNT=0x0A00
    )
else()
    target_compile_options(project_options INTERFACE
        -Wall
        -Wextra
        -Werror
    )
endif()

add_library(shared INTERFACE)
target_include_directories(shared INTERFACE
    "${CMAKE_CURRENT_SOURCE_DIR}/shared/include"
)
target_compile_features(shared INTERFACE cxx_std_20)

enable_testing()

add_subdirectory(libcore)
add_subdirectory(server)
if(WIN32)
    add_subdirectory(clients/desktop)
endif()
add_subdirectory(tests)
