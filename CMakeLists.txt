cmake_minimum_required(VERSION 3.28)

project(p2p-storefront VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(KAARBIT_ENABLE_ASAN "Enable MSVC AddressSanitizer (/fsanitize=address)" OFF)
option(KAARBIT_BUILD_SERVER_ONLY "Build only the Control Plane server target" OFF)
option(KAARBIT_BUILD_LIBCORE_ONLY "Build only libcore target (e.g. Android)" OFF)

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
    if(KAARBIT_ENABLE_ASAN)
        target_compile_options(project_options INTERFACE /fsanitize=address /Zi)
        target_compile_definitions(project_options INTERFACE
            _DISABLE_VECTOR_ANNOTATION
            _DISABLE_STRING_ANNOTATION
        )
        target_link_options(project_options INTERFACE /INCREMENTAL:NO /DEBUG)
    endif()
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

if(KAARBIT_BUILD_LIBCORE_ONLY)
    add_subdirectory(libcore)
else()
    add_subdirectory(server)

    if(NOT KAARBIT_BUILD_SERVER_ONLY)
        enable_testing()
        add_subdirectory(libcore)
        if(WIN32)
            add_subdirectory(clients/desktop)
            add_subdirectory(clients/node)
        endif()
        add_subdirectory(tools/nrs_export)
        add_subdirectory(tests)
    endif()
endif()
