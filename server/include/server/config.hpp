#pragma once

#include <array>
#include <chrono>
#include <cstdint>
#include <string>

namespace control_plane {

struct ServerConfig {
    std::string bind_address{"127.0.0.1"};
    std::uint16_t port{8080};
    std::string pg_conninfo{"host=127.0.0.1 port=5432 dbname=kaarbit user=postgres"};
    std::string redis_host{"127.0.0.1"};
    std::string redis_port{"6379"};
    std::chrono::milliseconds redis_timeout{1000};
    std::string paddle_webhook_secret{"dev_paddle_webhook_secret"};
    std::string paystack_secret_key;
    std::string paystack_public_key;
    // Stored as exact decimal text for PostgreSQL NUMERIC(12,4); no floating-point math.
    std::string default_fx_rate_ngn{"1600.0000"};
    std::array<std::uint8_t, 32> ed25519_public_key{};
    std::array<std::uint8_t, 64> ed25519_secret_key{};
    bool enable_redis{true};
    std::string admin_key;
    std::string geoip_db_path;
    std::string admin_web_html_path;
    bool trust_forwarded_for{false};
    std::string cors_origin;
    std::string client_download_url;
    std::string store_web_html_path;
    std::string kaarbit_hosted_dir{"data/kaarbit_hosted"};
    std::int32_t spotlight_top_songs{20};
    std::int32_t spotlight_top_movies{10};
    std::int64_t spotlight_grace_seconds{48LL * 3600LL};
    std::string resend_api_key;
    std::string resend_from_email{"milestones@kaarbit.ng"};
    std::string resend_api_base_url{"https://api.resend.com"};
    std::string paystack_api_base_url{"https://api.paystack.co"};
    std::int64_t payout_worker_interval_ms{5000};
    std::int64_t payout_submitting_timeout_seconds{60};
    std::int64_t payout_reconcile_interval_seconds{900};
    std::int64_t payout_reconcile_min_age_seconds{600};
    bool enable_background_workers{true};
};

} // namespace control_plane
