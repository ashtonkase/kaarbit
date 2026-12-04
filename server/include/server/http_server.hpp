#pragma once

#include "server/config.hpp"
#include "server/ledger_db.hpp"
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
#include <utility>

namespace control_plane {

class ControlPlaneServer {
public:
    ControlPlaneServer(boost::asio::io_context& ioc, ServerConfig config)
        : ioc_(ioc),
          config_(std::move(config)),
          acceptor_(ioc.get_executor()),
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
              config_.ed25519_public_key)),
          router_(config_, ledger_db_, presence_) {}

    void start() {
        namespace asio = boost::asio;
        const auto addr = asio::ip::make_address(config_.bind_address);
        const asio::ip::tcp::endpoint ep{addr, config_.port};

        acceptor_.open(ep.protocol());
        acceptor_.set_option(asio::socket_base::reuse_address(true));
        acceptor_.bind(ep);
        acceptor_.listen(asio::socket_base::max_listen_connections);
        bound_port_ = acceptor_.local_endpoint().port();

        presence_->start();

        asio::co_spawn(
            ioc_.get_executor(),
            listen_loop(),
            asio::detached);
    }

    void stop() {
        boost::system::error_code ec;
        acceptor_.close(ec);
        presence_->stop();
    }

    std::uint16_t bound_port() const noexcept {
        return bound_port_;
    }

    LedgerDb& ledger_db() noexcept {
        return ledger_db_;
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

            // Unified port: upgrade to WebSocket on the same TCP stream if requested.
            if (websocket::is_upgrade(req)) {
                stream.expires_never();
                websocket::stream<beast::tcp_stream> ws(std::move(stream));
                co_await presence_->handle_websocket(std::move(ws), std::move(req));
                co_return;
            }

            HttpResponse res = co_await router_.dispatch(req);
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

    boost::asio::io_context& ioc_;
    ServerConfig config_;
    boost::asio::ip::tcp::acceptor acceptor_;
    std::uint16_t bound_port_{0};
    LedgerDb ledger_db_;
    std::shared_ptr<PresenceService> presence_;
    Router router_;
};

} // namespace control_plane
