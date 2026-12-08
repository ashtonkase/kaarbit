#include "server/async_http_client.hpp"

#include <boost/asio/as_tuple.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/ssl/context.hpp>
#include <boost/asio/ssl/stream.hpp>
#include <boost/asio/use_awaitable.hpp>
#include <boost/beast/core/flat_buffer.hpp>
#include <boost/beast/core/tcp_stream.hpp>
#include <boost/beast/http/field.hpp>
#include <boost/beast/http/message.hpp>
#include <boost/beast/http/read.hpp>
#include <boost/beast/http/string_body.hpp>
#include <boost/beast/http/write.hpp>
#include <openssl/ssl.h>

#include <algorithm>
#include <cctype>
#include <string_view>

namespace control_plane {

namespace asio = boost::asio;
namespace beast = boost::beast;
namespace http = beast::http;
namespace ssl = asio::ssl;

namespace {

struct ParsedUrl {
    bool valid{false};
    bool is_https{false};
    std::string host;
    std::string port;
    std::string target;
};

ParsedUrl parse_url(std::string_view url) {
    ParsedUrl out{};
    if (url.starts_with("https://")) {
        out.is_https = true;
        url.remove_prefix(8);
    } else if (url.starts_with("http://")) {
        out.is_https = false;
        url.remove_prefix(7);
    } else {
        return out;
    }

    const std::size_t slash = url.find('/');
    const std::string_view authority = (slash == std::string_view::npos) ? url : url.substr(0, slash);
    out.target = (slash == std::string_view::npos) ? std::string("/") : std::string(url.substr(slash));

    if (authority.empty()) {
        return out;
    }

    const std::size_t colon = authority.rfind(':');
    if (colon != std::string_view::npos && authority.find(']') == std::string_view::npos) {
        out.host = std::string(authority.substr(0, colon));
        out.port = std::string(authority.substr(colon + 1));
    } else {
        out.host = std::string(authority);
        out.port = out.is_https ? std::string("443") : std::string("80");
    }

    out.valid = !out.host.empty() && !out.port.empty();
    return out;
}

template <typename Stream>
asio::awaitable<OutboundHttpResponse> perform_http_exchange(
    Stream& stream,
    http::verb method,
    const ParsedUrl& parsed,
    std::string body,
    const std::vector<std::pair<std::string, std::string>>& headers) {
    http::request<http::string_body> req{method, parsed.target, 11};
    req.set(http::field::host, parsed.host);
    req.set(http::field::user_agent, "kaarbit-control-plane/1.0");
    req.set(http::field::accept, "application/json");
    req.keep_alive(false);
    for (const auto& [k, v] : headers) {
        req.set(k, v);
    }
    if (!body.empty()) {
        req.set(http::field::content_type, "application/json");
        req.body() = std::move(body);
        req.prepare_payload();
    }

    auto [write_ec, bytes_written] = co_await http::async_write(
        stream, req, asio::as_tuple(asio::use_awaitable));
    (void)bytes_written;
    if (write_ec) {
        co_return OutboundHttpResponse{
            .transport_ok = false,
            .error_message = "HTTP write failed: " + write_ec.message(),
        };
    }

    beast::flat_buffer buffer;
    http::response<http::string_body> res;
    auto [read_ec, bytes_read] = co_await http::async_read(
        stream, buffer, res, asio::as_tuple(asio::use_awaitable));
    (void)bytes_read;
    if (read_ec) {
        co_return OutboundHttpResponse{
            .transport_ok = false,
            .error_message = "HTTP read failed: " + read_ec.message(),
        };
    }

    co_return OutboundHttpResponse{
        .transport_ok = true,
        .status_code = static_cast<int>(res.result_int()),
        .body = std::move(res.body()),
    };
}

} // namespace

asio::awaitable<OutboundHttpResponse> async_http_request(
    asio::any_io_executor executor,
    http::verb method,
    std::string url,
    std::string body,
    std::vector<std::pair<std::string, std::string>> headers,
    std::chrono::seconds timeout) {
    const ParsedUrl parsed = parse_url(url);
    if (!parsed.valid) {
        co_return OutboundHttpResponse{
            .transport_ok = false,
            .error_message = "Invalid outbound HTTP URL",
        };
    }

    asio::ip::tcp::resolver resolver(executor);
    auto [res_ec, results] = co_await resolver.async_resolve(
        parsed.host, parsed.port, asio::as_tuple(asio::use_awaitable));
    if (res_ec) {
        co_return OutboundHttpResponse{
            .transport_ok = false,
            .error_message = "DNS resolve failed: " + res_ec.message(),
        };
    }

    if (!parsed.is_https) {
        beast::tcp_stream stream(executor);
        stream.expires_after(timeout);
        auto [conn_ec, ep] = co_await stream.async_connect(
            results, asio::as_tuple(asio::use_awaitable));
        (void)ep;
        if (conn_ec) {
            co_return OutboundHttpResponse{
                .transport_ok = false,
                .error_message = "HTTP connect failed: " + conn_ec.message(),
            };
        }
        stream.expires_after(timeout);
        OutboundHttpResponse out = co_await perform_http_exchange(
            stream, method, parsed, std::move(body), headers);
        boost::system::error_code ec;
        stream.socket().shutdown(asio::ip::tcp::socket::shutdown_both, ec);
        co_return out;
    }

    ssl::context ctx(ssl::context::tls_client);
    ctx.set_default_verify_paths();
    ctx.set_verify_mode(ssl::verify_none);

    ssl::stream<beast::tcp_stream> stream(executor, ctx);
    if (!SSL_set_tlsext_host_name(stream.native_handle(), parsed.host.c_str())) {
        co_return OutboundHttpResponse{
            .transport_ok = false,
            .error_message = "Failed to set TLS SNI hostname",
        };
    }

    beast::get_lowest_layer(stream).expires_after(timeout);
    auto [conn_ec, ep] = co_await beast::get_lowest_layer(stream).async_connect(
        results, asio::as_tuple(asio::use_awaitable));
    (void)ep;
    if (conn_ec) {
        co_return OutboundHttpResponse{
            .transport_ok = false,
            .error_message = "HTTPS connect failed: " + conn_ec.message(),
        };
    }

    beast::get_lowest_layer(stream).expires_after(timeout);
    auto [hs_ec] = co_await stream.async_handshake(
        ssl::stream_base::client, asio::as_tuple(asio::use_awaitable));
    if (hs_ec) {
        co_return OutboundHttpResponse{
            .transport_ok = false,
            .error_message = "TLS handshake failed: " + hs_ec.message(),
        };
    }

    beast::get_lowest_layer(stream).expires_after(timeout);
    OutboundHttpResponse out = co_await perform_http_exchange(
        stream, method, parsed, std::move(body), headers);

    boost::system::error_code ec;
    stream.lowest_layer().cancel(ec);
    co_return out;
}

} // namespace control_plane
