find_package(blake3 CONFIG REQUIRED)
find_package(glaze CONFIG REQUIRED)
find_package(LibDataChannel CONFIG REQUIRED)
find_package(unofficial-sodium CONFIG REQUIRED)

option(KAARBIT_LIBCORE_SHARED "Build libcore as a shared library" OFF)

set(_libcore_sources
    src/p2p_session.cpp
    src/chunk_store.cpp
    src/pack_bundle.cpp
    src/watermark.cpp
    src/c_abi.cpp
)

if(KAARBIT_LIBCORE_SHARED)
    add_library(libcore SHARED ${_libcore_sources})
    set_target_properties(libcore PROPERTIES PREFIX "" OUTPUT_NAME "libcore")
else()
    add_library(libcore STATIC ${_libcore_sources})
endif()

target_include_directories(libcore PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

target_link_libraries(libcore
    PUBLIC
        shared
    PRIVATE
        project_options
        BLAKE3::blake3
        glaze::glaze
        LibDataChannel::LibDataChannel
        unofficial-sodium::sodium
)

if(ANDROID)
    target_link_options(libcore PRIVATE
        "-Wl,-z,max-page-size=16384"
        "-Wl,-z,common-page-size=16384"
    )
    target_link_libraries(libcore PRIVATE log)
endif()
