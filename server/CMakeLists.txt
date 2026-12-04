find_package(boost_asio CONFIG REQUIRED)
find_package(boost_beast CONFIG REQUIRED)
find_package(boost_redis CONFIG REQUIRED)
find_package(OpenSSL REQUIRED)
find_package(PostgreSQL REQUIRED)
find_package(unofficial-sodium CONFIG REQUIRED)
find_package(glaze CONFIG REQUIRED)

add_library(server_core STATIC
    src/router.cpp
    src/ws_presence.cpp
    src/redis_src.cpp
    src/ledger_db.cpp
    src/paddle_webhook.cpp
)

target_include_directories(server_core
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

target_link_libraries(server_core
    PUBLIC
        shared
        project_options
        Boost::asio
        Boost::beast
        Boost::redis
        OpenSSL::SSL
        OpenSSL::Crypto
        PostgreSQL::PostgreSQL
        unofficial-sodium::sodium
        glaze::glaze
)

if(WIN32)
    target_link_libraries(server_core PUBLIC ws2_32 crypt32)
endif()

add_executable(server
    src/main.cpp
)

target_link_libraries(server
    PRIVATE
        server_core
)
