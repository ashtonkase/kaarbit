find_package(PostgreSQL REQUIRED)
find_package(blake3 CONFIG REQUIRED)
find_package(glaze CONFIG REQUIRED)

add_executable(e2e_ledger_audit
    e2e_ledger_audit.cpp
)

target_link_libraries(e2e_ledger_audit
    PRIVATE
        server_core
)

add_test(NAME e2e_ledger_audit COMMAND e2e_ledger_audit)

add_executable(e2e_p2p_transfer
    e2e_p2p_transfer.cpp
)

target_link_libraries(e2e_p2p_transfer
    PRIVATE
        server_core
        libcore
)

add_test(NAME e2e_p2p_transfer COMMAND e2e_p2p_transfer)

if(WIN32)
    add_executable(e2e_desktop_smoke
        e2e_desktop_smoke.cpp
    )

    target_link_libraries(e2e_desktop_smoke
        PRIVATE
            server_core
            desktop_core
            libcore
            project_options
    )

    add_test(NAME e2e_desktop_smoke COMMAND e2e_desktop_smoke)
endif()

add_executable(e2e_stress_test
    e2e_stress_test.cpp
)

target_link_libraries(e2e_stress_test
    PRIVATE
        server_core
        libcore
        BLAKE3::blake3
        project_options
)

add_test(NAME e2e_stress_test COMMAND e2e_stress_test)

add_executable(e2e_nrs_export
    e2e_nrs_export.cpp
)

target_link_libraries(e2e_nrs_export
    PRIVATE
        nrs_export_core
        PostgreSQL::PostgreSQL
        glaze::glaze
        project_options
)

add_dependencies(e2e_nrs_export kaarbit-nrs-export)

add_test(NAME e2e_nrs_export
    COMMAND e2e_nrs_export $<TARGET_FILE:kaarbit-nrs-export>
)

add_executable(e2e_pass1_hardening
    e2e_pass1_hardening.cpp
)

target_link_libraries(e2e_pass1_hardening
    PRIVATE
        server_core
        project_options
)
if(WIN32)
    target_link_libraries(e2e_pass1_hardening
        PRIVATE
            desktop_core
            libcore
    )
endif()

add_test(NAME e2e_pass1_hardening COMMAND e2e_pass1_hardening)

add_executable(e2e_pass2_media
    e2e_pass2_media.cpp
)

target_link_libraries(e2e_pass2_media
    PRIVATE
        server_core
        project_options
)
if(WIN32)
    find_package(FFMPEG REQUIRED)
    target_include_directories(e2e_pass2_media SYSTEM PRIVATE "${FFMPEG_INCLUDE_DIRS}")
    target_link_libraries(e2e_pass2_media
        PRIVATE
            desktop_core
            libcore
    )
endif()

add_test(NAME e2e_pass2_media COMMAND e2e_pass2_media)

add_executable(e2e_pass3_moderation
    e2e_pass3_moderation.cpp
)

target_link_libraries(e2e_pass3_moderation
    PRIVATE
        server_core
        PostgreSQL::PostgreSQL
        project_options
)
if(WIN32)
    target_link_libraries(e2e_pass3_moderation
        PRIVATE
            desktop_core
            libcore
    )
endif()

add_test(NAME e2e_pass3_moderation COMMAND e2e_pass3_moderation)

if(WIN32)
    add_executable(e2e_pass4a_multifile_and_ui
        e2e_pass4a_multifile_and_ui.cpp
    )

    target_link_libraries(e2e_pass4a_multifile_and_ui
        PRIVATE
            server_core
            desktop_core
            libcore
            project_options
    )

    add_test(NAME e2e_pass4a_multifile_and_ui COMMAND e2e_pass4a_multifile_and_ui)

    add_executable(e2e_pass4b_pro_media
        e2e_pass4b_pro_media.cpp
    )

    target_link_libraries(e2e_pass4b_pro_media
        PRIVATE
            desktop_core
            libcore
            project_options
    )

    add_test(NAME e2e_pass4b_pro_media COMMAND e2e_pass4b_pro_media)

    add_executable(e2e_pass7a_media_stability
        e2e_pass7a_media_stability.cpp
    )

    find_package(FFMPEG REQUIRED)
    target_include_directories(e2e_pass7a_media_stability SYSTEM PRIVATE "${FFMPEG_INCLUDE_DIRS}")
    target_link_libraries(e2e_pass7a_media_stability
        PRIVATE
            desktop_core
            libcore
            project_options
            ${FFMPEG_LIBRARIES}
    )

    add_test(NAME e2e_pass7a_media_stability COMMAND e2e_pass7a_media_stability)
endif()

add_executable(e2e_paystack_webhook
    e2e_paystack_webhook.cpp
)

target_link_libraries(e2e_paystack_webhook
    PRIVATE
        server_core
        PostgreSQL::PostgreSQL
        project_options
)
if(WIN32)
    target_link_libraries(e2e_paystack_webhook
        PRIVATE
            desktop_core
            libcore
    )
endif()

add_test(NAME e2e_paystack_webhook COMMAND e2e_paystack_webhook)

add_executable(e2e_pass5_discovery_and_previews
    e2e_pass5_discovery_and_previews.cpp
)

target_link_libraries(e2e_pass5_discovery_and_previews
    PRIVATE
        server_core
        PostgreSQL::PostgreSQL
        project_options
)
if(WIN32)
    find_package(FFMPEG REQUIRED)
    target_include_directories(e2e_pass5_discovery_and_previews SYSTEM PRIVATE "${FFMPEG_INCLUDE_DIRS}")
    target_link_libraries(e2e_pass5_discovery_and_previews
        PRIVATE
            desktop_core
            libcore
    )
endif()

add_test(NAME e2e_pass5_discovery_and_previews COMMAND e2e_pass5_discovery_and_previews)

add_executable(e2e_pass6_web_storefront
    e2e_pass6_web_storefront.cpp
)

target_link_libraries(e2e_pass6_web_storefront
    PRIVATE
        server_core
        project_options
)

add_test(NAME e2e_pass6_web_storefront COMMAND e2e_pass6_web_storefront)

add_executable(e2e_pass7b_series_and_notifications
    e2e_pass7b_series_and_notifications.cpp
)

target_link_libraries(e2e_pass7b_series_and_notifications
    PRIVATE
        server_core
        project_options
)
if(WIN32)
    target_link_libraries(e2e_pass7b_series_and_notifications
        PRIVATE
            desktop_core
            libcore
    )
endif()

add_test(NAME e2e_pass7b_series_and_notifications COMMAND e2e_pass7b_series_and_notifications)

add_executable(e2e_pass7c_library_ownership
    e2e_pass7c_library_ownership.cpp
)

target_link_libraries(e2e_pass7c_library_ownership
    PRIVATE
        server_core
        project_options
)
if(WIN32)
    target_link_libraries(e2e_pass7c_library_ownership
        PRIVATE
            desktop_core
            libcore
    )
endif()

add_test(NAME e2e_pass7c_library_ownership COMMAND e2e_pass7c_library_ownership)

if(WIN32)
    add_executable(e2e_pass9_node_bridge
        e2e_pass9_node_bridge.cpp
    )

    target_link_libraries(e2e_pass9_node_bridge
        PRIVATE
            kaarbit_node_core
            server_core
            desktop_core
            libcore
            PostgreSQL::PostgreSQL
            glaze::glaze
            project_options
    )

    add_test(NAME e2e_pass9_node_bridge COMMAND e2e_pass9_node_bridge)

    add_executable(e2e_pass12_multiclient_sync
        e2e_pass12_multiclient_sync.cpp
    )

    target_link_libraries(e2e_pass12_multiclient_sync
        PRIVATE
            kaarbit_node_core
            server_core
            desktop_core
            libcore
            PostgreSQL::PostgreSQL
            glaze::glaze
            project_options
    )

    add_test(NAME e2e_pass12_multiclient_sync COMMAND e2e_pass12_multiclient_sync)

    add_executable(e2e_pass13_mounted_catalog_visibility
        e2e_pass13_mounted_catalog_visibility.cpp
    )

    target_link_libraries(e2e_pass13_mounted_catalog_visibility
        PRIVATE
            kaarbit_node_core
            server_core
            desktop_core
            libcore
            PostgreSQL::PostgreSQL
            glaze::glaze
            project_options
    )

    add_test(NAME e2e_pass13_mounted_catalog_visibility COMMAND e2e_pass13_mounted_catalog_visibility)

    add_executable(e2e_pass14_inplace_update_and_preview
        e2e_pass14_inplace_update_and_preview.cpp
    )
    target_link_libraries(e2e_pass14_inplace_update_and_preview
        PRIVATE
            kaarbit_node_core
            server_core
            desktop_core
            libcore
            PostgreSQL::PostgreSQL
            glaze::glaze
            project_options
    )

    add_test(NAME e2e_pass14_inplace_update_and_preview COMMAND e2e_pass14_inplace_update_and_preview)

    add_executable(e2e_pass15_clean_db_visibility
        e2e_pass15_clean_db_visibility.cpp
    )
    target_compile_definitions(e2e_pass15_clean_db_visibility
        PRIVATE
            KAARBIT_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
    )
    target_link_libraries(e2e_pass15_clean_db_visibility
        PRIVATE
            kaarbit_node_core
            server_core
            desktop_core
            libcore
            PostgreSQL::PostgreSQL
            glaze::glaze
            project_options
    )

    add_test(NAME e2e_pass15_clean_db_visibility COMMAND e2e_pass15_clean_db_visibility)

    add_executable(e2e_pass16_stale_session_and_mount_pipeline
        e2e_pass16_stale_session_and_mount_pipeline.cpp
    )
    target_compile_definitions(e2e_pass16_stale_session_and_mount_pipeline
        PRIVATE
            KAARBIT_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
    )
    target_link_libraries(e2e_pass16_stale_session_and_mount_pipeline
        PRIVATE
            kaarbit_node_core
            server_core
            desktop_core
            libcore
            PostgreSQL::PostgreSQL
            glaze::glaze
            project_options
    )

    add_test(NAME e2e_pass16_stale_session_and_mount_pipeline COMMAND e2e_pass16_stale_session_and_mount_pipeline)

    add_executable(e2e_pass18_preview_clip_and_watermark
        e2e_pass18_preview_clip_and_watermark.cpp
    )
    find_package(FFMPEG REQUIRED)
    target_include_directories(e2e_pass18_preview_clip_and_watermark SYSTEM PRIVATE "${FFMPEG_INCLUDE_DIRS}")
    target_link_libraries(e2e_pass18_preview_clip_and_watermark
        PRIVATE
            desktop_core
            libcore
            project_options
            ${FFMPEG_LIBRARIES}
    )

    add_test(NAME e2e_pass18_preview_clip_and_watermark COMMAND e2e_pass18_preview_clip_and_watermark)
endif()

add_executable(e2e_pass19_spotlight_and_milestones
    e2e_pass19_spotlight_and_milestones.cpp
)

target_link_libraries(e2e_pass19_spotlight_and_milestones
    PRIVATE
        server_core
        PostgreSQL::PostgreSQL
        glaze::glaze
        project_options
)

add_test(NAME e2e_pass19_spotlight_and_milestones COMMAND e2e_pass19_spotlight_and_milestones)

add_executable(e2e_pass19_autonomous_payouts
    e2e_pass19_autonomous_payouts.cpp
)

target_link_libraries(e2e_pass19_autonomous_payouts
    PRIVATE
        server_core
        PostgreSQL::PostgreSQL
        glaze::glaze
        project_options
)

add_test(NAME e2e_pass19_autonomous_payouts COMMAND e2e_pass19_autonomous_payouts)

if(MSVC AND KAARBIT_ENABLE_ASAN)
    get_filename_component(_msvc_bin_dir "${CMAKE_CXX_COMPILER}" DIRECTORY)
    set_tests_properties(
        e2e_ledger_audit
        e2e_p2p_transfer
        e2e_stress_test
        e2e_nrs_export
        e2e_pass1_hardening
        e2e_pass2_media
        e2e_pass3_moderation
        e2e_paystack_webhook
        e2e_pass5_discovery_and_previews
        e2e_pass6_web_storefront
        e2e_pass7b_series_and_notifications
        e2e_pass7c_library_ownership
        e2e_pass19_spotlight_and_milestones
        e2e_pass19_autonomous_payouts
        PROPERTIES
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${_msvc_bin_dir}"
            ENVIRONMENT "ASAN_OPTIONS=halt_on_error=1"
    )
    if(WIN32)
        set_tests_properties(
            e2e_desktop_smoke
            e2e_pass4a_multifile_and_ui
            e2e_pass4b_pro_media
            e2e_pass7a_media_stability
            e2e_pass9_node_bridge
            e2e_pass12_multiclient_sync
            e2e_pass13_mounted_catalog_visibility
            e2e_pass14_inplace_update_and_preview
            e2e_pass15_clean_db_visibility
            e2e_pass16_stale_session_and_mount_pipeline
            e2e_pass18_preview_clip_and_watermark
            PROPERTIES
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${_msvc_bin_dir}"
            ENVIRONMENT "ASAN_OPTIONS=halt_on_error=1"
        )
    endif()
endif()
