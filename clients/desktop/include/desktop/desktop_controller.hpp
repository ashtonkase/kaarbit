#pragma once

#include "desktop/audio_player.hpp"
#include "desktop/control_plane_client.hpp"
#include "desktop/models.hpp"
#include "libcore.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace desktop {

struct DesktopConfig {
    std::string server_http_url{"http://127.0.0.1:8080"};
    std::string user_id;
    std::string user_handle{"Creator"};
    std::filesystem::path storage_dir;
};

class DesktopController {
public:
    DesktopController();
    ~DesktopController();

    DesktopController(const DesktopController&) = delete;
    DesktopController& operator=(const DesktopController&) = delete;

    static std::string generate_uuid_v4();
    static std::filesystem::path default_storage_dir();

    bool connect(const DesktopConfig& config, std::string& out_error);
    void disconnect();

    DesktopConfig config() const;
    bool is_server_connected() const noexcept {
        return server_connected_.load(std::memory_order_acquire);
    }

    // Seller Mode
    bool seller_mount_pack(
        const std::string& pack_id,
        const std::filesystem::path& folder_path,
        const std::string& title,
        const std::string& artist,
        std::int64_t price_cents,
        const std::string& description,
        std::string& out_error);
    bool seller_set_store_open(bool is_open, std::string& out_error);
    bool is_store_open() const noexcept {
        return store_open_.load(std::memory_order_acquire);
    }
    std::vector<MountedPackView> mounted_packs() const;

    // Buyer Mode
    bool refresh_online_stores_now(std::string& out_error);
    bool refresh_wallet_balance_now(std::string& out_error);
    bool simulate_topup(
        const std::string& webhook_secret,
        std::int64_t amount_cents,
        std::string& out_error);

    bool start_buy_and_pull(
        const std::string& seller_id,
        const std::string& pack_id,
        std::int64_t amount_cents,
        std::string& out_error);
    bool wait_for_pull_completion(std::chrono::milliseconds timeout);

    std::vector<OnlineStoreEntry> online_stores() const;
    WalletBalanceInfo wallet_balance() const;
    PullProgressState pull_progress() const;

    void rescan_library();
    std::vector<LibraryTrack> library_tracks() const;

    // Audio Player (miniaudio)
    AudioPlayer& audio_player() noexcept { return audio_player_; }
    const AudioPlayer& audio_player() const noexcept { return audio_player_; }

    // Relay Mode
    bool configure_relay(
        bool enabled,
        std::uint32_t max_upload_kbps,
        std::uint32_t max_cache_gb,
        std::string& out_error);
    void rescan_relay_cache();
    RelayStats relay_stats() const;

    // Watermark Inspector
    WatermarkCheckResult verify_watermark(const std::filesystem::path& wav_path) const;

    std::string last_status_banner() const;

private:
    static void on_core_progress(
        const char* pack_id,
        uint32_t chunks_done,
        uint32_t chunks_total,
        void* user_data);
    static void on_core_status(int status_code, const char* message, void* user_data);

    void poller_loop();
    void set_status_banner(std::string msg);

    mutable std::mutex state_mu_;
    DesktopConfig config_;
    ControlPlaneClient api_client_;
    CoreNode* core_node_{nullptr};

    std::atomic<bool> running_{false};
    std::atomic<bool> server_connected_{false};
    std::atomic<bool> store_open_{false};

    std::vector<MountedPackView> mounted_packs_;
    std::vector<OnlineStoreEntry> online_stores_;
    WalletBalanceInfo wallet_balance_{};
    std::vector<LibraryTrack> library_tracks_;
    RelayStats relay_stats_{};
    std::string last_status_banner_;

    mutable std::mutex pull_mu_;
    std::condition_variable pull_cv_;
    PullProgressState pull_progress_{};
    std::thread pull_thread_;

    std::mutex poller_mu_;
    std::condition_variable poller_cv_;
    std::thread poller_thread_;

    AudioPlayer audio_player_;
};

} // namespace desktop
