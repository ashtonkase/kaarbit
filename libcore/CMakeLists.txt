find_package(blake3 CONFIG REQUIRED)
find_package(glaze CONFIG REQUIRED)
find_package(LibDataChannel CONFIG REQUIRED)
find_package(unofficial-sodium CONFIG REQUIRED)

add_library(libcore STATIC
    src/p2p_session.cpp
    src/chunk_store.cpp
    src/pack_bundle.cpp
    src/watermark.cpp
    src/c_abi.cpp
)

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
