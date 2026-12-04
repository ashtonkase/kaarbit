find_package(imgui CONFIG REQUIRED)
find_path(MINIAUDIO_INCLUDE_DIRS "miniaudio.h" REQUIRED)
find_package(boost_asio CONFIG REQUIRED)
find_package(boost_beast CONFIG REQUIRED)
find_package(glaze CONFIG REQUIRED)
find_package(unofficial-sodium CONFIG REQUIRED)

add_library(desktop_core STATIC
    src/miniaudio_impl.cpp
    src/audio_player.cpp
    src/control_plane_client.cpp
    src/desktop_controller.cpp
)

target_include_directories(desktop_core
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
    PRIVATE
        "${MINIAUDIO_INCLUDE_DIRS}"
)

target_link_libraries(desktop_core
    PUBLIC
        libcore
        shared
        project_options
        Boost::asio
        Boost::beast
        glaze::glaze
        unofficial-sodium::sodium
)

if(WIN32)
    target_link_libraries(desktop_core PUBLIC ws2_32)
endif()

add_executable(kaarbit-desktop WIN32
    src/main.cpp
    src/ui_shell.cpp
    src/win_dialogs.cpp
)

target_link_libraries(kaarbit-desktop
    PRIVATE
        desktop_core
        imgui::imgui
        d3d11
        dxgi
        ole32
        shell32
)
