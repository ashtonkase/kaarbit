#pragma once

#include "libcore.h"
#include "watermark.hpp"

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace rtc {
class WebSocket;
} // namespace rtc

namespace p2p::core {

struct InboundPeerSession;
struct OutboundAttempt;

class NodeEngine : public std::enable_shared_from_this<NodeEngine> {
public:
    NodeEngine(
        std::string control_plane_ws_url,
        std::string auth_jwt,
        std::filesystem::path storage_dir);

    ~NodeEngine();

    NodeEngine(const NodeEngine&) = delete;
    NodeEngine& operator=(const NodeEngine&) = delete;

    void shutdown();

    void set_event_callback(CoreEventCb cb, void* user_data);
    int set_download_dir(const std::filesystem::path& download_dir);
    int connect_presence();

    int seller_mount_folder(const std::string& pack_id, const std::filesystem::path& folder_path);
    int seller_unmount_pack(const std::string& pack_id);
    int seller_set_store_meta(std::string store_name, std::string store_icon_b64);
    int seller_set_store_open(bool is_open);

    int buyer_pull_pack(
        const std::string& pack_id,
        const std::uint8_t* receipt_token,
        std::size_t token_len,
        CoreProgressCb progress_cb,
        CoreStatusCb status_cb,
        void* user_data);

    int relay_configure(bool enabled, std::uint32_t max_upload_kbps, std::uint64_t max_cache_bytes);

    // Internal callbacks used by session objects
    bool send_ws_text(const std::string& json_payload);

    struct MountedPack {
        std::string pack_id;
        std::filesystem::path folder_path;
        std::filesystem::path source_wav_path;
        std::string file_name;
        std::string title;
        std::string artist;
        std::string media_type{"MUSIC"};
        bool is_trailer{false};
        std::string trailer_pack_id;
        std::string cover_art_b64;
        std::int64_t price_cents{1000};
        std::string description;
        std::string preview_track_rel_path;
        std::uint32_t file_count{1};
        std::vector<std::filesystem::path> media_files;
        std::vector<std::string> media_rel_paths;
        std::vector<std::string> tags;
        CanonicalKey canonical_key{};
    };

    struct RelayCachedPack {
        std::string pack_id;
        std::filesystem::path encrypted_path;
        std::string file_name;
        std::uint64_t size_bytes{0};
    };

    bool lookup_trusted_pubkey(std::array<std::uint8_t, 32>& out_pk) const;
    bool lookup_seller_pack(const std::string& pack_id, MountedPack& out_pack) const;
    bool lookup_relay_pack(const std::string& pack_id, RelayCachedPack& out_pack, std::uint32_t& out_max_kbps) const;

    const std::string& peer_id() const noexcept { return peer_id_; }
    std::uint32_t active_connections() const;
    const std::filesystem::path& storage_dir() const noexcept { return storage_dir_; }
    bool is_stopping() const noexcept { return stopping_.load(std::memory_order_acquire); }
    std::mutex& canonical_prep_mutex() noexcept { return canonical_prep_mutex_; }

private:
    struct SeederQueryResult {
        bool ready{false};
        bool ok{false};
        std::string pack_id;
        std::string peer_id;
        std::string role;
    };

    struct RelayKeyQueryResult {
        bool ready{false};
        bool ok{false};
        std::string detail;
        std::string pack_id;
        std::string receipt_id;
        std::string canonical_key_hex;
    };

    bool ensure_ws_connected(bool* out_newly_connected = nullptr);
    void close_ws_locked();
    void handle_ws_message(const std::string& raw_text);
    void handle_incoming_sdp_offer(
        const std::string& from_peer_id,
        const std::string& sdp,
        const std::string& pack_id,
        const std::string& receipt_id);

    bool query_seeder(
        const std::string& pack_id,
        const std::string& seller_id,
        std::string& out_peer_id,
        std::string& out_role);

    bool request_relay_decryption_key(
        const std::string& pack_id,
        const std::string& receipt_id,
        const std::string& receipt_token_json,
        CanonicalKey& out_key,
        std::string& out_error);

    std::size_t announce_all_seller_packs();
    void scan_relay_cache_locked();
    void announce_all_relay_packs();
    bool store_relay_canonical_blob(
        const std::string& pack_id,
        const std::string& file_name,
        const std::filesystem::path& source_enc_path,
        std::string& out_error);

    void close_all_inbound_sessions();
    void heartbeat_loop();

    std::string control_plane_ws_url_;
    std::string peer_id_;
    std::filesystem::path storage_dir_;
    std::filesystem::path download_dir_;

    std::atomic<bool> stopping_{false};

    // WebSocket state
    mutable std::mutex ws_mutex_;
    std::condition_variable ws_cv_;
    std::shared_ptr<rtc::WebSocket> ws_;
    bool ws_open_{false};
    bool ws_registered_{false};
    bool has_control_plane_pubkey_{false};
    std::array<std::uint8_t, 32> control_plane_pubkey_{};
    std::uint64_t heartbeat_ack_seq_{0};
    std::uint64_t pack_announced_seq_{0};
    SeederQueryResult seeder_query_{};
    RelayKeyQueryResult relay_key_query_{};

    // Seller & Relay state
    mutable std::mutex state_mutex_;
    std::mutex canonical_prep_mutex_;
    bool store_open_{false};
    std::string store_name_;
    std::string store_icon_b64_;
    std::unordered_map<std::string, MountedPack> mounted_packs_;

    bool relay_enabled_{false};
    std::uint32_t relay_max_upload_kbps_{0};
    std::uint64_t relay_max_cache_bytes_{0};
    std::unordered_map<std::string, RelayCachedPack> relay_packs_;

    // Active P2P sessions
    mutable std::mutex sessions_mutex_;
    std::unordered_map<std::string, std::shared_ptr<InboundPeerSession>> inbound_sessions_;
    std::weak_ptr<OutboundAttempt> active_outbound_;

    // Seller heartbeat thread
    std::mutex hb_mutex_;
    std::condition_variable hb_cv_;
    std::thread hb_thread_;

    // Live WebSocket event callback
    mutable std::mutex event_cb_mutex_;
    CoreEventCb event_cb_{nullptr};
    void* event_cb_user_data_{nullptr};
};

} // namespace p2p::core
