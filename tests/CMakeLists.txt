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
