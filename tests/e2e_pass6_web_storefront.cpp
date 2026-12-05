#include "server/config.hpp"
#include "server/crypto.hpp"
#include "server/http_server.hpp"
#include "server/router.hpp"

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
#include <boost/beast/http/field.hpp>
#include <boost/beast/http/message.hpp>
#include <boost/beast/http/read.hpp>
#include <boost/beast/http/status.hpp>
#include <boost/beast/http/string_body.hpp>
#include <boost/beast/http/verb.hpp>
#include <boost/beast/http/write.hpp>
#include <glaze/json.hpp>

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

namespace asio = boost::asio;
namespace beast = boost::beast;
namespace http = beast::http;

constexpr std::string_view kPgConninfo = "host=127.0.0.1 port=5432 dbname=kaarbit user=postgres";

void require(bool condition, std::string_view message) {
    if (!condition) {
        throw std::runtime_error("ASSERTION FAILED: " + std::string(message));
    }
}

class ScopedEnvVar {
public:
    explicit ScopedEnvVar(const char* name, std::optional<std::string_view> value)
        : name_(name) {
#if defined(_MSC_VER)
        char* raw = nullptr;
        std::size_t len = 0;
        if (_dupenv_s(&raw, &len, name_) == 0 && raw != nullptr) {
            had_prev_ = true;
            prev_value_.assign(raw);
            std::free(raw);
        }
        set_impl(value);
#else
        if (const char* raw = std::getenv(name_); raw != nullptr) {
            had_prev_ = true;
            prev_value_.assign(raw);
        }
        set_impl(value);
#endif
    }

    ~ScopedEnvVar() {
        if (had_prev_) {
            set_impl(prev_value_);
        } else {
            set_impl(std::nullopt);
        }
    }

    ScopedEnvVar(const ScopedEnvVar&) = delete;
    ScopedEnvVar& operator=(const ScopedEnvVar&) = delete;

private:
    void set_impl(std::optional<std::string_view> value) const {
#if defined(_MSC_VER)
        const std::string val_str = value ? std::string(*value) : std::string();
        (void)_putenv_s(name_, val_str.c_str());
#else
        if (value) {
            (void)::setenv(name_, std::string(*value).c_str(), 1);
        } else {
            (void)::unsetenv(name_);
        }
#endif
    }

    const char* name_;
    bool had_prev_{false};
    std::string prev_value_;
};

asio::awaitable<http::response<http::string_body>> send_http_request(
    std::uint16_t port,
    http::verb method,
    std::string_view target,
    std::string body = {}) {
    auto ex = co_await asio::this_coro::executor;
    beast::tcp_stream stream(ex);
    const asio::ip::tcp::endpoint ep{asio::ip::make_address("127.0.0.1"), port};

    stream.expires_after(std::chrono::seconds{10});
    auto [conn_ec] = co_await stream.async_connect(ep, asio::as_tuple(asio::use_awaitable));
    require(!conn_ec, "HTTP client connect failed: " + conn_ec.message());

    http::request<http::string_body> req{method, target, 11};
    req.set(http::field::host, "127.0.0.1");
    req.keep_alive(false);
    if (!body.empty()) {
        req.set(http::field::content_type, "application/json");
        req.body() = std::move(body);
        req.prepare_payload();
    }

    auto [write_ec, wn] = co_await http::async_write(stream, req, asio::as_tuple(asio::use_awaitable));
    (void)wn;
    require(!write_ec, "HTTP client write failed: " + write_ec.message());

    beast::flat_buffer buf;
    http::response<http::string_body> res;
    auto [read_ec, rn] = co_await http::async_read(stream, buf, res, asio::as_tuple(asio::use_awaitable));
    (void)rn;
    require(!read_ec, "HTTP client read failed: " + read_ec.message());

    boost::system::error_code ec;
    stream.socket().shutdown(asio::ip::tcp::socket::shutdown_both, ec);
    co_return res;
}

void assert_cors_headers(
    const http::response<http::string_body>& res,
    std::string_view expected_origin) {
    const auto origin_it = res.find(http::field::access_control_allow_origin);
    require(origin_it != res.end(), "Missing Access-Control-Allow-Origin header");
    require(
        origin_it->value() == expected_origin,
        "Unexpected Access-Control-Allow-Origin: " + std::string(origin_it->value()));

    const auto methods_it = res.find(http::field::access_control_allow_methods);
    require(methods_it != res.end(), "Missing Access-Control-Allow-Methods header");
    require(
        methods_it->value().find("GET") != std::string_view::npos &&
            methods_it->value().find("POST") != std::string_view::npos &&
            methods_it->value().find("OPTIONS") != std::string_view::npos,
        "Access-Control-Allow-Methods must allow GET, POST, OPTIONS");

    const auto headers_it = res.find(http::field::access_control_allow_headers);
    require(headers_it != res.end(), "Missing Access-Control-Allow-Headers header");
    require(
        headers_it->value().find("Content-Type") != std::string_view::npos &&
            headers_it->value().find("Authorization") != std::string_view::npos &&
            headers_it->value().find("X-Admin-Key") != std::string_view::npos,
        "Access-Control-Allow-Headers must allow Content-Type, Authorization, X-Admin-Key");
}

asio::awaitable<void> run_default_cors_and_storefront_checks(std::uint16_t port) {
    // 1. OPTIONS preflight across public routes
    for (const std::string_view route :
         {"/api/config/public", "/stores/discovery", "/buyer/owned", "/auth/login"}) {
        const auto res = co_await send_http_request(port, http::verb::options, route);
        require(res.result() == http::status::no_content,
                "Expected 204 No Content for OPTIONS " + std::string(route));
        assert_cors_headers(res, "*");
    }

    // 2. GET / and GET /store serve the single-file web storefront
    for (const std::string_view html_route : {"/", "/store"}) {
        const auto res = co_await send_http_request(port, http::verb::get, html_route);
        require(res.result() == http::status::ok,
                "Expected 200 OK for GET " + std::string(html_route));
        assert_cors_headers(res, "*");

        const auto ct = res.find(http::field::content_type);
        require(ct != res.end() && ct->value().find("text/html") != std::string_view::npos,
                "Expected text/html Content-Type on " + std::string(html_route));

        require(res.body().find("KAARBIT") != std::string::npos,
                "Storefront HTML missing KAARBIT branding");
        require(res.body().find("href=\"/kaarbit-icon.png\"") != std::string::npos,
                "Storefront HTML missing favicon link for /kaarbit-icon.png");
        require(res.body().find("src=\"/kaarbit-icon.png\"") != std::string::npos,
                "Storefront HTML missing navbar img for /kaarbit-icon.png");
        require(res.body().find("kaarbit-api-base") != std::string::npos,
                "Storefront HTML missing kaarbit-api-base meta tag");
        require(res.body().find("kaarbit://open") != std::string::npos,
                "Storefront HTML missing kaarbit://open deep link");
        require(res.body().find("Buy Now with Paystack") != std::string::npos,
                "Storefront HTML missing Paystack purchase CTA");
    }

    // 2b. GET /kaarbit-icon.png serves the PNG brand icon
    {
        const auto res = co_await send_http_request(port, http::verb::get, "/kaarbit-icon.png");
        require(res.result() == http::status::ok,
                "Expected 200 OK for GET /kaarbit-icon.png");
        assert_cors_headers(res, "*");

        const auto ct = res.find(http::field::content_type);
        require(ct != res.end() && ct->value().find("image/png") != std::string::npos,
                "Expected image/png Content-Type on /kaarbit-icon.png");

        static constexpr std::string_view kPngMagic = "\x89PNG\r\n\x1a\n";
        require(res.body().size() > kPngMagic.size() &&
                    res.body().compare(0, kPngMagic.size(), kPngMagic) == 0,
                "Expected valid PNG signature in /kaarbit-icon.png response body");
    }

    // 3. GET /api/config/public returns safe config without leaking secrets
    {
        const auto res = co_await send_http_request(port, http::verb::get, "/api/config/public");
        require(res.result() == http::status::ok, "Expected 200 OK for GET /api/config/public");
        assert_cors_headers(res, "*");

        const auto ct = res.find(http::field::content_type);
        require(ct != res.end() && ct->value().find("application/json") != std::string_view::npos,
                "Expected application/json Content-Type on /api/config/public");

        control_plane::PublicConfigResponse cfg{};
        require(!glz::read_json(cfg, res.body()),
                "Failed to parse /api/config/public JSON: " + res.body());
        require(cfg.paystack_public_key == "pk_test_pass6_public_12345",
                "Unexpected paystack_public_key");
        require(std::abs(cfg.fx_rate_ngn - 1650.0) < 0.001,
                "Expected fx_rate_ngn == 1650.0");
        require(cfg.client_download_url == "https://github.com/kaarbit/kaarbit/releases/download/v1.0.0/KAARBIT-Setup.exe",
                "Unexpected client_download_url");

        require(res.body().find("sk_live_NEVER_EXPOSE_999") == std::string::npos,
                "Secret Paystack key leaked in /api/config/public");
        require(res.body().find("admin_NEVER_EXPOSE_888") == std::string::npos,
                "Admin key leaked in /api/config/public");
        require(res.body().find("paystack_secret_key") == std::string::npos,
                "paystack_secret_key field leaked in /api/config/public");
        require(res.body().find("admin_key") == std::string::npos,
                "admin_key field leaked in /api/config/public");
    }

    // 4. Regular API routes & error responses also include CORS headers
    {
        const auto ok_res = co_await send_http_request(port, http::verb::get, "/stores/discovery");
        require(ok_res.result() == http::status::ok, "Expected 200 OK for GET /stores/discovery");
        assert_cors_headers(ok_res, "*");

        const auto err_res = co_await send_http_request(port, http::verb::get, "/buyer/owned");
        require(err_res.result() == http::status::bad_request, "Expected 400 for GET /buyer/owned without buyer_id");
        assert_cors_headers(err_res, "*");
    }
}

asio::awaitable<void> run_env_cors_and_defaults_checks(std::uint16_t port) {
    const auto preflight = co_await send_http_request(port, http::verb::options, "/api/config/public");
    require(preflight.result() == http::status::no_content,
            "Expected 204 No Content for OPTIONS /api/config/public");
    assert_cors_headers(preflight, "https://store.kaarbit.ng");

    const auto cfg_res = co_await send_http_request(port, http::verb::get, "/api/config/public");
    require(cfg_res.result() == http::status::ok, "Expected 200 OK for GET /api/config/public");
    assert_cors_headers(cfg_res, "https://store.kaarbit.ng");

    control_plane::PublicConfigResponse cfg{};
    require(!glz::read_json(cfg, cfg_res.body()),
            "Failed to parse /api/config/public JSON: " + cfg_res.body());
    require(std::abs(cfg.fx_rate_ngn - 1600.0) < 0.001,
            "Expected default fx_rate_ngn == 1600.0");
    require(!cfg.client_download_url.empty() &&
                cfg.client_download_url.find("github.com") != std::string::npos,
            "Expected non-empty GitHub placeholder client_download_url");
}

template <typename CoroFn>
void run_server_test_case(const control_plane::ServerConfig& cfg, CoroFn&& fn) {
    asio::io_context ioc{1};
    control_plane::ControlPlaneServer server{ioc, cfg};
    server.start();
    const std::uint16_t port = server.bound_port();

    std::exception_ptr test_err;
    asio::co_spawn(
        ioc.get_executor(),
        [&]() -> asio::awaitable<void> {
            try {
                co_await fn(port);
            } catch (...) {
                test_err = std::current_exception();
            }
            server.stop();
            ioc.stop();
        },
        asio::detached);

    ioc.run();
    if (test_err) {
        std::rethrow_exception(test_err);
    }
}

} // namespace

int main() {
    try {
        control_plane::ensure_sodium_init();
        const auto kp = control_plane::generate_ed25519_keypair();

        // Case A: Default CORS "*" + explicit public config values + secret non-leakage
        {
            ScopedEnvVar cors_guard("KAARBIT_CORS_ORIGIN", std::nullopt);
            control_plane::ServerConfig cfg{};
            cfg.bind_address = "127.0.0.1";
            cfg.port = 0;
            cfg.pg_conninfo = std::string(kPgConninfo);
            cfg.enable_redis = false;
            cfg.paystack_public_key = "pk_test_pass6_public_12345";
            cfg.paystack_secret_key = "sk_live_NEVER_EXPOSE_999";
            cfg.admin_key = "admin_NEVER_EXPOSE_888";
            cfg.default_fx_rate_ngn = "1650.0000";
            cfg.client_download_url = "https://github.com/kaarbit/kaarbit/releases/download/v1.0.0/KAARBIT-Setup.exe";
            cfg.ed25519_public_key = kp.public_key;
            cfg.ed25519_secret_key = kp.secret_key;

            run_server_test_case(cfg, [](std::uint16_t port) {
                return run_default_cors_and_storefront_checks(port);
            });
        }

        // Case B: Env-based KAARBIT_CORS_ORIGIN + default fx_rate_ngn (1600) + default placeholder URL
        {
            ScopedEnvVar cors_guard("KAARBIT_CORS_ORIGIN", "https://store.kaarbit.ng");
            control_plane::ServerConfig cfg{};
            cfg.bind_address = "127.0.0.1";
            cfg.port = 0;
            cfg.pg_conninfo = std::string(kPgConninfo);
            cfg.enable_redis = false;
            cfg.ed25519_public_key = kp.public_key;
            cfg.ed25519_secret_key = kp.secret_key;

            run_server_test_case(cfg, [](std::uint16_t port) {
                return run_env_cors_and_defaults_checks(port);
            });
        }

        std::cout << "[PASS] Pass 6 Acceptance Gate (e2e_pass6_web_storefront)\n"
                  << "  CORS preflight (OPTIONS -> 204 + headers)    = verified\n"
                  << "  Env KAARBIT_CORS_ORIGIN override             = verified\n"
                  << "  GET / and GET /store HTML serving            = verified\n"
                  << "  GET /api/config/public & secret isolation    = verified\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "[FAIL] e2e_pass6_web_storefront: " << ex.what() << '\n';
        return 1;
    }
}
