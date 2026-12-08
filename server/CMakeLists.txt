find_package(boost_asio CONFIG REQUIRED)
find_package(boost_beast CONFIG REQUIRED)
find_package(boost_redis CONFIG REQUIRED)
find_package(OpenSSL REQUIRED)
find_package(PostgreSQL REQUIRED)
find_package(unofficial-sodium CONFIG REQUIRED)
find_package(glaze CONFIG REQUIRED)
find_package(maxminddb CONFIG REQUIRED)
find_package(blake3 CONFIG REQUIRED)

add_library(server_core STATIC
    src/router.cpp
    src/router_pass19.cpp
    src/ws_presence.cpp
    src/redis_src.cpp
    src/ledger_db.cpp
    src/spotlight_milestones_db.cpp
    src/payouts_db.cpp
    src/async_http_client.cpp
    src/resend_client.cpp
    src/milestone_service.cpp
    src/payout_engine.cpp
    src/paddle_webhook.cpp
    src/geoip.cpp
    src/ban_cache.cpp
)

target_include_directories(server_core
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

target_compile_definitions(server_core
    PRIVATE
        KAARBIT_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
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
        BLAKE3::blake3
    PRIVATE
        maxminddb::maxminddb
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
