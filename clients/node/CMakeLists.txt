find_package(boost_asio CONFIG REQUIRED)
find_package(boost_beast CONFIG REQUIRED)
find_package(glaze CONFIG REQUIRED)
find_package(unofficial-sodium CONFIG REQUIRED)

add_library(kaarbit_node_core STATIC
    src/node_bridge_server.cpp
)

target_include_directories(kaarbit_node_core
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

target_link_libraries(kaarbit_node_core
    PUBLIC
        desktop_core
        libcore
        shared
        project_options
        Boost::asio
        Boost::beast
        glaze::glaze
        unofficial-sodium::sodium
)

if(WIN32)
    target_link_libraries(kaarbit_node_core PUBLIC ws2_32)
endif()

add_executable(kaarbit-node
    src/main.cpp
)

target_link_libraries(kaarbit-node
    PRIVATE
        kaarbit_node_core
)
