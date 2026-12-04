find_package(PostgreSQL REQUIRED)
find_package(glaze CONFIG REQUIRED)

add_library(nrs_export_core STATIC
    src/nrs_calculator.cpp
)

target_include_directories(nrs_export_core
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

target_link_libraries(nrs_export_core
    PUBLIC
        project_options
        glaze::glaze
)

add_executable(kaarbit-nrs-export
    src/main.cpp
)

target_link_libraries(kaarbit-nrs-export
    PRIVATE
        nrs_export_core
        PostgreSQL::PostgreSQL
        project_options
)
