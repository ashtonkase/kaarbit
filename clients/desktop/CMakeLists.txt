find_package(imgui CONFIG REQUIRED)
find_path(MINIAUDIO_INCLUDE_DIRS "miniaudio.h" REQUIRED)
find_package(Stb REQUIRED)
find_package(FFMPEG REQUIRED)
find_package(boost_asio CONFIG REQUIRED)
find_package(boost_beast CONFIG REQUIRED)
find_package(glaze CONFIG REQUIRED)
find_package(unofficial-sodium CONFIG REQUIRED)

add_library(desktop_core STATIC
    src/miniaudio_impl.cpp
    src/stb_image_impl.cpp
    src/image_utils.cpp
    src/equalizer.cpp
    src/playback_queue.cpp
    src/subtitles.cpp
    src/audio_player.cpp
    src/video_player.cpp
    src/media_preview.cpp
    src/control_plane_client.cpp
    src/desktop_controller.cpp
)

target_include_directories(desktop_core
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
)
target_include_directories(desktop_core
    SYSTEM PRIVATE
        "${MINIAUDIO_INCLUDE_DIRS}"
        "${Stb_INCLUDE_DIR}"
        "${FFMPEG_INCLUDE_DIRS}"
)

target_link_directories(desktop_core PUBLIC ${FFMPEG_LIBRARY_DIRS})

target_link_libraries(desktop_core
    PUBLIC
        libcore
        shared
        project_options
        Boost::asio
        Boost::beast
        glaze::glaze
        unofficial-sodium::sodium
        ${FFMPEG_LIBRARIES}
)

if(WIN32)
    target_link_libraries(desktop_core PUBLIC ws2_32)
endif()

add_executable(kaarbit-desktop WIN32
    src/main.cpp
    src/dx11_textures.cpp
    src/ui_shell.cpp
    src/win_dialogs.cpp
    src/kaarbit_desktop.rc
)

target_compile_definitions(kaarbit-desktop
    PRIVATE
        KAARBIT_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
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

add_custom_command(TARGET kaarbit-desktop POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:kaarbit-desktop>/assets"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_SOURCE_DIR}/assets/kaarbit-icon.png"
        "$<TARGET_FILE_DIR:kaarbit-desktop>/assets/kaarbit-icon.png"
)
