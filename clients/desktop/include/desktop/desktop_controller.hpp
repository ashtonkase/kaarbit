#pragma once

#include "desktop/audio_player.hpp"
#include "desktop/control_plane_client.hpp"
#include "desktop/models.hpp"
#include "desktop/video_player.hpp"
#include "libcore.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace desktop {

struct DesktopConfig {
    std::string server_http_url{"http://127.0.0.1:8080"};
    std::string user_id;
    std::string user_handle{"Creator"};
    std::filesystem::path storage_dir;
    std::filesystem::path download_dir;
    std::string profile_name{"default"};
    std::filesystem::path state_file_path;
    std::string dev_paddle_secret{"dev_paddle_webhook_secret"};
    std::string paystack_email;
};

struct SellerMountPackRequest {
    std::string pack_id;
    std::filesystem::path folder_path;
    std::string title;
    std::string artist;
    std::int64_t price_cents{1000};
    std::string description;
    std::string media_type{"MUSIC"};
    std::string trailer_pack_id;
    std::filesystem::path trailer_file_path;
    std::filesystem::path cover_art_path;
    std::string cover_art_b64;
    std::vector<std::string> tags;
    std::string preview_track_rel_path;
    std::string series_id;
    std::int32_t episode_number{0};
};

struct SellerUpdatePackRequest {
    std::string pack_id;
    std::optional<std::string> title;
    std::optional<std::string> artist;
    std::optional<std::int64_t> price_cents;
    std::optional<std::string> description;
    std::optional<std::filesystem::path> cover_art_path;
    std::optional<std::string> cover_art_b64;
    std::optional<std::vector<std::string>> tags;
    std::optional<std::string> preview_track_rel_path;
    std::optional<std::filesystem::path> trailer_file_path;
    std::optional<std::string> series_id;
    std::optional<std::int32_t> episode_number;
};

class DesktopController {
public:
    DesktopController();
    ~DesktopController();

    DesktopController(const DesktopController&) = delete;
    DesktopController& operator=(const DesktopController&) = delete;

    static std::string generate_uuid_v4();
    static std::filesystem::path default_storage_dir();
    static std::string sanitize_profile_name(std::string_view profile_name);
    static std::filesystem::path profile_dir_for(std::string_view profile_name);
    static std::filesystem::path profile_state_path(std::string_view profile_name);
    static std::filesystem::path default_download_dir_for(std::string_view profile_name);
    static bool ensure_directory_writable(const std::filesystem::path& dir, std::string& out_error);
    static bool load_profile_state(
        const std::filesystem::path& state_path,
        PersistedProfileState& out_state,
        std::string& out_error);
    static std::vector<PackMediaFile> scan_supported_media_files(const std::filesystem::path& folder_path);
    static bool read_pack_manifest(const std::filesystem::path& folder_path, PackManifest& out_manifest);

    bool connect(const DesktopConfig& config, std::string& out_error);
    void disconnect();
    void reset_identity();
    bool save_profile_state(std::string& out_error) const;
    bool reset_profile(std::string& out_error);
    bool set_download_dir(const std::filesystem::path& dir, std::string& out_error);

    DesktopConfig config() const;
    bool is_server_connected() const noexcept {
        return server_connected_.load(std::memory_order_acquire);
    }
    std::uint32_t active_p2p_connections() const;
    std::string peer_id() const;

    // Seller Mode
    bool seller_mount_pack(
        const std::string& pack_id,
        const std::filesystem::path& folder_path,
        const std::string& title,
        const std::string& artist,
        std::int64_t price_cents,
        const std::string& description,
        std::string& out_error);
    bool seller_mount_pack(
        const SellerMountPackRequest& req,
        std::string& out_error);
    bool seller_update_pack(
        const SellerUpdatePackRequest& req,
        std::string& out_error);
    bool seller_unmount_pack(
        const std::string& pack_id,
        std::string& out_error);
    bool start_seller_mount_pack_async(
        const SellerMountPackRequest& req,
        std::string& out_error);
    void cancel_seller_mount();
    MountProgressState mount_progress() const;
    bool wait_for_mount_completion(std::chrono::milliseconds timeout);
    std::filesystem::path find_local_preview_file(
        const std::string& pack_id,
        const std::string& trailer_pack_id,
        bool want_video = false) const;
    bool set_store_icon(const std::filesystem::path& image_path, std::string& out_error);
    void set_store_icon_b64(std::string b64);
    std::string store_icon_b64() const;
    bool seller_set_store_open(bool is_open, std::string& out_error);
    bool is_store_open() const noexcept {
        return store_open_.load(std::memory_order_acquire);
    }
    std::vector<MountedPackView> mounted_packs() const;
    bool has_mounted_pack_id(const std::string& pack_id) const;
    bool check_folder_duplicate_uid(
        const std::filesystem::path& folder_path,
        DuplicatePackWarning& out_warning) const;
    std::vector<DuplicatePackWarning> duplicate_warnings() const;
    void record_duplicate_warning(DuplicatePackWarning warning);
    void clear_duplicate_warnings();

    // Buyer Mode
    bool refresh_online_stores_now(std::string& out_error);
    bool refresh_owned_packs_now(std::string& out_error);
    BuyerOwnedApiResponse owned_packs() const;
    std::vector<OwnedPackEntry> archived_library_packs() const;
    OwnedPackStatus get_pack_ownership_status(const std::string& pack_id) const;
    bool has_local_downloaded_copy(const std::string& pack_id) const;
    bool delete_library_pack(
        const std::string& pack_id,
        bool remove_local_files,
        std::string& out_error);
    bool restore_library_pack(
        const std::string& pack_id,
        std::string& out_error);
    bool refresh_wallet_balance_now(std::string& out_error);
    bool simulate_topup(
        const std::string& webhook_secret,
        std::int64_t amount_cents,
        std::string& out_error);
    bool set_paystack_email(const std::string& email, std::string& out_error);
    std::string build_paystack_checkout_url(
        int tier_usd,
        const std::string& email_override = {}) const;

    bool start_buy_and_pull(
        const std::string& seller_id,
        const std::string& pack_id,
        std::int64_t amount_cents,
        std::string& out_error,
        const std::string& pack_title = {});
    bool start_redownload_and_pull(
        const std::string& pack_id,
        std::string& out_error);
    bool start_trailer_pull(
        const std::string& seller_id,
        const std::string& trailer_pack_id,
        const std::string& pack_title,
        std::string& out_error);
    bool start_pull_with_receipt(
        const std::string& pack_id,
        const std::string& receipt_token_json,
        std::string& out_error,
        const std::string& pack_title = {});
    bool wait_for_pull_completion(std::chrono::milliseconds timeout);
    void clear_pull_progress(const std::string& pack_id = {});

    bool refresh_sales_and_invoices_now(std::string& out_error);
    SellerSalesApiResponse seller_sales() const;
    BuyerInvoicesApiResponse buyer_invoices() const;
    bool export_ledger_csv(const std::filesystem::path& output_path, std::string& out_error) const;

    // Live Toast Notifications & Trust/Safety
    void push_toast(std::string event_type, std::string title, std::string message, float duration_seconds = 6.0F);
    std::vector<ToastNotification> active_toasts() const;
    void dismiss_toast(std::uint64_t toast_id);

    bool submit_rating(
        const std::string& receipt_id,
        std::int32_t stars,
        const std::string& comment,
        std::string& out_error);
    bool submit_abuse_report(
        const std::string& target_user_id,
        const std::string& pack_id,
        const std::string& receipt_id,
        const std::string& category,
        const std::string& details,
        std::string& out_error);
    bool refresh_admin_messages_now(std::string& out_error);
    std::vector<AdminNoticeEntry> active_admin_notices() const;
    void dismiss_admin_notice(const std::string& notice_id);

    // Series & Drop Notifications
    bool refresh_series_now(std::string& out_error);
    std::vector<SeriesEntry> series_list() const;
    bool create_series(
        const std::string& title,
        const std::string& description,
        const std::filesystem::path& cover_art_path,
        const std::string& media_type,
        SeriesEntry& out_series,
        std::string& out_error);
    bool set_series_follow(
        const std::string& series_id,
        bool follow,
        std::string& out_error);
    bool refresh_notifications_now(std::string& out_error);
    NotificationsListApiResponse drop_notifications() const;
    bool mark_notifications_read(const std::string& notification_id, std::string& out_error);

    std::vector<OnlineStoreEntry> online_stores() const;
    WalletBalanceInfo wallet_balance() const;
    PullProgressState pull_progress() const;

    void rescan_library();
    std::vector<LibraryTrack> library_tracks() const;

    // Audio Player (miniaudio)
    AudioPlayer& audio_player() noexcept { return audio_player_; }
    const AudioPlayer& audio_player() const noexcept { return audio_player_; }
    EqualizerSettings equalizer_settings() const;
    void set_equalizer_settings(const EqualizerSettings& settings, bool persist = true);

    // Video Player (FFmpeg + miniaudio)
    VideoPlayer& video_player() noexcept { return video_player_; }
    const VideoPlayer& video_player() const noexcept { return video_player_; }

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
    std::uint64_t store_event_seq() const noexcept {
        return store_event_seq_.load(std::memory_order_acquire);
    }
    std::string last_store_event_json() const;
    std::vector<std::string> take_store_events_since(std::uint64_t& in_out_seq) const;

private:
    static void on_core_progress(
        const char* pack_id,
        uint32_t chunks_done,
        uint32_t chunks_total,
        void* user_data);
    static void on_core_status(int status_code, const char* message, void* user_data);
    static void on_core_event(const char* event_type, const char* json_payload, void* user_data);

    void poller_loop();
    void set_status_banner(std::string msg);
    void save_profile_state_best_effort() const;
    bool seller_mount_pack_internal(
        const SellerMountPackRequest& req,
        bool write_manifest,
        bool publish_to_server,
        bool persist_after,
        std::string& out_error,
        const std::atomic<bool>* cancel_flag = nullptr,
        const std::function<void(std::string_view)>& on_stage = {});

    mutable std::mutex state_mu_;
    DesktopConfig config_;
    ControlPlaneClient api_client_;
    CoreNode* core_node_{nullptr};

    std::atomic<bool> running_{false};
    std::atomic<bool> server_connected_{false};
    std::atomic<bool> store_open_{false};

    std::vector<MountedPackView> mounted_packs_;
    std::vector<OnlineStoreEntry> online_stores_;
    BuyerOwnedApiResponse owned_packs_{};
    std::vector<OwnedPackEntry> archived_library_packs_;
    WalletBalanceInfo wallet_balance_{};
    SellerSalesApiResponse seller_sales_{};
    BuyerInvoicesApiResponse buyer_invoices_{};
    std::vector<LibraryTrack> library_tracks_;
    RelayStats relay_stats_{};
    std::string last_status_banner_;
    std::vector<DuplicatePackWarning> duplicate_warnings_;
    std::vector<ToastNotification> toasts_;
    std::uint64_t next_toast_id_{1};
    std::vector<AdminNoticeEntry> admin_notices_;
    std::unordered_set<std::string> dismissed_notice_ids_;
    std::vector<SeriesEntry> series_list_;
    NotificationsListApiResponse drop_notifications_{};
    std::atomic<bool> force_refresh_ledger_{false};
    std::atomic<std::uint64_t> store_event_seq_{0};
    std::string last_store_event_json_;
    std::deque<std::pair<std::uint64_t, std::string>> store_events_;
    std::filesystem::path store_icon_path_;
    std::string store_icon_b64_;
    struct PackMetaCacheEntry {
        std::string title;
        std::string artist;
    };
    std::unordered_map<std::string, PackMetaCacheEntry> pack_meta_cache_;

    mutable std::mutex pull_mu_;
    std::condition_variable pull_cv_;
    std::atomic<std::uint64_t> next_pull_job_id_{1};
    PullProgressState pull_progress_{};
    std::chrono::steady_clock::time_point pull_started_at_{};
    std::thread pull_thread_;

    mutable std::mutex mount_mu_;
    std::condition_variable mount_cv_;
    MountProgressState mount_progress_{};
    std::atomic<bool> mount_cancel_{false};
    std::thread mount_thread_;

    std::mutex poller_mu_;
    std::condition_variable poller_cv_;
    std::thread poller_thread_;

    AudioPlayer audio_player_;
    VideoPlayer video_player_;
    EqualizerSettings eq_settings_{};
};

} // namespace desktop
