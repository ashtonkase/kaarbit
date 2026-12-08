#include "server/ws_presence.hpp"
#include "server/crypto.hpp"

#include <algorithm>
#include <boost/asio/as_tuple.hpp>
#include <boost/asio/cancel_after.hpp>
#include <boost/asio/co_spawn.hpp>
#include <boost/asio/detached.hpp>
#include <boost/asio/post.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/asio/strand.hpp>
#include <boost/asio/use_awaitable.hpp>
#include <boost/beast/core/buffers_to_string.hpp>
#include <boost/beast/core/flat_buffer.hpp>
#include <boost/redis/config.hpp>
#include <boost/redis/connection.hpp>
#include <boost/redis/ignore.hpp>
#include <boost/redis/logger.hpp>
#include <boost/redis/request.hpp>
#include <boost/redis/response.hpp>
#include <glaze/json.hpp>

#include <cmath>
#include <cctype>
#include <chrono>
#include <deque>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace control_plane {

namespace asio = boost::asio;
namespace beast = boost::beast;
namespace http = beast::http;
namespace websocket = beast::websocket;
namespace redis = boost::redis;

namespace detail {

struct WsInboundMessage {
    std::string type;
    std::string peer_id;
    std::string role;
    std::string store_id;
    std::string seller_id;
    std::string buyer_id;
    std::string target_peer_id;
    std::string sdp;
    std::string candidate;
    std::string sdp_mid;
    std::int32_t sdp_mline_index{0};
    std::string pack_id;
    std::string receipt_id;
    std::string canonical_key_hex;
    std::string title;
    std::string artist;
    std::string media_type;
    bool is_trailer{false};
    std::string trailer_pack_id;
    std::string cover_art_b64;
    std::string store_name;
    std::string store_icon_b64;
    std::int64_t price_cents{1000};
    std::string description;
    std::string preview_track_rel_path;
    std::string file_name;
    std::uint32_t file_count{1};
    std::vector<std::string> track_names;
    std::vector<std::string> tags;
    SignedReceiptToken receipt_token{};
};

struct WsAckMessage {
    std::string type;
    std::string status;
    std::string error;
    std::string reason;
    std::string detail;
    std::int64_t ttl_seconds{0};
    std::string public_key_hex;
};

struct WsSeederInfoMessage {
    std::string type;
    std::string status;
    std::string pack_id;
    std::string peer_id;
    std::string role;
};

struct WsRelayKeyRespMessage {
    std::string type;
    std::string status;
    std::string detail;
    std::string pack_id;
    std::string receipt_id;
    std::string canonical_key_hex;
};

struct WsRelayEnvelope {
    std::string type;
    std::string from_peer_id;
    std::string target_peer_id;
    std::string sdp;
    std::string candidate;
    std::string sdp_mid;
    std::int32_t sdp_mline_index{0};
    std::string pack_id;
    std::string receipt_id;
};

struct WsPurchaseConfirmedEvent {
    std::string type{"purchase_confirmed"};
    std::string event_kind;
    std::string receipt_id;
    std::string buyer_id;
    std::string seller_id;
    std::string pack_id;
    std::string pack_title;
    std::int64_t amount_cents{0};
    std::int32_t download_count{1};
};

struct WsDownloadCompletedEvent {
    std::string type{"download_completed"};
    std::string receipt_id;
    std::string buyer_id;
    std::string seller_id;
    std::string pack_id;
    std::string pack_title;
    std::string file_name;
};

struct WsAdminMessageEvent {
    std::string type{"admin_message"};
    std::string message_id;
    std::string target_user_id;
    bool is_broadcast{false};
    std::string title;
    std::string body;
    std::string created_at_utc;
};

struct WsWalletCreditedEvent {
    std::string type{"wallet_credited"};
    std::string buyer_id;
    std::string provider;
    std::string reference;
    std::int64_t credited_cents{0};
    std::int64_t balance_cents{0};
    std::string currency;
    std::int64_t original_amount_minor{0};
};

struct WsStoreSyncEvent {
    std::string type;
    std::string action;
    std::string store_id;
    std::string seller_id;
    std::string pack_id;
    std::int64_t timestamp_unix{0};
};

} // namespace detail

namespace {

constexpr std::string_view kStoreKeyPrefix = "store:";
constexpr std::string_view kStoreKeySuffix = ":online";

using detail::WsAckMessage;
using detail::WsAdminMessageEvent;
using detail::WsDownloadCompletedEvent;
using detail::WsInboundMessage;
using detail::WsPurchaseConfirmedEvent;
using detail::WsRelayEnvelope;
using detail::WsRelayKeyRespMessage;
using detail::WsSeederInfoMessage;
using detail::WsStoreSyncEvent;
using detail::WsWalletCreditedEvent;

std::int64_t unix_now_seconds() noexcept {
    return std::chrono::duration_cast<std::chrono::seconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

std::string make_store_online_key(std::string_view store_id) {
    std::string key;
    key.reserve(kStoreKeyPrefix.size() + store_id.size() + kStoreKeySuffix.size());
    key.append(kStoreKeyPrefix);
    key.append(store_id);
    key.append(kStoreKeySuffix);
    return key;
}

std::string extract_store_id_from_key(std::string_view key) {
    if (key.size() > kStoreKeyPrefix.size() + kStoreKeySuffix.size() &&
        key.starts_with(kStoreKeyPrefix) && key.ends_with(kStoreKeySuffix)) {
        return std::string(
            key.substr(kStoreKeyPrefix.size(),
                       key.size() - kStoreKeyPrefix.size() - kStoreKeySuffix.size()));
    }
    return std::string(key);
}

template <class T>
std::string to_json_string(const T& value) {
    std::string out;
    (void)glz::write_json(value, out);
    return out;
}

std::string to_upper_ascii(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (const char c : sv) {
        out.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(c))));
    }
    return out;
}

bool icontains(std::string_view haystack, std::string_view needle) noexcept {
    if (needle.empty()) {
        return true;
    }
    if (haystack.size() < needle.size()) {
        return false;
    }
    const auto it = std::search(
        haystack.begin(), haystack.end(),
        needle.begin(), needle.end(),
        [](char a, char b) {
            return std::tolower(static_cast<unsigned char>(a)) ==
                   std::tolower(static_cast<unsigned char>(b));
        });
    return it != haystack.end();
}

bool ids_match_ci(std::string_view a, std::string_view b) noexcept {
    if (a.empty() || b.empty() || a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

} // namespace

class WsSession : public std::enable_shared_from_this<WsSession> {
public:
    WsSession(
        websocket::stream<beast::tcp_stream> ws,
        std::shared_ptr<PresenceService> presence,
        std::shared_ptr<BanCache> ban_cache,
        std::string remote_ip)
        : strand_(asio::make_strand(ws.get_executor())),
          ws_(std::move(ws)),
          presence_(std::move(presence)),
          ban_cache_(std::move(ban_cache)),
          remote_ip_(std::move(remote_ip)),
          write_signal_(strand_) {
        write_signal_.expires_at(asio::steady_timer::time_point::max());
    }

    asio::strand<asio::any_io_executor> strand() const noexcept {
        return strand_;
    }

    const std::string& remote_ip() const noexcept { return remote_ip_; }
    std::string peer_id_copy() const {
        std::lock_guard lock(meta_mu_);
        return peer_id_;
    }
    std::string seller_id_copy() const {
        std::lock_guard lock(meta_mu_);
        return seller_id_;
    }
    std::string store_id_copy() const {
        std::lock_guard lock(meta_mu_);
        return store_id_;
    }
    std::string role_copy() const {
        std::lock_guard lock(meta_mu_);
        return role_;
    }

    void force_close() {
        auto self = shared_from_this();
        asio::post(strand_, [self = std::move(self)]() {
            if (self->closed_) {
                return;
            }
            self->closed_ = true;
            self->write_signal_.cancel();
            boost::system::error_code ec;
            beast::get_lowest_layer(self->ws_).socket().shutdown(
                asio::ip::tcp::socket::shutdown_both, ec);
            beast::get_lowest_layer(self->ws_).close();
        });
    }

    void enqueue_text(std::string payload) {
        auto self = shared_from_this();
        asio::post(strand_, [self = std::move(self), payload = std::move(payload)]() mutable {
            if (self->closed_) {
                return;
            }
            self->write_queue_.push_back(std::move(payload));
            self->write_signal_.cancel_one();
        });
    }

    asio::awaitable<void> run(http::request<http::string_body> upgrade_req) {
        ws_.set_option(websocket::stream_base::timeout::suggested(beast::role_type::server));
        ws_.set_option(websocket::stream_base::decorator([](websocket::response_type& res) {
            res.set(http::field::server, "kaarbit-control-plane/0.1");
        }));

        auto [accept_ec] = co_await ws_.async_accept(
            upgrade_req, asio::as_tuple(asio::use_awaitable));
        if (accept_ec) {
            co_return;
        }

        auto self = shared_from_this();
        presence_->register_active_session(self);
        asio::co_spawn(
            strand_,
            [self]() -> asio::awaitable<void> {
                co_await self->writer_loop();
            },
            asio::detached);

        beast::flat_buffer read_buffer;
        for (;;) {
            read_buffer.consume(read_buffer.size());
            auto [read_ec, bytes_read] = co_await ws_.async_read(
                read_buffer, asio::as_tuple(asio::use_awaitable));
            (void)bytes_read;
            if (read_ec) {
                break;
            }

            const std::string raw = beast::buffers_to_string(read_buffer.data());
            co_await handle_inbound_message(raw);
            if (closed_) {
                break;
            }
        }

        closed_ = true;
        write_signal_.cancel();
        presence_->unregister_active_session(this);
        std::string cur_peer;
        std::string cur_store;
        {
            std::lock_guard lock(meta_mu_);
            cur_peer = peer_id_;
            cur_store = store_id_;
        }
        if (!cur_peer.empty()) {
            presence_->unregister_peer_session(cur_peer, this);
            presence_->remove_peer_announcements(cur_peer);
        }
        if (!cur_store.empty()) {
            (void)co_await presence_->remove_store_online(cur_store);
        }
    }

private:
    asio::awaitable<void> writer_loop() {
        while (!closed_) {
            if (write_queue_.empty()) {
                auto [wait_ec] = co_await write_signal_.async_wait(
                    asio::as_tuple(asio::use_awaitable));
                (void)wait_ec;
                continue;
            }

            std::string next_msg = std::move(write_queue_.front());
            write_queue_.pop_front();

            ws_.text(true);
            auto [write_ec, bytes_written] = co_await ws_.async_write(
                asio::buffer(next_msg), asio::as_tuple(asio::use_awaitable));
            (void)bytes_written;
            if (write_ec) {
                closed_ = true;
                break;
            }
        }
        co_return;
    }

    asio::awaitable<void> handle_inbound_message(std::string_view raw_json) {
        WsInboundMessage msg{};
        const auto parse_err = glz::read<glz::opts{.error_on_unknown_keys = false}>(msg, raw_json);
        if (parse_err) {
            enqueue_text(to_json_string(WsAckMessage{
                .type = "error",
                .status = "invalid_json",
                .detail = "Failed to parse WebSocket JSON frame",
            }));
            co_return;
        }

        if (ban_cache_) {
            std::string ban_reason;
            if (ban_cache_->is_ip_banned(remote_ip_, &ban_reason)) {
                enqueue_text(to_json_string(WsAckMessage{
                    .type = "error",
                    .status = "banned",
                    .detail = ban_reason.empty() ? "IP address is banned" : ban_reason,
                }));
                force_close();
                co_return;
            }
            const std::string check_peer = !msg.peer_id.empty() ? msg.peer_id : peer_id_;
            if (!check_peer.empty() && ban_cache_->is_user_banned(check_peer, &ban_reason)) {
                enqueue_text(to_json_string(WsAckMessage{
                    .type = "error",
                    .status = "banned",
                    .detail = ban_reason.empty() ? "User is banned" : ban_reason,
                }));
                force_close();
                co_return;
            }
            if (!msg.seller_id.empty() && ban_cache_->is_user_banned(msg.seller_id, &ban_reason)) {
                enqueue_text(to_json_string(WsAckMessage{
                    .type = "error",
                    .status = "banned",
                    .detail = ban_reason.empty() ? "User is banned" : ban_reason,
                }));
                force_close();
                co_return;
            }
        }

        if (msg.type == "register") {
            if (msg.peer_id.empty()) {
                enqueue_text(to_json_string(WsAckMessage{
                    .type = "error",
                    .status = "invalid_request",
                    .detail = "register requires peer_id",
                }));
                co_return;
            }

            if (!peer_id_.empty() && peer_id_ != msg.peer_id) {
                presence_->unregister_peer_session(peer_id_, this);
            }
            {
                std::lock_guard lock(meta_mu_);
                peer_id_ = msg.peer_id;
                if (!msg.role.empty()) {
                    role_ = msg.role;
                } else if (!msg.store_id.empty()) {
                    role_ = "seller";
                } else if (role_.empty()) {
                    role_ = "buyer";
                }
            }
            presence_->register_peer_session(peer_id_, shared_from_this());

            if (!msg.store_id.empty()) {
                {
                    std::lock_guard lock(meta_mu_);
                    store_id_ = msg.store_id;
                    seller_id_ = msg.seller_id.empty() ? msg.peer_id : msg.seller_id;
                }
                (void)co_await presence_->refresh_store_heartbeat(
                    store_id_, seller_id_, peer_id_, msg.store_name, msg.store_icon_b64);
            }

            enqueue_text(to_json_string(WsAckMessage{
                .type = "registered",
                .status = "ok",
                .detail = peer_id_,
                .ttl_seconds = store_id_.empty() ? 0 : PresenceService::kStoreOnlineTtlSeconds,
                .public_key_hex = presence_->public_key_hex(),
            }));
            co_return;
        }

        if (msg.type == "heartbeat") {
            std::string target_store;
            std::string target_seller;
            std::string active_peer;
            {
                std::lock_guard lock(meta_mu_);
                target_store = msg.store_id.empty() ? store_id_ : msg.store_id;
                target_seller = msg.seller_id.empty() ? seller_id_ : msg.seller_id;
                active_peer = peer_id_.empty() ? msg.peer_id : peer_id_;
                if (active_peer.empty()) {
                    active_peer = !target_seller.empty() ? target_seller : target_store;
                }
            }
            if (target_store.empty()) {
                enqueue_text(to_json_string(WsAckMessage{
                    .type = "error",
                    .status = "invalid_request",
                    .detail = "heartbeat requires store_id",
                }));
                co_return;
            }
            bool need_register_peer = false;
            {
                std::lock_guard lock(meta_mu_);
                if (peer_id_.empty() && !active_peer.empty()) {
                    peer_id_ = active_peer;
                    need_register_peer = true;
                }
                store_id_ = target_store;
                seller_id_ = target_seller.empty() ? peer_id_ : target_seller;
                role_ = "seller";
                target_seller = seller_id_;
                active_peer = peer_id_;
            }
            if (need_register_peer) {
                presence_->register_peer_session(active_peer, shared_from_this());
            }

            if (!(co_await presence_->verify_user_exists(target_seller))) {
                enqueue_text(to_json_string(WsAckMessage{
                    .type = "error",
                    .status = "session_invalidated",
                    .error = "session_invalidated",
                    .reason = "user_not_found",
                    .detail = "Session invalidated: user no longer exists",
                }));
                co_return;
            }

            const bool refreshed = co_await presence_->refresh_store_heartbeat(
                target_store, target_seller, active_peer, msg.store_name, msg.store_icon_b64);
            enqueue_text(to_json_string(WsAckMessage{
                .type = "heartbeat_ack",
                .status = refreshed ? "ok" : "redis_unavailable",
                .detail = target_store,
                .ttl_seconds = refreshed ? PresenceService::kStoreOnlineTtlSeconds : 0,
            }));
            co_return;
        }

        if (msg.type == "store_close") {
            std::string target_store;
            std::string active_peer;
            {
                std::lock_guard lock(meta_mu_);
                target_store = msg.store_id.empty() ? store_id_ : msg.store_id;
                active_peer = peer_id_;
                if (!target_store.empty() && target_store == store_id_) {
                    store_id_.clear();
                }
                if (role_ == "seller") {
                    role_ = "buyer";
                }
            }
            if (!target_store.empty()) {
                (void)co_await presence_->remove_store_online(target_store);
            }
            if (!active_peer.empty()) {
                presence_->remove_peer_announcements(active_peer, "seller");
            }
            enqueue_text(to_json_string(WsAckMessage{
                .type = "store_closed",
                .status = "ok",
                .detail = target_store,
            }));
            co_return;
        }

        if (msg.type == "announce_pack") {
            std::string active_peer;
            std::string active_store;
            std::string active_seller;
            const std::string role = msg.role.empty() ? "seller" : msg.role;
            {
                std::lock_guard lock(meta_mu_);
                active_peer = peer_id_.empty() ? msg.peer_id : peer_id_;
                if (role == "relay" || role == "seller") {
                    role_ = role;
                }
                active_store = !msg.store_id.empty() ? msg.store_id : store_id_;
                active_seller = !msg.seller_id.empty()
                    ? msg.seller_id
                    : (seller_id_.empty() ? active_peer : seller_id_);
            }
            if (active_peer.empty() || msg.pack_id.empty()) {
                enqueue_text(to_json_string(WsAckMessage{
                    .type = "error",
                    .status = "invalid_request",
                    .detail = "announce_pack requires registered peer_id and pack_id",
                }));
                co_return;
            }
            {
                const std::string check_uid = !active_seller.empty() ? active_seller : active_peer;
                if (!(co_await presence_->verify_user_exists(check_uid))) {
                    enqueue_text(to_json_string(WsAckMessage{
                        .type = "error",
                        .status = "session_invalidated",
                        .error = "session_invalidated",
                        .reason = "user_not_found",
                        .detail = "Session invalidated: user no longer exists",
                    }));
                    co_return;
                }
            }
            if (role == "seller" && active_store.empty()) {
                if (const auto live = presence_->resolve_live_store_identity(active_seller)) {
                    active_store = live->store_id;
                    if (!live->seller_id.empty()) {
                        active_seller = live->seller_id;
                    }
                } else {
                    active_store = active_seller;
                }
                std::lock_guard lock(meta_mu_);
                if (store_id_.empty()) {
                    store_id_ = active_store;
                }
                if (seller_id_.empty()) {
                    seller_id_ = active_seller;
                }
            }
            const std::string media_type = msg.media_type.empty()
                ? std::string("MUSIC")
                : to_upper_ascii(msg.media_type);
            if (media_type != "MUSIC" && media_type != "MOVIE") {
                enqueue_text(to_json_string(WsAckMessage{
                    .type = "error",
                    .status = "invalid_request",
                    .detail = "media_type must be MUSIC or MOVIE",
                }));
                co_return;
            }
            if (msg.cover_art_b64.size() > 131072U) {
                enqueue_text(to_json_string(WsAckMessage{
                    .type = "error",
                    .status = "invalid_request",
                    .detail = "cover_art_b64 exceeds 128 KiB limit",
                }));
                co_return;
            }
            if (role == "seller" && media_type == "MOVIE" && !msg.is_trailer) {
                if (msg.trailer_pack_id.empty() ||
                    !is_valid_uuid(msg.trailer_pack_id) ||
                    msg.trailer_pack_id == msg.pack_id ||
                    !presence_->has_seller_trailer(msg.trailer_pack_id, active_peer)) {
                    enqueue_text(to_json_string(WsAckMessage{
                        .type = "error",
                        .status = "trailer_required",
                        .detail = "MOVIE listings require a published trailer (is_trailer=true) with matching trailer_pack_id",
                    }));
                    co_return;
                }
            }
            if (role == "seller" && !active_store.empty()) {
                (void)co_await presence_->refresh_store_heartbeat(
                    active_store, active_seller, active_peer, msg.store_name, msg.store_icon_b64);
            }
            const std::int64_t effective_price = msg.is_trailer
                ? (msg.price_cents >= 0 ? msg.price_cents : 0)
                : (msg.price_cents > 0 ? msg.price_cents : 1000);
            std::vector<std::string> tracks;
            if (!msg.track_names.empty()) {
                tracks.reserve(std::min<std::size_t>(msg.track_names.size(), 200U));
                for (std::size_t idx = 0; idx < msg.track_names.size() && idx < 200U; ++idx) {
                    tracks.push_back(msg.track_names[idx]);
                }
            }
            std::vector<std::string> clean_tags;
            if (!msg.tags.empty()) {
                clean_tags.reserve(std::min<std::size_t>(msg.tags.size(), 5U));
                for (const auto& t : msg.tags) {
                    if (!t.empty() && clean_tags.size() < 5U) {
                        clean_tags.push_back(t);
                    }
                }
            }
            const OnlinePackInfo meta{
                .pack_id = msg.pack_id,
                .seller_id = active_seller,
                .title = msg.title,
                .artist = msg.artist,
                .media_type = media_type,
                .is_trailer = msg.is_trailer,
                .trailer_pack_id = msg.trailer_pack_id,
                .cover_art_b64 = msg.cover_art_b64,
                .price_cents = effective_price,
                .description = msg.description,
                .preview_track_rel_path = msg.preview_track_rel_path,
                .file_name = msg.file_name,
                .file_count = msg.file_count > 0U ? msg.file_count : 1U,
                .track_names = std::move(tracks),
                .tags = std::move(clean_tags),
                .announced_at_unix = unix_now_seconds(),
            };
            presence_->announce_pack(msg.pack_id, active_peer, role, meta, active_seller, active_store);
            enqueue_text(to_json_string(WsAckMessage{
                .type = "pack_announced",
                .status = "ok",
                .detail = msg.pack_id,
            }));
            co_return;
        }

        if (msg.type == "unannounce_pack") {
            const std::string active_peer = peer_id_.empty() ? msg.peer_id : peer_id_;
            if (!active_peer.empty()) {
                if (msg.pack_id.empty()) {
                    presence_->remove_peer_announcements(active_peer, msg.role);
                } else {
                    presence_->unannounce_pack(msg.pack_id, active_peer, msg.role);
                }
            }
            enqueue_text(to_json_string(WsAckMessage{
                .type = "pack_unannounced",
                .status = "ok",
                .detail = msg.pack_id,
            }));
            co_return;
        }

        if (msg.type == "find_seeder") {
            if (msg.pack_id.empty()) {
                enqueue_text(to_json_string(WsSeederInfoMessage{
                    .type = "seeder_info",
                    .status = "invalid_request",
                    .pack_id = msg.pack_id,
                }));
                co_return;
            }
            const auto found = presence_->find_seeder(msg.pack_id, msg.seller_id);
            if (!found) {
                enqueue_text(to_json_string(WsSeederInfoMessage{
                    .type = "seeder_info",
                    .status = "offline",
                    .pack_id = msg.pack_id,
                }));
                co_return;
            }
            enqueue_text(to_json_string(WsSeederInfoMessage{
                .type = "seeder_info",
                .status = "ok",
                .pack_id = msg.pack_id,
                .peer_id = found->peer_id,
                .role = found->role,
            }));
            co_return;
        }

        if (msg.type == "publish_relay_key") {
            const std::string active_peer = peer_id_.empty() ? msg.peer_id : peer_id_;
            if (active_peer.empty() || msg.pack_id.empty() ||
                !presence_->publish_relay_key(msg.pack_id, active_peer, msg.canonical_key_hex)) {
                enqueue_text(to_json_string(WsAckMessage{
                    .type = "error",
                    .status = "invalid_request",
                    .detail = "publish_relay_key requires valid pack_id and 64-char hex canonical_key_hex",
                }));
                co_return;
            }
            enqueue_text(to_json_string(WsAckMessage{
                .type = "relay_key_published",
                .status = "ok",
                .detail = msg.pack_id,
            }));
            co_return;
        }

        if (msg.type == "relay_key_req") {
            if (msg.pack_id.empty() || msg.receipt_id.empty()) {
                enqueue_text(to_json_string(WsRelayKeyRespMessage{
                    .type = "relay_key_resp",
                    .status = "invalid_request",
                    .detail = "relay_key_req requires pack_id and receipt_id",
                    .pack_id = msg.pack_id,
                    .receipt_id = msg.receipt_id,
                }));
                co_return;
            }

            if (msg.receipt_token.pack_id != msg.pack_id ||
                msg.receipt_token.receipt_id != msg.receipt_id ||
                !verify_signed_receipt_token(msg.receipt_token, presence_->ed25519_public_key())) {
                enqueue_text(to_json_string(WsRelayKeyRespMessage{
                    .type = "relay_key_resp",
                    .status = "unauthorized",
                    .detail = "Ed25519 ReceiptToken verification failed",
                    .pack_id = msg.pack_id,
                    .receipt_id = msg.receipt_id,
                }));
                co_return;
            }

            const auto key_hex = presence_->get_relay_key(msg.pack_id);
            if (!key_hex) {
                enqueue_text(to_json_string(WsRelayKeyRespMessage{
                    .type = "relay_key_resp",
                    .status = "not_found",
                    .detail = "Canonical relay key not registered for pack",
                    .pack_id = msg.pack_id,
                    .receipt_id = msg.receipt_id,
                }));
                co_return;
            }

            enqueue_text(to_json_string(WsRelayKeyRespMessage{
                .type = "relay_key_resp",
                .status = "ok",
                .detail = "verified",
                .pack_id = msg.pack_id,
                .receipt_id = msg.receipt_id,
                .canonical_key_hex = *key_hex,
            }));
            co_return;
        }

        if (msg.type == "sdp_offer" || msg.type == "sdp_answer" || msg.type == "ice_candidate") {
            if (msg.target_peer_id.empty()) {
                enqueue_text(to_json_string(WsAckMessage{
                    .type = "error",
                    .status = "invalid_request",
                    .detail = "signaling message requires target_peer_id",
                }));
                co_return;
            }

            const WsRelayEnvelope envelope{
                .type = msg.type,
                .from_peer_id = peer_id_.empty() ? msg.peer_id : peer_id_,
                .target_peer_id = msg.target_peer_id,
                .sdp = msg.sdp,
                .candidate = msg.candidate,
                .sdp_mid = msg.sdp_mid,
                .sdp_mline_index = msg.sdp_mline_index,
                .pack_id = msg.pack_id,
                .receipt_id = msg.receipt_id,
            };

            const bool delivered = presence_->relay_signal_to_peer(
                msg.target_peer_id, to_json_string(envelope));
            if (!delivered) {
                enqueue_text(to_json_string(WsAckMessage{
                    .type = "signal_error",
                    .status = "peer_offline",
                    .detail = msg.target_peer_id,
                }));
            }
            co_return;
        }

        if (msg.type == "download_completed") {
            const std::string active_buyer = !msg.buyer_id.empty()
                ? msg.buyer_id
                : (peer_id_.empty() ? msg.peer_id : peer_id_);
            std::string resolved_title = msg.title;
            if (resolved_title.empty() && !msg.pack_id.empty()) {
                if (const auto looked_up = presence_->lookup_pack_title(msg.pack_id)) {
                    resolved_title = *looked_up;
                }
            }
            presence_->notify_download_completed(
                msg.receipt_id,
                active_buyer,
                msg.seller_id,
                msg.pack_id,
                resolved_title,
                msg.file_name);
            co_return;
        }

        enqueue_text(to_json_string(WsAckMessage{
            .type = "error",
            .status = "unknown_type",
            .detail = msg.type,
        }));
    }

    asio::strand<asio::any_io_executor> strand_;
    websocket::stream<beast::tcp_stream> ws_;
    std::shared_ptr<PresenceService> presence_;
    std::shared_ptr<BanCache> ban_cache_;
    std::string remote_ip_;
    asio::steady_timer write_signal_;
    std::deque<std::string> write_queue_;
    bool closed_{false};

    mutable std::mutex meta_mu_;
    std::string peer_id_;
    std::string store_id_;
    std::string seller_id_;
    std::string role_{"buyer"};
};

PresenceService::PresenceService(
    asio::any_io_executor executor,
    std::string redis_host,
    std::string redis_port,
    std::chrono::milliseconds redis_timeout,
    bool enable_redis,
    std::array<std::uint8_t, 32> ed25519_public_key,
    std::shared_ptr<BanCache> ban_cache)
    : executor_(std::move(executor)),
      redis_host_(std::move(redis_host)),
      redis_port_(std::move(redis_port)),
      redis_timeout_(redis_timeout),
      enable_redis_(enable_redis),
      ed25519_public_key_(ed25519_public_key),
      public_key_hex_(bytes_to_hex(ed25519_public_key_)),
      ban_cache_(std::move(ban_cache)),
      redis_cfg_(std::make_unique<redis::config>()) {
    redis_cfg_->addr.host = redis_host_;
    redis_cfg_->addr.port = redis_port_;
    redis_cfg_->clientname = "kaarbit-control-plane";
    redis_cfg_->reconnect_wait_interval = std::chrono::seconds{1};
    redis_cfg_->health_check_interval = std::chrono::seconds{5};
    redis_cfg_->connect_timeout = redis_timeout_;
    redis_cfg_->resolve_timeout = redis_timeout_;

    redis_conn_ = std::make_shared<redis::connection>(
        executor_, redis::logger{redis::logger::level::disabled});
}

PresenceService::~PresenceService() {
    stop();
}

asio::awaitable<bool> PresenceService::verify_user_exists(std::string user_id) const {
    std::function<asio::awaitable<bool>(std::string)> fn;
    {
        std::lock_guard lock(sessions_mutex_);
        fn = user_exists_validator_;
    }
    if (!fn) {
        co_return true;
    }
    co_return co_await fn(std::move(user_id));
}

void PresenceService::start() {
    if (started_ || !enable_redis_ || !redis_conn_) {
        return;
    }
    started_ = true;

    auto conn = redis_conn_;
    const auto* cfg = redis_cfg_.get();
    conn->async_run(*cfg, [conn](boost::system::error_code) {});
}

void PresenceService::stop() {
    if (redis_conn_) {
        redis_conn_->cancel();
    }
    started_ = false;
}

asio::awaitable<bool> PresenceService::refresh_store_heartbeat(
    std::string store_id,
    std::string seller_id,
    std::string peer_id,
    std::string store_name,
    std::string store_icon_b64) {
    if (store_id.empty()) {
        co_return false;
    }

    if (seller_id.empty()) {
        seller_id = !peer_id.empty() ? peer_id : store_id;
    }
    if (peer_id.empty()) {
        peer_id = seller_id;
    }

    OnlineStoreInfo info{
        .store_id = store_id,
        .seller_id = std::move(seller_id),
        .peer_id = std::move(peer_id),
        .store_name = std::move(store_name),
        .store_icon_b64 = std::move(store_icon_b64),
        .last_heartbeat_unix = unix_now_seconds(),
    };

    bool newly_opened = false;
    {
        std::lock_guard lock(sessions_mutex_);
        const auto now = std::chrono::steady_clock::now();
        std::string canonical_key = store_id;
        auto existing_it = online_stores_.find(canonical_key);
        if (existing_it == online_stores_.end()) {
            for (auto it = online_stores_.begin(); it != online_stores_.end(); ++it) {
                if (it->second.expires_at > now &&
                    (ids_match_ci(it->second.info.seller_id, info.seller_id) ||
                     ids_match_ci(it->second.info.peer_id, info.peer_id))) {
                    existing_it = it;
                    canonical_key = it->first;
                    info.store_id = it->second.info.store_id;
                    break;
                }
            }
        }
        if (existing_it != online_stores_.end()) {
            newly_opened = (existing_it->second.expires_at <= now);
            if (info.store_name.empty()) {
                info.store_name = existing_it->second.info.store_name;
            }
            if (info.store_icon_b64.empty()) {
                info.store_icon_b64 = existing_it->second.info.store_icon_b64;
            }
            if (info.seller_id.empty()) {
                info.seller_id = existing_it->second.info.seller_id;
            }
            if (info.peer_id.empty()) {
                info.peer_id = existing_it->second.info.peer_id;
            }
        } else {
            newly_opened = true;
        }
        online_stores_[canonical_key] = OnlineStoreEntry{
            .info = info,
            .expires_at = now + std::chrono::seconds{kStoreOnlineTtlSeconds},
        };
    }

    if (newly_opened) {
        (void)broadcast_store_event(
            "store_updated",
            info.store_id,
            info.seller_id,
            {},
            "store_opened",
            info.peer_id);
    }

    if (!enable_redis_ || !redis_conn_) {
        co_return true;
    }

    redis::request req;
    req.push("SET", make_store_online_key(store_id), to_json_string(info), "EX", kStoreOnlineTtlSeconds);

    auto [ec, consumed] = co_await redis_conn_->async_exec(
        req,
        redis::ignore,
        asio::cancel_after(redis_timeout_, asio::as_tuple(asio::use_awaitable)));
    (void)consumed;
    (void)ec;
    // In-memory registry is always authoritative fallback when Redis is unavailable.
    co_return true;
}

asio::awaitable<bool> PresenceService::remove_store_online(std::string store_id) {
    if (store_id.empty()) {
        co_return false;
    }

    std::string removed_seller_id;
    std::string removed_peer_id;
    bool was_online = false;
    {
        std::lock_guard lock(sessions_mutex_);
        const auto it = online_stores_.find(store_id);
        if (it != online_stores_.end()) {
            removed_seller_id = it->second.info.seller_id;
            removed_peer_id = it->second.info.peer_id;
            was_online = true;
            online_stores_.erase(it);
        }
    }

    if (was_online) {
        (void)broadcast_store_event(
            "store_updated",
            store_id,
            removed_seller_id.empty() ? store_id : removed_seller_id,
            {},
            "store_closed",
            removed_peer_id);
    }

    if (!enable_redis_ || !redis_conn_) {
        co_return true;
    }

    redis::request req;
    req.push("DEL", make_store_online_key(store_id));

    auto [ec, consumed] = co_await redis_conn_->async_exec(
        req,
        redis::ignore,
        asio::cancel_after(redis_timeout_, asio::as_tuple(asio::use_awaitable)));
    (void)consumed;
    (void)ec;
    co_return true;
}

void PresenceService::populate_store_packs_locked(
    OnlineStoreInfo& store,
    std::string_view media_type_filter,
    std::string_view search_query) const {
    if (store.seller_id.empty()) {
        store.seller_id = !store.peer_id.empty() ? store.peer_id : store.store_id;
    }
    if (store.peer_id.empty()) {
        store.peer_id = !store.seller_id.empty() ? store.seller_id : store.store_id;
    }
    if (store.store_id.empty()) {
        store.store_id = !store.seller_id.empty() ? store.seller_id : store.peer_id;
    }

    auto entry_matches_store = [&](const PackSeederInfo& entry) -> bool {
        if (entry.role != "seller") {
            return false;
        }
        const std::array<std::string_view, 3> entry_ids = {
            entry.peer_id,
            entry.seller_id,
            entry.store_id,
        };
        const std::array<std::string_view, 3> store_ids = {
            store.peer_id,
            store.seller_id,
            store.store_id,
        };
        for (const auto eid : entry_ids) {
            if (eid.empty()) {
                continue;
            }
            for (const auto sid : store_ids) {
                if (ids_match_ci(eid, sid)) {
                    return true;
                }
            }
        }
        return false;
    };

    store.packs.clear();
    std::int64_t max_announced = store.last_heartbeat_unix;
    const std::string filter_upper = to_upper_ascii(media_type_filter);
    for (const auto& [pack_id, entries] : pack_seeders_) {
        for (const auto& entry : entries) {
            if (entry_matches_store(entry)) {
                if (entry.is_trailer) {
                    break;
                }
                const std::string entry_media = entry.media_type.empty()
                    ? std::string("MUSIC")
                    : to_upper_ascii(entry.media_type);
                if (!filter_upper.empty() && filter_upper != "ALL" && entry_media != filter_upper) {
                    break;
                }
                const std::string effective_title = entry.title.empty() ? pack_id : entry.title;
                if (!search_query.empty()) {
                    bool tag_hit = false;
                    for (const auto& tg : entry.tags) {
                        if (icontains(tg, search_query)) {
                            tag_hit = true;
                            break;
                        }
                    }
                    const bool match =
                        tag_hit ||
                        icontains(effective_title, search_query) ||
                        icontains(entry.artist, search_query) ||
                        icontains(entry_media, search_query) ||
                        icontains(store.store_name, search_query) ||
                        icontains(store.store_id, search_query);
                    if (!match) {
                        break;
                    }
                }
                max_announced = std::max(max_announced, entry.announced_at_unix);
                store.packs.push_back(OnlinePackInfo{
                    .pack_id = pack_id,
                    .seller_id = !entry.seller_id.empty() ? entry.seller_id : store.seller_id,
                    .title = effective_title,
                    .artist = entry.artist,
                    .media_type = entry_media,
                    .is_trailer = entry.is_trailer,
                    .trailer_pack_id = entry.trailer_pack_id,
                    .cover_art_b64 = entry.cover_art_b64,
                    .price_cents = entry.price_cents > 0 ? entry.price_cents : 1000,
                    .description = entry.description,
                    .preview_track_rel_path = entry.preview_track_rel_path,
                    .file_name = entry.file_name,
                    .file_count = entry.file_count > 0U ? entry.file_count : 1U,
                    .track_names = entry.track_names,
                    .tags = entry.tags,
                    .announced_at_unix = entry.announced_at_unix,
                    .seeder_online = true,
                });
                break;
            }
        }
    }
    store.newest_pack_unix = max_announced;
}

asio::awaitable<OnlineStoresResult> PresenceService::list_online_stores(
    std::string_view media_type_filter,
    std::string_view search_query) {
    const bool has_filter =
        (!media_type_filter.empty() && to_upper_ascii(media_type_filter) != "ALL") ||
        !search_query.empty();
    OnlineStoresResult out{};
    if (enable_redis_ && redis_conn_) {
        std::vector<std::string> keys;
        std::string cursor = "0";
        bool redis_ok = true;

        for (int iter = 0; iter < 64; ++iter) {
            redis::request scan_req;
            scan_req.push("SCAN", cursor, "MATCH", "store:*:online", "COUNT", 100);

            redis::generic_response scan_resp;
            auto [ec, consumed] = co_await redis_conn_->async_exec(
                scan_req,
                scan_resp,
                asio::cancel_after(redis_timeout_, asio::as_tuple(asio::use_awaitable)));
            (void)consumed;
            if (ec || !scan_resp.has_value()) {
                redis_ok = false;
                break;
            }

            std::string next_cursor = "0";
            bool saw_cursor = false;
            for (const auto& node : scan_resp.value()) {
                if (node.depth == 1 && !saw_cursor &&
                    (node.data_type == redis::resp3::type::blob_string ||
                     node.data_type == redis::resp3::type::simple_string)) {
                    next_cursor = node.value;
                    saw_cursor = true;
                } else if (node.depth == 2 &&
                           (node.data_type == redis::resp3::type::blob_string ||
                            node.data_type == redis::resp3::type::simple_string)) {
                    keys.push_back(node.value);
                }
            }

            cursor = std::move(next_cursor);
            if (cursor == "0") {
                break;
            }
        }

        if (redis_ok && keys.empty()) {
            // Fall through to in-memory registry in case Redis restarted or was temporarily down
            // when a store opened, so /stores/live and /catalog never diverge from live presence.
            const auto now = std::chrono::steady_clock::now();
            std::lock_guard lock(sessions_mutex_);
            for (auto it = online_stores_.begin(); it != online_stores_.end();) {
                if (it->second.expires_at <= now) {
                    it = online_stores_.erase(it);
                } else {
                    OnlineStoreInfo info = it->second.info;
                    populate_store_packs_locked(info, media_type_filter, search_query);
                    if (!has_filter || !info.packs.empty()) {
                        out.stores.push_back(std::move(info));
                    }
                    ++it;
                }
            }
            out.ok = true;
            co_return out;
        }

        if (redis_ok && !keys.empty()) {
            redis::request mget_req;
            mget_req.push_range("MGET", keys);

            redis::response<std::vector<std::optional<std::string>>> mget_resp;
            auto [mget_ec, mget_consumed] = co_await redis_conn_->async_exec(
                mget_req,
                mget_resp,
                asio::cancel_after(redis_timeout_, asio::as_tuple(asio::use_awaitable)));
            (void)mget_consumed;
            if (!mget_ec && std::get<0>(mget_resp).has_value()) {
                const auto& values = std::get<0>(mget_resp).value();
                out.stores.reserve(values.size());
                const auto now = std::chrono::steady_clock::now();
                std::lock_guard lock(sessions_mutex_);
                for (std::size_t i = 0; i < values.size() && i < keys.size(); ++i) {
                    if (!values[i].has_value()) {
                        continue;
                    }
                    OnlineStoreInfo info{};
                    const auto err = glz::read<glz::opts{.error_on_unknown_keys = false}>(info, *values[i]);
                    if (err || info.store_id.empty()) {
                        info.store_id = extract_store_id_from_key(keys[i]);
                    }
                    populate_store_packs_locked(info, media_type_filter, search_query);
                    if (!has_filter || !info.packs.empty()) {
                        out.stores.push_back(std::move(info));
                    }
                }
                for (auto it = online_stores_.begin(); it != online_stores_.end();) {
                    if (it->second.expires_at <= now) {
                        it = online_stores_.erase(it);
                    } else {
                        const bool already_present = std::any_of(
                            out.stores.begin(), out.stores.end(), [&](const OnlineStoreInfo& existing) {
                                return ids_match_ci(existing.store_id, it->second.info.store_id) ||
                                       ids_match_ci(existing.seller_id, it->second.info.seller_id);
                            });
                        if (!already_present) {
                            OnlineStoreInfo info = it->second.info;
                            populate_store_packs_locked(info, media_type_filter, search_query);
                            if (!has_filter || !info.packs.empty()) {
                                out.stores.push_back(std::move(info));
                            }
                        }
                        ++it;
                    }
                }
                out.ok = true;
                co_return out;
            }
        }
    }

    // In-memory TTL fallback (when enable_redis=false or Redis is unavailable in local dev).
    const auto now = std::chrono::steady_clock::now();
    std::lock_guard lock(sessions_mutex_);
    for (auto it = online_stores_.begin(); it != online_stores_.end();) {
        if (it->second.expires_at <= now) {
            it = online_stores_.erase(it);
        } else {
            OnlineStoreInfo info = it->second.info;
            populate_store_packs_locked(info, media_type_filter, search_query);
            if (!has_filter || !info.packs.empty()) {
                out.stores.push_back(std::move(info));
            }
            ++it;
        }
    }
    out.ok = true;
    co_return out;
}

asio::awaitable<void> PresenceService::handle_websocket(
    websocket::stream<beast::tcp_stream> ws,
    http::request<http::string_body> upgrade_req,
    std::string remote_ip) {
    auto session = std::make_shared<WsSession>(
        std::move(ws), shared_from_this(), ban_cache_, std::move(remote_ip));
    co_await asio::co_spawn(
        session->strand(),
        [session, req = std::move(upgrade_req)]() mutable -> asio::awaitable<void> {
            co_await session->run(std::move(req));
        },
        asio::use_awaitable);
}

void PresenceService::register_active_session(const std::shared_ptr<WsSession>& session) {
    if (!session) {
        return;
    }
    std::lock_guard lock(sessions_mutex_);
    active_sessions_[session.get()] = session;
}

void PresenceService::unregister_active_session(const WsSession* session) {
    std::lock_guard lock(sessions_mutex_);
    active_sessions_.erase(session);
}

asio::awaitable<std::size_t> PresenceService::disconnect_user(
    const std::string& user_id,
    const std::string& reason) {
    if (user_id.empty()) {
        co_return 0U;
    }

    std::vector<std::shared_ptr<WsSession>> to_close;
    std::vector<std::string> stores_to_remove;
    {
        std::lock_guard lock(sessions_mutex_);
        for (auto it = active_sessions_.begin(); it != active_sessions_.end();) {
            auto locked = it->second.lock();
            if (!locked) {
                it = active_sessions_.erase(it);
                continue;
            }
            if (locked->peer_id_copy() == user_id || locked->seller_id_copy() == user_id) {
                to_close.push_back(std::move(locked));
            }
            ++it;
        }
        for (const auto& [store_id, entry] : online_stores_) {
            if (entry.info.seller_id == user_id || entry.info.peer_id == user_id ||
                entry.info.store_id == user_id) {
                stores_to_remove.push_back(store_id);
            }
        }
        peer_sessions_.erase(user_id);
    }

    remove_peer_announcements(user_id);
    for (const auto& sid : stores_to_remove) {
        (void)co_await remove_store_online(sid);
    }

    const std::string err_payload = to_json_string(WsAckMessage{
        .type = "error",
        .status = "banned",
        .detail = reason.empty() ? "User banned by administrator" : reason,
    });
    for (const auto& s : to_close) {
        s->enqueue_text(err_payload);
        s->force_close();
    }
    co_return to_close.size();
}

asio::awaitable<std::size_t> PresenceService::disconnect_banned_ips(
    const BanCache& ban_cache,
    const std::string& reason) {
    std::vector<std::shared_ptr<WsSession>> to_close;
    std::vector<std::string> peers_to_evict;
    std::vector<std::string> stores_to_remove;
    {
        std::lock_guard lock(sessions_mutex_);
        for (auto it = active_sessions_.begin(); it != active_sessions_.end();) {
            auto locked = it->second.lock();
            if (!locked) {
                it = active_sessions_.erase(it);
                continue;
            }
            if (ban_cache.is_ip_banned(locked->remote_ip())) {
                const std::string pid = locked->peer_id_copy();
                const std::string sid = locked->store_id_copy();
                if (!pid.empty()) {
                    peers_to_evict.push_back(pid);
                }
                if (!sid.empty()) {
                    stores_to_remove.push_back(sid);
                }
                to_close.push_back(std::move(locked));
            }
            ++it;
        }
        for (const auto& pid : peers_to_evict) {
            peer_sessions_.erase(pid);
        }
    }

    for (const auto& pid : peers_to_evict) {
        remove_peer_announcements(pid);
    }
    for (const auto& sid : stores_to_remove) {
        (void)co_await remove_store_online(sid);
    }

    const std::string err_payload = to_json_string(WsAckMessage{
        .type = "error",
        .status = "banned",
        .detail = reason.empty() ? "IP address banned by administrator" : reason,
    });
    for (const auto& s : to_close) {
        s->enqueue_text(err_payload);
        s->force_close();
    }
    co_return to_close.size();
}

std::size_t PresenceService::push_admin_message(
    const std::string& message_id,
    const std::string& target_user_id,
    const std::string& title,
    const std::string& body,
    const std::string& created_at_utc) {
    const std::string json_payload = to_json_string(WsAdminMessageEvent{
        .type = "admin_message",
        .message_id = message_id,
        .target_user_id = target_user_id,
        .is_broadcast = target_user_id.empty(),
        .title = title,
        .body = body,
        .created_at_utc = created_at_utc,
    });

    std::vector<std::shared_ptr<WsSession>> targets;
    {
        std::lock_guard lock(sessions_mutex_);
        for (auto it = active_sessions_.begin(); it != active_sessions_.end();) {
            auto locked = it->second.lock();
            if (!locked) {
                it = active_sessions_.erase(it);
                continue;
            }
            if (target_user_id.empty() ||
                locked->peer_id_copy() == target_user_id ||
                locked->seller_id_copy() == target_user_id) {
                targets.push_back(std::move(locked));
            }
            ++it;
        }
    }

    for (const auto& s : targets) {
        s->enqueue_text(json_payload);
    }
    return targets.size();
}

asio::awaitable<std::string> PresenceService::check_redis_status() {
    if (!enable_redis_ || !redis_conn_) {
        co_return std::string("disabled");
    }
    redis::request req;
    req.push("PING");
    auto [ec, consumed] = co_await redis_conn_->async_exec(
        req,
        redis::ignore,
        asio::cancel_after(redis_timeout_, asio::as_tuple(asio::use_awaitable)));
    (void)consumed;
    co_return ec ? std::string("unavailable") : std::string("connected");
}

NodeTelemetrySnapshot PresenceService::collect_node_telemetry(const GeoIpService& geoip) const {
    NodeTelemetrySnapshot snap{};
    struct RegionAgg {
        std::string region;
        std::string country_code;
        std::uint64_t active_nodes{0};
        std::uint64_t sellers{0};
        std::uint64_t buyers{0};
        std::uint64_t relays{0};
    };
    std::map<std::string, RegionAgg> agg_map;
    const auto now = std::chrono::steady_clock::now();

    std::lock_guard lock(sessions_mutex_);
    for (const auto& [ptr, weak_s] : active_sessions_) {
        (void)ptr;
        auto s = weak_s.lock();
        if (!s) {
            continue;
        }
        ++snap.active_ws_connections;
        ++snap.active_nodes;

        const std::string role = s->role_copy();
        if (role == "seller") {
            ++snap.active_sellers;
        } else if (role == "relay") {
            ++snap.active_relays;
        } else {
            ++snap.active_buyers;
        }

        const auto geo = geoip.lookup_ip(s->remote_ip());
        const std::string key = geo.region + "|" + geo.country_code;
        auto& agg = agg_map[key];
        if (agg.region.empty()) {
            agg.region = geo.region;
            agg.country_code = geo.country_code;
        }
        ++agg.active_nodes;
        if (role == "seller") {
            ++agg.sellers;
        } else if (role == "relay") {
            ++agg.relays;
        } else {
            ++agg.buyers;
        }
    }

    for (const auto& [store_id, entry] : online_stores_) {
        (void)store_id;
        if (entry.expires_at > now) {
            ++snap.online_stores_count;
        }
    }

    snap.regional_breakdown.reserve(agg_map.size());
    for (const auto& [key, agg] : agg_map) {
        (void)key;
        const double pct = snap.active_nodes > 0U
            ? std::round((static_cast<double>(agg.active_nodes) * 10000.0) /
                         static_cast<double>(snap.active_nodes)) / 100.0
            : 0.0;
        snap.regional_breakdown.push_back(RegionalNodeBreakdown{
            .region = agg.region,
            .country_code = agg.country_code,
            .active_nodes = agg.active_nodes,
            .sellers = agg.sellers,
            .buyers = agg.buyers,
            .relays = agg.relays,
            .percentage = pct,
        });
    }
    return snap;
}

bool PresenceService::relay_signal_to_peer(const std::string& target_peer_id, std::string payload) {
    std::shared_ptr<WsSession> target;
    {
        std::lock_guard lock(sessions_mutex_);
        const auto it = peer_sessions_.find(target_peer_id);
        if (it != peer_sessions_.end()) {
            target = it->second.lock();
            if (!target) {
                peer_sessions_.erase(it);
            }
        }
    }
    if (!target) {
        return false;
    }
    target->enqueue_text(std::move(payload));
    return true;
}

void PresenceService::register_peer_session(
    const std::string& peer_id,
    const std::shared_ptr<WsSession>& session) {
    std::lock_guard lock(sessions_mutex_);
    peer_sessions_[peer_id] = session;
}

void PresenceService::unregister_peer_session(
    const std::string& peer_id,
    const WsSession* session) {
    std::lock_guard lock(sessions_mutex_);
    const auto it = peer_sessions_.find(peer_id);
    if (it != peer_sessions_.end()) {
        const auto locked = it->second.lock();
        if (!locked || locked.get() == session) {
            peer_sessions_.erase(it);
        }
    }
}

void PresenceService::announce_pack(
    const std::string& pack_id,
    const std::string& peer_id,
    const std::string& role,
    const OnlinePackInfo& metadata,
    const std::string& seller_id,
    const std::string& store_id,
    bool is_update) {
    bool should_broadcast = false;
    bool broadcast_as_update = is_update;
    std::string store_id_for_event;
    std::string seller_id_for_event;
    {
        std::lock_guard lock(sessions_mutex_);
        std::string resolved_seller = !seller_id.empty() ? seller_id : (!metadata.seller_id.empty() ? metadata.seller_id : peer_id);
        std::string resolved_store = store_id;
        const auto now = std::chrono::steady_clock::now();
        for (const auto& [sid, entry] : online_stores_) {
            if (entry.expires_at <= now) {
                continue;
            }
            if (ids_match_ci(entry.info.peer_id, peer_id) ||
                ids_match_ci(entry.info.seller_id, resolved_seller) ||
                ids_match_ci(entry.info.store_id, resolved_store) ||
                ids_match_ci(sid, peer_id) ||
                ids_match_ci(sid, resolved_seller)) {
                if (resolved_store.empty()) {
                    resolved_store = !entry.info.store_id.empty() ? entry.info.store_id : sid;
                }
                if (!entry.info.seller_id.empty()) {
                    resolved_seller = entry.info.seller_id;
                }
                break;
            }
        }
        if (resolved_store.empty()) {
            resolved_store = resolved_seller;
        }

        auto& entries = pack_seeders_[pack_id];
        const std::string norm_media = metadata.media_type.empty()
            ? std::string("MUSIC")
            : to_upper_ascii(metadata.media_type);
        bool updated_existing = false;
        for (auto& entry : entries) {
            if (entry.role == role &&
                (ids_match_ci(entry.peer_id, peer_id) || ids_match_ci(entry.seller_id, resolved_seller))) {
                entry.peer_id = peer_id;
                entry.seller_id = resolved_seller;
                entry.store_id = resolved_store;
                if (!metadata.title.empty()) {
                    entry.title = metadata.title;
                }
                if (!metadata.artist.empty()) {
                    entry.artist = metadata.artist;
                }
                entry.media_type = norm_media;
                entry.is_trailer = metadata.is_trailer;
                if (!metadata.trailer_pack_id.empty()) {
                    entry.trailer_pack_id = metadata.trailer_pack_id;
                }
                if (!metadata.cover_art_b64.empty()) {
                    entry.cover_art_b64 = metadata.cover_art_b64;
                }
                if (is_update) {
                    entry.description = metadata.description;
                    entry.preview_track_rel_path = metadata.preview_track_rel_path;
                    entry.tags = metadata.tags;
                } else {
                    if (!metadata.description.empty()) {
                        entry.description = metadata.description;
                    }
                    if (!metadata.preview_track_rel_path.empty()) {
                        entry.preview_track_rel_path = metadata.preview_track_rel_path;
                    }
                    if (!metadata.tags.empty()) {
                        entry.tags = metadata.tags;
                    }
                }
                if (metadata.is_trailer) {
                    entry.price_cents = metadata.price_cents >= 0 ? metadata.price_cents : 0;
                } else if (metadata.price_cents > 0) {
                    entry.price_cents = metadata.price_cents;
                }
                if (!metadata.file_name.empty()) {
                    entry.file_name = metadata.file_name;
                }
                if (metadata.file_count > 0U) {
                    entry.file_count = metadata.file_count;
                }
                if (!metadata.track_names.empty()) {
                    entry.track_names = metadata.track_names;
                }
                if (metadata.announced_at_unix > 0) {
                    entry.announced_at_unix = metadata.announced_at_unix;
                }
                updated_existing = true;
                broadcast_as_update = true;
                break;
            }
        }
        if (!updated_existing) {
            entries.push_back(PackSeederInfo{
                .peer_id = peer_id,
                .seller_id = resolved_seller,
                .store_id = resolved_store,
                .role = role,
                .title = metadata.title,
                .artist = metadata.artist,
                .media_type = norm_media,
                .is_trailer = metadata.is_trailer,
                .trailer_pack_id = metadata.trailer_pack_id,
                .cover_art_b64 = metadata.cover_art_b64,
                .price_cents = metadata.is_trailer
                    ? (metadata.price_cents >= 0 ? metadata.price_cents : 0)
                    : (metadata.price_cents > 0 ? metadata.price_cents : 1000),
                .description = metadata.description,
                .preview_track_rel_path = metadata.preview_track_rel_path,
                .file_name = metadata.file_name,
                .file_count = metadata.file_count > 0U ? metadata.file_count : 1U,
                .track_names = metadata.track_names,
                .tags = metadata.tags,
                .announced_at_unix = metadata.announced_at_unix > 0 ? metadata.announced_at_unix : unix_now_seconds(),
            });
        }
        if (role == "seller" && !metadata.is_trailer) {
            should_broadcast = true;
            store_id_for_event = resolved_store;
            seller_id_for_event = resolved_seller;
        }
    }
    if (should_broadcast) {
        const std::string ev_name = broadcast_as_update ? "pack_updated" : "pack_mounted";
        (void)broadcast_store_event(ev_name, store_id_for_event, seller_id_for_event, pack_id, ev_name, peer_id);
        (void)broadcast_store_event("store_updated", store_id_for_event, seller_id_for_event, pack_id, ev_name, peer_id);
    }
}

std::optional<OnlineStoreInfo> PresenceService::resolve_live_store_identity(const std::string& id) const {
    if (id.empty()) {
        return std::nullopt;
    }
    const auto now = std::chrono::steady_clock::now();
    std::lock_guard lock(sessions_mutex_);
    for (const auto& [sid, entry] : online_stores_) {
        if (entry.expires_at <= now) {
            continue;
        }
        if (ids_match_ci(sid, id) ||
            ids_match_ci(entry.info.store_id, id) ||
            ids_match_ci(entry.info.seller_id, id) ||
            ids_match_ci(entry.info.peer_id, id)) {
            return entry.info;
        }
    }
    return std::nullopt;
}

bool PresenceService::is_store_online(const std::string& store_or_seller_id) const {
    if (store_or_seller_id.empty()) {
        return false;
    }
    const auto now = std::chrono::steady_clock::now();
    std::lock_guard lock(sessions_mutex_);
    if (const auto it = online_stores_.find(store_or_seller_id);
        it != online_stores_.end() && it->second.expires_at > now) {
        return true;
    }
    for (const auto& [sid, entry] : online_stores_) {
        if (entry.expires_at > now &&
            (ids_match_ci(sid, store_or_seller_id) ||
             ids_match_ci(entry.info.store_id, store_or_seller_id) ||
             ids_match_ci(entry.info.seller_id, store_or_seller_id) ||
             ids_match_ci(entry.info.peer_id, store_or_seller_id))) {
            return true;
        }
    }
    return false;
}

std::size_t PresenceService::broadcast_store_event(
    const std::string& event_type,
    const std::string& store_id,
    const std::string& seller_id,
    const std::string& pack_id,
    const std::string& action,
    const std::string& exclude_peer_id) {
    const std::string json_payload = to_json_string(WsStoreSyncEvent{
        .type = event_type,
        .action = action.empty() ? event_type : action,
        .store_id = store_id,
        .seller_id = seller_id,
        .pack_id = pack_id,
        .timestamp_unix = unix_now_seconds(),
    });

    std::vector<std::shared_ptr<WsSession>> targets;
    {
        std::lock_guard lock(sessions_mutex_);
        targets.reserve(active_sessions_.size());
        for (auto it = active_sessions_.begin(); it != active_sessions_.end();) {
            auto locked = it->second.lock();
            if (!locked) {
                it = active_sessions_.erase(it);
                continue;
            }
            if (!exclude_peer_id.empty() && locked->peer_id_copy() == exclude_peer_id) {
                ++it;
                continue;
            }
            targets.push_back(std::move(locked));
            ++it;
        }
    }
    for (const auto& s : targets) {
        s->enqueue_text(json_payload);
    }
    return targets.size();
}

bool PresenceService::has_seller_trailer(
    const std::string& trailer_pack_id,
    const std::string& peer_id) const {
    std::lock_guard lock(sessions_mutex_);
    const auto it = pack_seeders_.find(trailer_pack_id);
    if (it == pack_seeders_.end()) {
        return false;
    }
    for (const auto& entry : it->second) {
        if ((ids_match_ci(entry.peer_id, peer_id) || ids_match_ci(entry.seller_id, peer_id)) &&
            entry.role == "seller" && entry.is_trailer) {
            return true;
        }
    }
    return false;
}

void PresenceService::unannounce_pack(
    const std::string& pack_id,
    const std::string& peer_id,
    const std::string& role) {
    bool removed_seller_pack = false;
    std::string store_id_for_event = peer_id;
    std::string seller_id_for_event = peer_id;
    auto matches_id = [&](const PackSeederInfo& e) -> bool {
        return ids_match_ci(e.peer_id, peer_id) ||
               ids_match_ci(e.seller_id, peer_id) ||
               ids_match_ci(e.store_id, peer_id);
    };
    {
        std::lock_guard lock(sessions_mutex_);
        const auto it = pack_seeders_.find(pack_id);
        if (it == pack_seeders_.end()) {
            return;
        }
        auto& entries = it->second;
        const auto old_size = entries.size();
        for (const auto& e : entries) {
            if (matches_id(e) && (role.empty() || e.role == role) &&
                e.role == "seller" && !e.is_trailer) {
                removed_seller_pack = true;
                if (!e.seller_id.empty()) {
                    seller_id_for_event = e.seller_id;
                }
                if (!e.store_id.empty()) {
                    store_id_for_event = e.store_id;
                }
            }
        }
        entries.erase(
            std::remove_if(entries.begin(), entries.end(), [&](const PackSeederInfo& e) {
                return matches_id(e) && (role.empty() || e.role == role);
            }),
            entries.end());
        if (entries.empty()) {
            pack_seeders_.erase(it);
        }
        if (entries.size() != old_size && removed_seller_pack) {
            for (const auto& [sid, entry] : online_stores_) {
                if (ids_match_ci(entry.info.peer_id, peer_id) ||
                    ids_match_ci(entry.info.seller_id, peer_id) ||
                    ids_match_ci(sid, peer_id)) {
                    store_id_for_event = sid;
                    if (!entry.info.seller_id.empty()) {
                        seller_id_for_event = entry.info.seller_id;
                    }
                    break;
                }
            }
        }
    }
    if (removed_seller_pack) {
        (void)broadcast_store_event("pack_unmounted", store_id_for_event, seller_id_for_event, pack_id, "pack_unmounted", peer_id);
        (void)broadcast_store_event("store_updated", store_id_for_event, seller_id_for_event, pack_id, "pack_unmounted", peer_id);
    }
}

void PresenceService::remove_peer_announcements(
    const std::string& peer_id,
    const std::string& role_filter) {
    std::lock_guard lock(sessions_mutex_);
    for (auto it = pack_seeders_.begin(); it != pack_seeders_.end();) {
        auto& entries = it->second;
        entries.erase(
            std::remove_if(entries.begin(), entries.end(), [&](const PackSeederInfo& e) {
                return e.peer_id == peer_id && (role_filter.empty() || e.role == role_filter);
            }),
            entries.end());
        if (entries.empty()) {
            it = pack_seeders_.erase(it);
        } else {
            ++it;
        }
    }
}

std::optional<PackSeederInfo> PresenceService::find_seeder(
    const std::string& pack_id,
    const std::string& preferred_seller_id) {
    std::lock_guard lock(sessions_mutex_);
    const auto it = pack_seeders_.find(pack_id);
    if (it == pack_seeders_.end()) {
        return std::nullopt;
    }

    auto is_peer_live = [&](const std::string& pid) -> bool {
        const auto sit = peer_sessions_.find(pid);
        return sit != peer_sessions_.end() && !sit->second.expired();
    };

    // Prune dead peers lazily and pick preferred seller > any seller > any relay.
    auto& entries = it->second;
    entries.erase(
        std::remove_if(entries.begin(), entries.end(), [&](const PackSeederInfo& e) {
            return !is_peer_live(e.peer_id);
        }),
        entries.end());
    if (entries.empty()) {
        pack_seeders_.erase(it);
        return std::nullopt;
    }

    if (!preferred_seller_id.empty()) {
        for (const auto& e : entries) {
            if (e.role == "seller" &&
                (ids_match_ci(e.peer_id, preferred_seller_id) ||
                 ids_match_ci(e.seller_id, preferred_seller_id))) {
                return e;
            }
        }
    }
    for (const auto& e : entries) {
        if (e.role == "seller") {
            return e;
        }
    }
    for (const auto& e : entries) {
        if (e.role == "relay") {
            return e;
        }
    }
    return entries.front();
}

bool PresenceService::publish_relay_key(
    const std::string& pack_id,
    const std::string& seller_id,
    const std::string& canonical_key_hex) {
    if (pack_id.empty() || seller_id.empty()) {
        return false;
    }
    const auto decoded = hex_to_bytes(canonical_key_hex);
    if (!decoded || decoded->size() != 32) {
        return false;
    }
    std::lock_guard lock(sessions_mutex_);
    pack_relay_keys_[pack_id] = RelayKeyEntry{
        .seller_id = seller_id,
        .canonical_key_hex = canonical_key_hex,
    };
    return true;
}

std::optional<std::string> PresenceService::get_relay_key(const std::string& pack_id) {
    std::lock_guard lock(sessions_mutex_);
    const auto it = pack_relay_keys_.find(pack_id);
    if (it == pack_relay_keys_.end()) {
        return std::nullopt;
    }
    return it->second.canonical_key_hex;
}

std::optional<std::string> PresenceService::lookup_pack_title(const std::string& pack_id) {
    std::lock_guard lock(sessions_mutex_);
    const auto it = pack_seeders_.find(pack_id);
    if (it == pack_seeders_.end()) {
        return std::nullopt;
    }
    for (const auto& entry : it->second) {
        if (!entry.title.empty()) {
            return entry.title;
        }
    }
    return std::nullopt;
}

bool PresenceService::is_pack_mounted_by_seller(
    const std::string& pack_id,
    const std::string& seller_id) const {
    if (pack_id.empty() || seller_id.empty()) {
        return false;
    }
    std::lock_guard lock(sessions_mutex_);
    const auto it = pack_seeders_.find(pack_id);
    if (it == pack_seeders_.end()) {
        return false;
    }
    for (const auto& entry : it->second) {
        if (entry.role != "seller") {
            continue;
        }
        if (ids_match_ci(entry.seller_id, seller_id) ||
            ids_match_ci(entry.peer_id, seller_id) ||
            ids_match_ci(entry.store_id, seller_id)) {
            const auto sit = peer_sessions_.find(entry.peer_id);
            if (sit != peer_sessions_.end() && !sit->second.expired()) {
                return true;
            }
        }
    }
    return false;
}

void PresenceService::notify_purchase_confirmed(
    const std::string& event_kind,
    const std::string& receipt_id,
    const std::string& buyer_id,
    const std::string& seller_id,
    const std::string& pack_id,
    const std::string& pack_title,
    std::int64_t amount_cents,
    std::int32_t download_count) {
    const std::string json_payload = to_json_string(WsPurchaseConfirmedEvent{
        .type = "purchase_confirmed",
        .event_kind = event_kind,
        .receipt_id = receipt_id,
        .buyer_id = buyer_id,
        .seller_id = seller_id,
        .pack_id = pack_id,
        .pack_title = pack_title,
        .amount_cents = amount_cents,
        .download_count = download_count,
    });
    if (!buyer_id.empty()) {
        (void)relay_signal_to_peer(buyer_id, json_payload);
    }
    if (!seller_id.empty() && seller_id != buyer_id) {
        (void)relay_signal_to_peer(seller_id, json_payload);
    }
}

void PresenceService::notify_download_completed(
    const std::string& receipt_id,
    const std::string& buyer_id,
    const std::string& seller_id,
    const std::string& pack_id,
    const std::string& pack_title,
    const std::string& file_name) {
    const std::string json_payload = to_json_string(WsDownloadCompletedEvent{
        .type = "download_completed",
        .receipt_id = receipt_id,
        .buyer_id = buyer_id,
        .seller_id = seller_id,
        .pack_id = pack_id,
        .pack_title = pack_title,
        .file_name = file_name,
    });
    if (!buyer_id.empty()) {
        (void)relay_signal_to_peer(buyer_id, json_payload);
    }
    if (!seller_id.empty() && seller_id != buyer_id) {
        (void)relay_signal_to_peer(seller_id, json_payload);
    }
}

std::size_t PresenceService::notify_wallet_credited(
    const std::string& buyer_id,
    const std::string& provider,
    const std::string& reference,
    std::int64_t credited_cents,
    std::int64_t balance_cents,
    const std::string& currency,
    std::int64_t original_amount_minor) {
    if (buyer_id.empty()) {
        return 0U;
    }

    const std::string json_payload = to_json_string(WsWalletCreditedEvent{
        .type = "wallet_credited",
        .buyer_id = buyer_id,
        .provider = provider,
        .reference = reference,
        .credited_cents = credited_cents,
        .balance_cents = balance_cents,
        .currency = currency,
        .original_amount_minor = original_amount_minor,
    });

    std::vector<std::shared_ptr<WsSession>> targets;
    {
        std::lock_guard lock(sessions_mutex_);
        for (auto it = active_sessions_.begin(); it != active_sessions_.end();) {
            auto locked = it->second.lock();
            if (!locked) {
                it = active_sessions_.erase(it);
                continue;
            }
            if (locked->peer_id_copy() == buyer_id || locked->seller_id_copy() == buyer_id) {
                targets.push_back(std::move(locked));
            }
            ++it;
        }
    }

    for (const auto& s : targets) {
        s->enqueue_text(json_payload);
    }
    return targets.size();
}

namespace ws_pass19_detail {

struct WsMilestoneUnlockedEvent {
    std::string type;
    std::string id;
    std::string creator_id;
    std::string milestone_key;
    std::string headline;
    std::string subtitle;
    std::string metadata_json;
    std::string unlocked_at_utc;
};

struct WsPayoutEvent {
    std::string type;
    std::string payout_id;
    std::string creator_id;
    std::string status;
    std::string reference;
    std::string message;
};

struct WsSpotlightUpdatedEvent {
    std::string type;
    std::string category;
};

} // namespace ws_pass19_detail

std::size_t PresenceService::notify_milestone_unlocked(
    const std::string& creator_id,
    const std::string& milestone_id,
    const std::string& milestone_key,
    const std::string& headline,
    const std::string& subtitle,
    const std::string& metadata_json,
    const std::string& unlocked_at_utc) {
    if (creator_id.empty()) {
        return 0U;
    }

    const std::string json_payload = to_json_string(ws_pass19_detail::WsMilestoneUnlockedEvent{
        .type = "milestone_unlocked",
        .id = milestone_id,
        .creator_id = creator_id,
        .milestone_key = milestone_key,
        .headline = headline,
        .subtitle = subtitle,
        .metadata_json = metadata_json,
        .unlocked_at_utc = unlocked_at_utc,
    });

    std::vector<std::shared_ptr<WsSession>> targets;
    {
        std::lock_guard lock(sessions_mutex_);
        for (auto it = active_sessions_.begin(); it != active_sessions_.end();) {
            auto locked = it->second.lock();
            if (!locked) {
                it = active_sessions_.erase(it);
                continue;
            }
            if (locked->peer_id_copy() == creator_id || locked->seller_id_copy() == creator_id) {
                targets.push_back(std::move(locked));
            }
            ++it;
        }
    }

    for (const auto& s : targets) {
        s->enqueue_text(json_payload);
    }
    return targets.size();
}

std::size_t PresenceService::notify_payout_event(
    const std::string& creator_id,
    const std::string& payout_id,
    const std::string& status,
    const std::string& reference,
    const std::string& message) {
    if (creator_id.empty()) {
        return 0U;
    }

    const std::string json_payload = to_json_string(ws_pass19_detail::WsPayoutEvent{
        .type = "payout_updated",
        .payout_id = payout_id,
        .creator_id = creator_id,
        .status = status,
        .reference = reference,
        .message = message,
    });

    std::vector<std::shared_ptr<WsSession>> targets;
    {
        std::lock_guard lock(sessions_mutex_);
        for (auto it = active_sessions_.begin(); it != active_sessions_.end();) {
            auto locked = it->second.lock();
            if (!locked) {
                it = active_sessions_.erase(it);
                continue;
            }
            if (locked->peer_id_copy() == creator_id || locked->seller_id_copy() == creator_id) {
                targets.push_back(std::move(locked));
            }
            ++it;
        }
    }

    for (const auto& s : targets) {
        s->enqueue_text(json_payload);
    }
    return targets.size();
}

std::size_t PresenceService::broadcast_spotlight_updated(const std::string& category) {
    const std::string json_payload = to_json_string(ws_pass19_detail::WsSpotlightUpdatedEvent{
        .type = "spotlight_updated",
        .category = category,
    });

    std::vector<std::shared_ptr<WsSession>> targets;
    {
        std::lock_guard lock(sessions_mutex_);
        for (auto it = active_sessions_.begin(); it != active_sessions_.end();) {
            auto locked = it->second.lock();
            if (!locked) {
                it = active_sessions_.erase(it);
                continue;
            }
            targets.push_back(std::move(locked));
            ++it;
        }
    }

    for (const auto& s : targets) {
        s->enqueue_text(json_payload);
    }
    return targets.size();
}

} // namespace control_plane
