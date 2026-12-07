#pragma once

#include "desktop/desktop_controller.hpp"

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>

namespace node_bridge {

struct NodeBridgeConfig {
    std::uint16_t port{18080};
    bool allow_ephemeral_fallback{false};
    std::string auth_token;
    desktop::DesktopConfig initial_config{};
};

class NodeBridgeServer {
public:
    explicit NodeBridgeServer(NodeBridgeConfig config = {});
    ~NodeBridgeServer();

    NodeBridgeServer(const NodeBridgeServer&) = delete;
    NodeBridgeServer& operator=(const NodeBridgeServer&) = delete;

    bool start(std::string& out_error);
    void stop();

    void set_shutdown_callback(std::function<void()> cb);

    std::uint16_t bound_port() const noexcept;
    const std::string& auth_token() const noexcept { return config_.auth_token; }
    bool is_running() const noexcept { return running_.load(std::memory_order_acquire); }

    desktop::DesktopController& controller() noexcept { return controller_; }
    const desktop::DesktopController& controller() const noexcept { return controller_; }

private:
    struct Impl;

    NodeBridgeConfig config_;
    desktop::DesktopController controller_;
    std::atomic<bool> running_{false};
    std::atomic<bool> configured_{false};
    std::mutex config_mu_;
    std::mutex shutdown_cb_mu_;
    std::function<void()> shutdown_cb_;
    std::unique_ptr<Impl> impl_;
};

} // namespace node_bridge
