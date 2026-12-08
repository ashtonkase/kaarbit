#pragma once

#include "server/ban_cache.hpp"
#include "server/config.hpp"
#include "server/geoip.hpp"
#include "server/ledger_db.hpp"
#include "server/milestone_service.hpp"
#include "server/payout_engine.hpp"
#include "server/router.hpp"
#include "server/ws_presence.hpp"

#include <boost/asio/as_tuple.hpp>
#include <boost/asio/awaitable.hpp>
#include <boost/asio/co_spawn.hpp>
#include <boost/asio/detached.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/address.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/use_awaitable.hpp>
#include <boost/beast/core/flat_buffer.hpp>
#include <boost/beast/core/tcp_stream.hpp>
#include <boost/beast/http/parser.hpp>
#include <boost/beast/http/read.hpp>
#include <boost/beast/http/string_body.hpp>
#include <boost/beast/http/write.hpp>
#include <boost/beast/websocket/rfc6455.hpp>
#include <boost/beast/websocket/stream.hpp>

#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

namespace control_plane {

class ControlPlaneServer {
public:
    ControlPlaneServer(boost::asio::io_context& ioc, ServerConfig config)
        : ioc_(ioc),
          config_(std::move(config)),
          acceptor_(ioc.get_executor()),
          started_at_(std::chrono::steady_clock::now()),
          ban_cache_(std::make_shared<BanCache>()),
          geoip_(config_.geoip_db_path),
          ledger_db_(
              ioc.get_executor(),
              config_.pg_conninfo,
              config_.ed25519_public_key,
              config_.ed25519_secret_key),
          presence_(std::make_shared<PresenceService>(
              ioc.get_executor(),
              config_.redis_host,
              config_.redis_port,
              config_.redis_timeout,
              config_.enable_redis,
              config_.ed25519_public_key,
              ban_cache_)),
          milestone_service_(ioc.get_executor(), config_, ledger_db_, presence_),
          payout_engine_(ioc.get_executor(), config_, ledger_db_, presence_, milestone_service_),
          router_(config_, ledger_db_, presence_, ban_cache_, geoip_, started_at_, &milestone_service_, &payout_engine_) {}

    void start() {
        namespace asio = boost::asio;
        const auto addr = asio::ip::make_address(config_.bind_address);
        const asio::ip::tcp::endpoint ep{addr, config_.port};

        (void)ledger_db_.ensure_schema_sync();
        presence_->set_user_exists_validator(
            [this](std::string user_id) -> boost::asio::awaitable<bool> {
                const auto chk = co_await ledger_db_.user_exists(std::move(user_id));
                co_return !chk.ok || chk.exists;
            });

        acceptor_.open(ep.protocol());
        acceptor_.set_option(asio::socket_base::reuse_address(true));
        acceptor_.bind(ep);
        acceptor_.listen(asio::socket_base::max_listen_connections);
        bound_port_ = acceptor_.local_endpoint().port();

        presence_->start();
        payout_engine_.start();

        asio::co_spawn(
            ioc_.get_executor(),
            [this]() -> asio::awaitable<void> {
                (void)co_await sync_bans_now();
            },
            asio::detached);

        asio::co_spawn(
            ioc_.get_executor(),
            listen_loop(),
            asio::detached);
    }

    boost::asio::awaitable<bool> sync_bans_now() {
        const auto loaded = co_await ledger_db_.load_active_bans();
        if (!loaded.ok) {
            co_return false;
        }
        ban_cache_->replace_all(loaded.ip_bans, loaded.user_bans);
        co_return true;
    }

    BanCache& ban_cache() noexcept {
        return *ban_cache_;
    }

    void stop() {
        boost::system::error_code ec;
        acceptor_.close(ec);
        payout_engine_.stop();
        presence_->stop();
    }

    std::uint16_t bound_port() const noexcept {
        return bound_port_;
    }

    LedgerDb& ledger_db() noexcept {
        return ledger_db_;
    }

    MilestoneService& milestone_service() noexcept {
        return milestone_service_;
    }

    PayoutEngine& payout_engine() noexcept {
        return payout_engine_;
    }

    const ServerConfig& config() const noexcept {
        return config_;
    }

private:
    boost::asio::awaitable<void> listen_loop() {
        namespace asio = boost::asio;
        for (;;) {
            auto [ec, socket] = co_await acceptor_.async_accept(
                asio::as_tuple(asio::use_awaitable));
            if (ec) {
                break;
            }
            asio::co_spawn(
                ioc_.get_executor(),
                handle_connection(std::move(socket)),
                asio::detached);
        }
        co_return;
    }

    boost::asio::awaitable<void> handle_connection(boost::asio::ip::tcp::socket socket) {
        namespace asio = boost::asio;
        namespace beast = boost::beast;
        namespace http = beast::http;
        namespace websocket = beast::websocket;

        beast::tcp_stream stream(std::move(socket));
        beast::flat_buffer buffer;

        boost::system::error_code ep_ec;
        const auto remote_ep = stream.socket().remote_endpoint(ep_ec);
        const std::string peer_ip = ep_ec ? std::string{} : remote_ep.address().to_string();

        for (;;) {
            http::request_parser<http::string_body> parser;
            parser.body_limit(1024U * 1024U);

            stream.expires_after(std::chrono::seconds{30});
            auto [read_ec, bytes_read] = co_await http::async_read(
                stream, buffer, parser, asio::as_tuple(asio::use_awaitable));
            (void)bytes_read;

            if (read_ec == http::error::end_of_stream || read_ec) {
                break;
            }

            HttpRequest req = parser.release();
            const std::string client_ip = resolve_client_ip(req, peer_ip);

            // Unified port: upgrade to WebSocket on the same TCP stream if requested.
            if (websocket::is_upgrade(req)) {
                std::string ban_reason;
                std::string ban_code;
                if (ban_cache_->is_ip_banned(client_ip, &ban_reason)) {
                    ban_code = "ip_banned";
                } else {
                    const std::string_view user_hdr = req["X-User-Id"];
                    const std::string_view q_user = extract_query_param(req.target(), "user_id");
                    const std::string_view q_peer = extract_query_param(req.target(), "peer_id");
                    const std::string_view candidate_uid = !user_hdr.empty()
                        ? user_hdr
                        : (!q_user.empty() ? q_user : q_peer);
                    if (!candidate_uid.empty() && ban_cache_->is_user_banned(candidate_uid, &ban_reason)) {
                        ban_code = "user_banned";
                    }
                }
                if (!ban_code.empty()) {
                    HttpResponse err_res{http::status::forbidden, req.version()};
                    err_res.set(http::field::server, "kaarbit-control-plane/0.1");
                    err_res.set(http::field::content_type, "application/json");
                    err_res.keep_alive(false);
                    err_res.body() = std::string(R"({"error":")") + ban_code +
                                     R"(","detail":")" + (ban_reason.empty() ? "Access denied" : ban_reason) + R"("})";
                    err_res.prepare_payload();
                    (void)co_await http::async_write(stream, err_res, asio::as_tuple(asio::use_awaitable));
                    co_return;
                }

                stream.expires_never();
                websocket::stream<beast::tcp_stream> ws(std::move(stream));
                co_await presence_->handle_websocket(std::move(ws), std::move(req), client_ip);
                co_return;
            }

            HttpResponse res = co_await router_.dispatch(req, client_ip);
            const bool keep_alive = res.keep_alive();

            stream.expires_after(std::chrono::seconds{30});
            auto [write_ec, bytes_written] = co_await http::async_write(
                stream, res, asio::as_tuple(asio::use_awaitable));
            (void)bytes_written;
            if (write_ec || !keep_alive) {
                break;
            }
        }

        boost::system::error_code shutdown_ec;
        stream.socket().shutdown(asio::ip::tcp::socket::shutdown_send, shutdown_ec);
        co_return;
    }

    std::string resolve_client_ip(const HttpRequest& req, const std::string& peer_ip) const {
        if (config_.trust_forwarded_for) {
            const auto it = req.find("X-Forwarded-For");
            if (it != req.end()) {
                std::string_view xff = it->value();
                const std::size_t comma = xff.find(',');
                if (comma != std::string_view::npos) {
                    xff = xff.substr(0, comma);
                }
                while (!xff.empty() && (xff.front() == ' ' || xff.front() == '\t')) {
                    xff.remove_prefix(1);
                }
                while (!xff.empty() && (xff.back() == ' ' || xff.back() == '\t')) {
                    xff.remove_suffix(1);
                }
                if (!xff.empty()) {
                    return BanCache::normalize_ip(xff);
                }
            }
        }
        return BanCache::normalize_ip(peer_ip);
    }

    static std::string_view extract_query_param(std::string_view target, std::string_view key) noexcept {
        const std::size_t q = target.find('?');
        if (q == std::string_view::npos) {
            return {};
        }
        std::string_view query = target.substr(q + 1U);
        while (!query.empty()) {
            const std::size_t amp = query.find('&');
            const std::string_view part = (amp == std::string_view::npos) ? query : query.substr(0, amp);
            const std::size_t eq = part.find('=');
            if (eq != std::string_view::npos && part.substr(0, eq) == key) {
                return part.substr(eq + 1U);
            }
            if (amp == std::string_view::npos) {
                break;
            }
            query.remove_prefix(amp + 1U);
        }
        return {};
    }

    boost::asio::io_context& ioc_;
    ServerConfig config_;
    boost::asio::ip::tcp::acceptor acceptor_;
    std::uint16_t bound_port_{0};
    std::chrono::steady_clock::time_point started_at_;
    std::shared_ptr<BanCache> ban_cache_;
    GeoIpService geoip_;
    LedgerDb ledger_db_;
    std::shared_ptr<PresenceService> presence_;
    MilestoneService milestone_service_;
    PayoutEngine payout_engine_;
    Router router_;
};

} // namespace control_plane
