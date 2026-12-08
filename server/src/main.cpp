#include "protocol.hpp"
#include "server/config.hpp"
#include "server/crypto.hpp"
#include "server/http_server.hpp"

#include <boost/asio/io_context.hpp>
#include <boost/asio/signal_set.hpp>

#include <charconv>
#include <csignal>
#include <cstdlib>
#include <iostream>
#include <string>
#include <string_view>

namespace {

std::string get_env_or(const char* name, std::string_view fallback) {
#if defined(_MSC_VER)
    char* raw = nullptr;
    std::size_t len = 0;
    if (_dupenv_s(&raw, &len, name) == 0 && raw != nullptr) {
        std::string value(raw);
        std::free(raw);
        if (!value.empty()) {
            return value;
        }
    }
#else
    if (const char* raw = std::getenv(name); raw != nullptr && *raw != '\0') {
        return std::string(raw);
    }
#endif
    return std::string(fallback);
}

std::uint16_t parse_port_or(const std::string& raw, std::uint16_t fallback) noexcept {
    std::uint16_t value = fallback;
    const auto [ptr, ec] = std::from_chars(raw.data(), raw.data() + raw.size(), value);
    if (ec != std::errc{} || ptr != raw.data() + raw.size()) {
        return fallback;
    }
    return value;
}

std::int64_t parse_i64_or(const std::string& raw, std::int64_t fallback) noexcept {
    std::int64_t value = fallback;
    const auto [ptr, ec] = std::from_chars(raw.data(), raw.data() + raw.size(), value);
    if (ec != std::errc{} || ptr != raw.data() + raw.size()) {
        return fallback;
    }
    return value;
}

} // namespace

int main(int argc, char** argv) {
    static_assert(sizeof(p2p::PacketHeader) == 10, "PacketHeader must be exactly 10 bytes");

    try {
        control_plane::ensure_sodium_init();
        const auto kp = control_plane::generate_ed25519_keypair();

        control_plane::ServerConfig config{};
        config.bind_address = get_env_or("KAARBIT_BIND_ADDR", "127.0.0.1");
        config.port = parse_port_or(get_env_or("KAARBIT_PORT", "8080"), 8080);
        config.pg_conninfo = get_env_or(
            "KAARBIT_PG_CONNINFO",
            "host=127.0.0.1 port=5432 dbname=kaarbit user=postgres");
        config.redis_host = get_env_or("KAARBIT_REDIS_HOST", "127.0.0.1");
        config.redis_port = get_env_or("KAARBIT_REDIS_PORT", "6379");
        {
            const std::string disable_redis = get_env_or("KAARBIT_DISABLE_REDIS", "");
            const std::string enable_redis = get_env_or("KAARBIT_ENABLE_REDIS", "");
            if (disable_redis == "1" || disable_redis == "true" ||
                enable_redis == "0" || enable_redis == "false") {
                config.enable_redis = false;
            }
            for (int i = 1; i < argc; ++i) {
                if (std::string_view(argv[i]) == "--disable-redis") {
                    config.enable_redis = false;
                }
            }
        }
        config.paddle_webhook_secret = get_env_or(
            "KAARBIT_PADDLE_SECRET",
            "dev_paddle_webhook_secret");
        config.default_fx_rate_ngn = get_env_or("KAARBIT_FX_RATE_NGN", "1600.0000");
        config.paystack_secret_key = get_env_or("KAARBIT_PAYSTACK_SECRET_KEY", "");
        config.paystack_public_key = get_env_or("KAARBIT_PAYSTACK_PUBLIC_KEY", "");
        config.admin_key = get_env_or("KAARBIT_ADMIN_KEY", "");
        config.geoip_db_path = get_env_or("KAARBIT_GEOIP_DB", "");
        config.admin_web_html_path = get_env_or("KAARBIT_ADMIN_WEB_PATH", "");
        config.cors_origin = get_env_or("KAARBIT_CORS_ORIGIN", "*");
        config.client_download_url = get_env_or(
            "KAARBIT_CLIENT_DOWNLOAD_URL",
            "https://github.com/kaarbit/kaarbit/releases/latest");
        config.store_web_html_path = get_env_or("KAARBIT_STORE_WEB_PATH", "");
        config.kaarbit_hosted_dir = get_env_or("KAARBIT_HOSTED_DIR", "data/kaarbit_hosted");
        config.spotlight_top_songs = static_cast<std::int32_t>(
            parse_i64_or(get_env_or("KAARBIT_SPOTLIGHT_TOP_SONGS", "20"), 20));
        config.spotlight_top_movies = static_cast<std::int32_t>(
            parse_i64_or(get_env_or("KAARBIT_SPOTLIGHT_TOP_MOVIES", "10"), 10));
        config.spotlight_grace_seconds =
            parse_i64_or(get_env_or("KAARBIT_SPOTLIGHT_GRACE_SECONDS", "172800"), 172800);
        config.resend_api_key = get_env_or("RESEND_API_KEY", "");
        config.resend_from_email = get_env_or("RESEND_FROM_EMAIL", "milestones@kaarbit.ng");
        config.resend_api_base_url =
            get_env_or("KAARBIT_RESEND_API_BASE_URL", "https://api.resend.com");
        config.paystack_api_base_url =
            get_env_or("KAARBIT_PAYSTACK_API_BASE_URL", "https://api.paystack.co");
        config.payout_worker_interval_ms =
            parse_i64_or(get_env_or("KAARBIT_PAYOUT_WORKER_INTERVAL_MS", "5000"), 5000);
        config.payout_submitting_timeout_seconds =
            parse_i64_or(get_env_or("KAARBIT_PAYOUT_SUBMITTING_TIMEOUT_SEC", "60"), 60);
        config.payout_reconcile_interval_seconds =
            parse_i64_or(get_env_or("KAARBIT_PAYOUT_RECONCILE_INTERVAL_SEC", "900"), 900);
        config.payout_reconcile_min_age_seconds =
            parse_i64_or(get_env_or("KAARBIT_PAYOUT_RECONCILE_MIN_AGE_SEC", "600"), 600);
        {
            const std::string trust_proxy = get_env_or("KAARBIT_TRUST_PROXY", "");
            config.trust_forwarded_for = (trust_proxy == "1" || trust_proxy == "true");
        }
        config.ed25519_public_key = kp.public_key;
        config.ed25519_secret_key = kp.secret_key;

        boost::asio::io_context ioc{1};
        control_plane::ControlPlaneServer server{ioc, config};
        server.start();

        boost::asio::signal_set signals(ioc, SIGINT, SIGTERM);
        signals.async_wait([&](const boost::system::error_code&, int) {
            server.stop();
            ioc.stop();
        });

        std::cout << "KAARBIT Control Plane listening on "
                  << config.bind_address << ":" << server.bound_port()
                  << " (Ed25519 PK=" << control_plane::bytes_to_hex(kp.public_key) << ")\n";

        ioc.run();
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "Fatal control plane error: " << ex.what() << '\n';
        return 1;
    }
}
