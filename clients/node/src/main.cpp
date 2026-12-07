#include "node/node_bridge_server.hpp"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace {

std::mutex g_exit_mu;
std::condition_variable g_exit_cv;
std::atomic<bool> g_exit_requested{false};

void request_exit() {
    g_exit_requested.store(true, std::memory_order_release);
    g_exit_cv.notify_all();
}

#ifdef _WIN32
BOOL WINAPI console_ctrl_handler(DWORD ctrl_type) {
    switch (ctrl_type) {
        case CTRL_C_EVENT:
        case CTRL_BREAK_EVENT:
        case CTRL_CLOSE_EVENT:
        case CTRL_SHUTDOWN_EVENT:
            request_exit();
            return TRUE;
        default:
            return FALSE;
    }
}
#endif

} // namespace

int main(int argc, char* argv[]) {
    node_bridge::NodeBridgeConfig cfg{};
    bool allow_ephemeral_fallback = false;
    std::uint32_t parent_pid = 0;

    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        auto next_val = [&](std::string_view& out) -> bool {
            if (i + 1 >= argc) {
                return false;
            }
            out = std::string_view(argv[++i]);
            return true;
        };

        std::string_view val;
        if (arg == "--port" && next_val(val)) {
            cfg.port = static_cast<std::uint16_t>(std::strtoul(std::string(val).c_str(), nullptr, 10));
        } else if (arg == "--token" && next_val(val)) {
            cfg.auth_token = std::string(val);
        } else if (arg == "--server" && next_val(val)) {
            cfg.initial_config.server_http_url = std::string(val);
        } else if (arg == "--user-id" && next_val(val)) {
            cfg.initial_config.user_id = std::string(val);
        } else if (arg == "--user-handle" && next_val(val)) {
            cfg.initial_config.user_handle = std::string(val);
        } else if (arg == "--storage-dir" && next_val(val)) {
            cfg.initial_config.storage_dir = std::filesystem::path(val);
        } else if (arg == "--download-dir" && next_val(val)) {
            cfg.initial_config.download_dir = std::filesystem::path(val);
        } else if (arg == "--parent-pid" && next_val(val)) {
            parent_pid = static_cast<std::uint32_t>(std::strtoul(std::string(val).c_str(), nullptr, 10));
        } else if (arg == "--allow-ephemeral-fallback") {
            allow_ephemeral_fallback = true;
            cfg.allow_ephemeral_fallback = true;
        }
    }

#ifdef _WIN32
    SetConsoleCtrlHandler(console_ctrl_handler, TRUE);
#endif

    auto server = std::make_unique<node_bridge::NodeBridgeServer>(cfg);
    server->set_shutdown_callback([]() { request_exit(); });

    std::string err;
    if (!server->start(err)) {
        if (allow_ephemeral_fallback && cfg.port != 0) {
            cfg.port = 0;
            server = std::make_unique<node_bridge::NodeBridgeServer>(cfg);
            server->set_shutdown_callback([]() { request_exit(); });
            if (!server->start(err)) {
                std::cerr << "KAARBIT_NODE_ERROR " << err << '\n';
                return 1;
            }
        } else {
            std::cerr << "KAARBIT_NODE_ERROR " << err << '\n';
            return 1;
        }
    }

#ifdef _WIN32
    std::thread parent_watchdog;
    if (parent_pid != 0) {
        parent_watchdog = std::thread([parent_pid]() {
            HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(parent_pid));
            if (h != nullptr) {
                WaitForSingleObject(h, INFINITE);
                CloseHandle(h);
                request_exit();
            }
        });
    }
#endif

    std::cout << "KAARBIT_NODE_READY {\"host\":\"127.0.0.1\",\"port\":"
              << server->bound_port()
              << ",\"token\":\"" << server->auth_token() << "\"}" << std::endl;

    {
        std::unique_lock lock(g_exit_mu);
        g_exit_cv.wait(lock, []() {
            return g_exit_requested.load(std::memory_order_acquire);
        });
    }

    server->stop();

#ifdef _WIN32
    if (parent_watchdog.joinable()) {
        parent_watchdog.detach();
    }
#endif
    return 0;
}
