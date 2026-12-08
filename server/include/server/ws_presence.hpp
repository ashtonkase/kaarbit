#pragma once

#include "server/ban_cache.hpp"
#include "server/geoip.hpp"

#include <boost/asio/any_io_executor.hpp>
#include <boost/asio/awaitable.hpp>
#include <boost/beast/core/tcp_stream.hpp>
#include <boost/beast/http/message.hpp>
#include <boost/beast/http/string_body.hpp>
#include <boost/beast/websocket/stream.hpp>

#include <array>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace boost::redis {
class connection;
struct config;
} // namespace boost::redis

namespace control_plane {

struct OnlinePackInfo {
    std::string pack_id;
    std::string seller_id;
    std::string title;
    std::string artist;
    std::string media_type{"MUSIC"};
    bool is_trailer{false};
    std::string trailer_pack_id;
    std::string cover_art_b64;
    std::int64_t price_cents{1000};
    std::string description;
    std::string preview_track_rel_path;
    std::string file_name;
    std::uint32_t file_count{1};
    std::vector<std::string> track_names;
    std::vector<std::string> tags;
    std::int64_t announced_at_unix{0};
    bool is_owned{false};
    bool is_creator{false};
    bool is_archived{false};
    bool seeder_online{true};
    std::int32_t remaining_free_downloads{0};
    std::int64_t next_redownload_fee_cents{0};
    std::int64_t created_at_unix{0};
    std::int64_t created_at_us{0};
    std::int32_t sales_7d{0};
    std::int32_t total_sales{0};
    double pack_avg_rating{0.0};
    std::int32_t pack_rating_count{0};
    double bayesian_rating{0.0};
    double trending_score{0.0};
    std::string series_id;
    std::string series_title;
    std::int32_t episode_number{0};
};

struct OnlineStoreInfo {
    std::string store_id;
    std::string seller_id;
    std::string peer_id;
    std::string store_name;
    std::string store_icon_b64;
    std::int64_t last_heartbeat_unix{0};
    std::string reputation_tag{"New Seller"};
    double avg_rating{0.0};
    std::int32_t rating_count{0};
    std::int32_t verified_sales_count{0};
    std::int64_t newest_pack_unix{0};
    double bayesian_rating{0.0};
    double trending_score{0.0};
    std::int32_t sales_7d{0};
    std::int64_t newest_created_us{0};
    std::vector<OnlinePackInfo> packs;
};

struct RegionalNodeBreakdown {
    std::string region;
    std::string country_code;
    std::uint64_t active_nodes{0};
    std::uint64_t sellers{0};
    std::uint64_t buyers{0};
    std::uint64_t relays{0};
    double percentage{0.0};
};

struct NodeTelemetrySnapshot {
    std::uint64_t active_ws_connections{0};
    std::uint64_t active_nodes{0};
    std::uint64_t active_sellers{0};
    std::uint64_t active_buyers{0};
    std::uint64_t active_relays{0};
    std::uint64_t online_stores_count{0};
    std::vector<RegionalNodeBreakdown> regional_breakdown;
};

struct OnlineStoresResult {
    bool ok{false};
    std::string error_message;
    std::vector<OnlineStoreInfo> stores;
};

struct PackSeederInfo {
    std::string peer_id;
    std::string seller_id;
    std::string store_id;
    std::string role;
    std::string title;
    std::string artist;
    std::string media_type{"MUSIC"};
    bool is_trailer{false};
    std::string trailer_pack_id;
    std::string cover_art_b64;
    std::int64_t price_cents{1000};
    std::string description;
    std::string preview_track_rel_path;
    std::string file_name;
    std::uint32_t file_count{1};
    std::vector<std::string> track_names;
    std::vector<std::string> tags;
    std::int64_t announced_at_unix{0};
};

class WsSession;

class PresenceService : public std::enable_shared_from_this<PresenceService> {
public:
    static constexpr std::int64_t kStoreOnlineTtlSeconds = 30;
    static constexpr std::int64_t kExpectedHeartbeatIntervalSeconds = 15;

    PresenceService(
        boost::asio::any_io_executor executor,
        std::string redis_host,
        std::string redis_port,
        std::chrono::milliseconds redis_timeout,
        bool enable_redis,
        std::array<std::uint8_t, 32> ed25519_public_key = {},
        std::shared_ptr<BanCache> ban_cache = {});

    ~PresenceService();

    PresenceService(const PresenceService&) = delete;
    PresenceService& operator=(const PresenceService&) = delete;

    void set_user_exists_validator(
        std::function<boost::asio::awaitable<bool>(std::string)> validator) {
        std::lock_guard lock(sessions_mutex_);
        user_exists_validator_ = std::move(validator);
    }

    boost::asio::awaitable<bool> verify_user_exists(std::string user_id) const;

    void start();
    void stop();

    const std::array<std::uint8_t, 32>& ed25519_public_key() const noexcept {
        return ed25519_public_key_;
    }

    const std::string& public_key_hex() const noexcept {
        return public_key_hex_;
    }

    boost::asio::awaitable<bool> refresh_store_heartbeat(
        std::string store_id,
        std::string seller_id,
        std::string peer_id,
        std::string store_name = {},
        std::string store_icon_b64 = {});

    boost::asio::awaitable<bool> remove_store_online(std::string store_id);

    boost::asio::awaitable<OnlineStoresResult> list_online_stores(
        std::string_view media_type_filter = {},
        std::string_view search_query = {});

    boost::asio::awaitable<void> handle_websocket(
        boost::beast::websocket::stream<boost::beast::tcp_stream> ws,
        boost::beast::http::request<boost::beast::http::string_body> upgrade_req,
        std::string remote_ip = {});

    void register_active_session(const std::shared_ptr<WsSession>& session);
    void unregister_active_session(const WsSession* session);

    boost::asio::awaitable<std::size_t> disconnect_user(
        const std::string& user_id,
        const std::string& reason);

    boost::asio::awaitable<std::size_t> disconnect_banned_ips(
        const BanCache& ban_cache,
        const std::string& reason);

    std::size_t push_admin_message(
        const std::string& message_id,
        const std::string& target_user_id,
        const std::string& title,
        const std::string& body,
        const std::string& created_at_utc);

    boost::asio::awaitable<std::string> check_redis_status();

    NodeTelemetrySnapshot collect_node_telemetry(const GeoIpService& geoip) const;

    bool relay_signal_to_peer(const std::string& target_peer_id, std::string payload);

    void register_peer_session(const std::string& peer_id, const std::shared_ptr<WsSession>& session);
    void unregister_peer_session(const std::string& peer_id, const WsSession* session);

    void announce_pack(
        const std::string& pack_id,
        const std::string& peer_id,
        const std::string& role,
        const OnlinePackInfo& metadata = {},
        const std::string& seller_id = {},
        const std::string& store_id = {},
        bool is_update = false);
    void unannounce_pack(const std::string& pack_id, const std::string& peer_id, const std::string& role);
    void remove_peer_announcements(const std::string& peer_id, const std::string& role_filter = {});
    std::optional<PackSeederInfo> find_seeder(const std::string& pack_id, const std::string& preferred_seller_id);

    bool publish_relay_key(const std::string& pack_id, const std::string& seller_id, const std::string& canonical_key_hex);
    std::optional<std::string> get_relay_key(const std::string& pack_id);
    std::optional<std::string> lookup_pack_title(const std::string& pack_id);
    bool has_seller_trailer(const std::string& trailer_pack_id, const std::string& peer_id) const;
    bool is_pack_mounted_by_seller(const std::string& pack_id, const std::string& seller_id) const;
    bool is_store_online(const std::string& store_or_seller_id) const;
    std::optional<OnlineStoreInfo> resolve_live_store_identity(const std::string& id) const;
    std::size_t broadcast_store_event(
        const std::string& event_type,
        const std::string& store_id,
        const std::string& seller_id,
        const std::string& pack_id = {},
        const std::string& action = {},
        const std::string& exclude_peer_id = {});

    void notify_purchase_confirmed(
        const std::string& event_kind,
        const std::string& receipt_id,
        const std::string& buyer_id,
        const std::string& seller_id,
        const std::string& pack_id,
        const std::string& pack_title,
        std::int64_t amount_cents,
        std::int32_t download_count);

    void notify_download_completed(
        const std::string& receipt_id,
        const std::string& buyer_id,
        const std::string& seller_id,
        const std::string& pack_id,
        const std::string& pack_title,
        const std::string& file_name);

    std::size_t notify_wallet_credited(
        const std::string& buyer_id,
        const std::string& provider,
        const std::string& reference,
        std::int64_t credited_cents,
        std::int64_t balance_cents,
        const std::string& currency,
        std::int64_t original_amount_minor);

    std::size_t notify_milestone_unlocked(
        const std::string& creator_id,
        const std::string& milestone_id,
        const std::string& milestone_key,
        const std::string& headline,
        const std::string& subtitle,
        const std::string& metadata_json,
        const std::string& unlocked_at_utc);

    std::size_t notify_payout_event(
        const std::string& creator_id,
        const std::string& payout_id,
        const std::string& status,
        const std::string& reference,
        const std::string& message);

    std::size_t broadcast_spotlight_updated(const std::string& category);

private:
    struct RelayKeyEntry {
        std::string seller_id;
        std::string canonical_key_hex;
    };

    struct OnlineStoreEntry {
        OnlineStoreInfo info;
        std::chrono::steady_clock::time_point expires_at;
    };

    void populate_store_packs_locked(
        OnlineStoreInfo& store,
        std::string_view media_type_filter,
        std::string_view search_query) const;

    boost::asio::any_io_executor executor_;
    std::string redis_host_;
    std::string redis_port_;
    std::chrono::milliseconds redis_timeout_;
    bool enable_redis_{true};
    bool started_{false};
    std::array<std::uint8_t, 32> ed25519_public_key_{};
    std::string public_key_hex_;
    std::shared_ptr<BanCache> ban_cache_;

    std::shared_ptr<boost::redis::connection> redis_conn_;
    std::unique_ptr<boost::redis::config> redis_cfg_;

    mutable std::mutex sessions_mutex_;
    std::unordered_map<const WsSession*, std::weak_ptr<WsSession>> active_sessions_;
    std::unordered_map<std::string, std::weak_ptr<WsSession>> peer_sessions_;
    std::unordered_map<std::string, std::vector<PackSeederInfo>> pack_seeders_;
    std::unordered_map<std::string, RelayKeyEntry> pack_relay_keys_;
    std::unordered_map<std::string, OnlineStoreEntry> online_stores_;
    std::function<boost::asio::awaitable<bool>(std::string)> user_exists_validator_;
};

} // namespace control_plane
