#include "server/ban_cache.hpp"
#include "server/config.hpp"
#include "server/crypto.hpp"
#include "server/geoip.hpp"
#include "server/http_server.hpp"
#include "server/ledger_db.hpp"
#include "server/router.hpp"
#include "server/ws_presence.hpp"

#ifdef _WIN32
#include "desktop/desktop_controller.hpp"
#endif

#include <boost/asio/as_tuple.hpp>
#include <boost/asio/awaitable.hpp>
#include <boost/asio/co_spawn.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/address.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/post.hpp>
#include <boost/asio/use_awaitable.hpp>
#include <boost/beast/core/buffers_to_string.hpp>
#include <boost/beast/core/flat_buffer.hpp>
#include <boost/beast/core/tcp_stream.hpp>
#include <boost/beast/http/field.hpp>
#include <boost/beast/http/message.hpp>
#include <boost/beast/http/read.hpp>
#include <boost/beast/http/status.hpp>
#include <boost/beast/http/string_body.hpp>
#include <boost/beast/http/verb.hpp>
#include <boost/beast/http/write.hpp>
#include <boost/beast/websocket/stream.hpp>
#include <glaze/json.hpp>
#include <libpq-fe.h>

#include <chrono>
#include <cmath>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace pass3_test_detail {

struct WsGenericFrame {
    std::string type;
    std::string status;
    std::string detail;
    std::string message_id;
    std::string target_user_id;
    bool is_broadcast{false};
    std::string title;
    std::string body;
};

} // namespace pass3_test_detail

namespace {

namespace asio = boost::asio;
namespace beast = boost::beast;
namespace http = beast::http;
namespace websocket = beast::websocket;

constexpr std::string_view kAdminKey = "pass3_test_admin_secret_key_99";
constexpr std::string_view kPgConninfo = "host=127.0.0.1 port=5432 dbname=kaarbit user=postgres";

void require(bool condition, std::string_view message) {
    if (!condition) {
        throw std::runtime_error("ASSERTION FAILED: " + std::string(message));
    }
}

struct DbBanCleanupGuard {
    ~DbBanCleanupGuard() {
        PGconn* conn = PQconnectdb(std::string(kPgConninfo).c_str());
        if (conn != nullptr && PQstatus(conn) == CONNECTION_OK) {
            PQclear(PQexec(conn, "UPDATE ip_bans SET active = FALSE WHERE active = TRUE"));
            PQclear(PQexec(conn, "UPDATE user_bans SET active = FALSE WHERE active = TRUE"));
        }
        if (conn != nullptr) {
            PQfinish(conn);
        }
    }
};

asio::awaitable<http::response<http::string_body>> send_http_request(
    std::uint16_t port,
    http::verb method,
    std::string_view target,
    std::string body,
    std::string_view admin_key = {},
    std::string_view paddle_sig = {},
    std::string_view forwarded_for = {}) {
    auto ex = co_await asio::this_coro::executor;
    beast::tcp_stream stream(ex);
    const asio::ip::tcp::endpoint ep{asio::ip::make_address("127.0.0.1"), port};

    stream.expires_after(std::chrono::seconds{10});
    auto [conn_ec] = co_await stream.async_connect(ep, asio::as_tuple(asio::use_awaitable));
    require(!conn_ec, "HTTP client connect failed: " + conn_ec.message());

    http::request<http::string_body> req{method, target, 11};
    req.set(http::field::host, "127.0.0.1");
    req.set(http::field::content_type, "application/json");
    req.keep_alive(false);
    if (!admin_key.empty()) {
        req.set("X-Admin-Key", admin_key);
    }
    if (!paddle_sig.empty()) {
        req.set("Paddle-Signature", paddle_sig);
    }
    if (!forwarded_for.empty()) {
        req.set("X-Forwarded-For", forwarded_for);
    }
    req.body() = std::move(body);
    req.prepare_payload();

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

asio::awaitable<pass3_test_detail::WsGenericFrame> read_ws_frame(
    websocket::stream<beast::tcp_stream>& ws) {
    beast::flat_buffer buf;
    auto [rec, rn] = co_await ws.async_read(buf, asio::as_tuple(asio::use_awaitable));
    (void)rn;
    require(!rec, "WS read failed: " + rec.message());
    pass3_test_detail::WsGenericFrame frame{};
    const std::string raw = beast::buffers_to_string(buf.data());
    require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(frame, raw),
            "Failed to parse WS frame: " + raw);
    co_return frame;
}

asio::awaitable<pass3_test_detail::WsGenericFrame> read_ws_until_type(
    websocket::stream<beast::tcp_stream>& ws,
    std::string_view expected_type) {
    for (int i = 0; i < 16; ++i) {
        auto frame = co_await read_ws_frame(ws);
        if (frame.type == expected_type) {
            co_return frame;
        }
    }
    throw std::runtime_error("Timed out waiting for WS frame type: " + std::string(expected_type));
}

asio::awaitable<pass3_test_detail::WsGenericFrame> send_ws_and_read_ack(
    websocket::stream<beast::tcp_stream>& ws,
    std::string_view json_msg) {
    auto [wec, wn] = co_await ws.async_write(asio::buffer(json_msg), asio::as_tuple(asio::use_awaitable));
    (void)wn;
    require(!wec, "WS write failed: " + wec.message());
    co_return co_await read_ws_frame(ws);
}

asio::awaitable<std::string> topup_and_buy(
    std::uint16_t port,
    std::string_view paddle_secret,
    const std::string& buyer_id,
    const std::string& seller_id,
    const std::string& pack_id,
    std::int64_t price_cents) {
    {
        const control_plane::PaddleWebhookRequest topup{
            .event_id = "evt_" + control_plane::generate_uuid_v4(),
            .event_type = "transaction.completed",
            .buyer_id = buyer_id,
            .amount_cents = price_cents + 500,
            .fx_rate_ngn = "1600.0000",
        };
        std::string body;
        (void)glz::write_json(topup, body);
        const std::string sig = control_plane::compute_paddle_signature_header(
            paddle_secret, "1700000000", body);
        const auto res = co_await send_http_request(
            port, http::verb::post, "/webhook/paddle", body, {}, sig);
        require(res.result() == http::status::ok, "Topup failed: " + res.body());
    }

    const control_plane::BuyRequest buy{
        .buyer_id = buyer_id,
        .seller_id = seller_id,
        .pack_id = pack_id,
        .amount_cents = price_cents,
        .fx_rate_ngn = "1600.0000",
        .pack_title = "Pass 3 Test Pack",
    };
    std::string buy_body;
    (void)glz::write_json(buy, buy_body);
    const auto res = co_await send_http_request(port, http::verb::post, "/buy", buy_body);
    require(res.result() == http::status::ok, "Buy failed: " + res.body());

    control_plane::BuyResponse parsed{};
    require(!glz::read_json(parsed, res.body()), "Failed to parse /buy response");
    co_return parsed.receipt_token.receipt_id;
}

asio::awaitable<void> run_pass3_control_plane_checks(control_plane::ControlPlaneServer& server) {
    auto ex = co_await asio::this_coro::executor;
    const std::uint16_t port = server.bound_port();
    const auto& cfg = server.config();

    // 0. GeoIP fallback check (no .mmdb configured)
    {
        control_plane::GeoIpService geoip;
        require(!geoip.is_loaded(), "GeoIP should not be loaded without mmdb");
        const auto local_geo = geoip.lookup_ip("127.0.0.1");
        require(local_geo.region == "Local" && local_geo.country_code == "LOCAL",
                "Expected Local/LOCAL for 127.0.0.1");
        const auto pub_geo = geoip.lookup_ip("8.8.8.8");
        require(pub_geo.region == "UNKNOWN" && pub_geo.country_code == "UNKNOWN",
                "Expected UNKNOWN/UNKNOWN for public IP without mmdb");
    }

    // 1. Admin auth enforcement & /admin web UI
    {
        const auto unauth = co_await send_http_request(port, http::verb::get, "/admin/telemetry", {});
        require(unauth.result() == http::status::unauthorized, "Expected 401 without X-Admin-Key");

        const auto bad_auth = co_await send_http_request(
            port, http::verb::get, "/admin/telemetry", {}, "wrong_key");
        require(bad_auth.result() == http::status::unauthorized, "Expected 401 with wrong X-Admin-Key");

        const auto html_res = co_await send_http_request(port, http::verb::get, "/admin", {});
        require(html_res.result() == http::status::ok, "GET /admin should serve index.html");
        require(html_res.body().find("KAARBIT ADMIN CONTROL PANEL") != std::string::npos,
                "GET /admin HTML missing title");
    }

    // Baseline telemetry before Pass 3 transactions
    control_plane::AdminTelemetryResponse baseline_tel{};
    {
        const auto res = co_await send_http_request(
            port, http::verb::get, "/admin/telemetry", {}, kAdminKey);
        require(res.result() == http::status::ok, "Baseline telemetry failed: " + res.body());
        require(!glz::read_json(baseline_tel, res.body()), "Failed to parse baseline telemetry");
        require(baseline_tel.pg_ok, "Telemetry pg_ok must be true");
    }

    const std::string seller_id = control_plane::generate_uuid_v4();
    const std::string low_seller_id = control_plane::generate_uuid_v4();
    const std::string buyer1_id = control_plane::generate_uuid_v4();
    const std::string buyer2_id = control_plane::generate_uuid_v4();
    const std::string buyer3_id = control_plane::generate_uuid_v4();
    const std::string pack_id = control_plane::generate_uuid_v4();
    const std::string low_pack_id = control_plane::generate_uuid_v4();

    auto& db = server.ledger_db();
    require((co_await db.register_user(seller_id, "Pass3 Seller", "")).status == control_plane::LedgerStatus::Ok, "Failed to register seller");
    require((co_await db.register_user(low_seller_id, "Pass3 Low Seller", "")).status == control_plane::LedgerStatus::Ok, "Failed to register low_seller");
    require((co_await db.register_user(buyer1_id, "Pass3 Buyer1", "")).status == control_plane::LedgerStatus::Ok, "Failed to register buyer1");
    require((co_await db.register_user(buyer2_id, "Pass3 Buyer2", "")).status == control_plane::LedgerStatus::Ok, "Failed to register buyer2");
    require((co_await db.register_user(buyer3_id, "Pass3 Buyer3", "")).status == control_plane::LedgerStatus::Ok, "Failed to register buyer3");

    // Connect Seller WS + Buyer1 WS
    const asio::ip::tcp::endpoint ep{asio::ip::make_address("127.0.0.1"), port};
    const std::string host = "127.0.0.1:" + std::to_string(port);

    websocket::stream<beast::tcp_stream> seller_ws(ex);
    auto [ec1] = co_await beast::get_lowest_layer(seller_ws).async_connect(ep, asio::as_tuple(asio::use_awaitable));
    require(!ec1, "Seller WS connect failed");
    auto [hs1] = co_await seller_ws.async_handshake(host, "/ws", asio::as_tuple(asio::use_awaitable));
    require(!hs1, "Seller WS handshake failed");
    {
        const auto ack = co_await send_ws_and_read_ack(
            seller_ws,
            R"({"type":"register","peer_id":")" + seller_id +
                R"(","store_id":")" + seller_id +
                R"(","seller_id":")" + seller_id +
                R"(","store_name":"Pass3 Trusted Store","role":"seller"})");
        require(ack.type == "registered" && ack.status == "ok", "Seller WS register failed");

        const auto pack_ack = co_await send_ws_and_read_ack(
            seller_ws,
            R"({"type":"announce_pack","pack_id":")" + pack_id +
                R"(","role":"seller","title":"Pass3 Beats","artist":"Maker","media_type":"MUSIC","price_cents":1000})");
        require(pack_ack.type == "pack_announced", "Seller announce_pack failed");
    }

    websocket::stream<beast::tcp_stream> buyer_ws(ex);
    auto [ec2] = co_await beast::get_lowest_layer(buyer_ws).async_connect(ep, asio::as_tuple(asio::use_awaitable));
    require(!ec2, "Buyer WS connect failed");
    auto [hs2] = co_await buyer_ws.async_handshake(host, "/ws", asio::as_tuple(asio::use_awaitable));
    require(!hs2, "Buyer WS handshake failed");
    {
        const auto ack = co_await send_ws_and_read_ack(
            buyer_ws,
            R"({"type":"register","peer_id":")" + buyer1_id + R"(","role":"buyer"})");
        require(ack.type == "registered" && ack.status == "ok", "Buyer WS register failed");
    }

    // Verify initial reputation is "New Seller"
    {
        const auto res = co_await send_http_request(port, http::verb::get, "/stores/online", {});
        require(res.result() == http::status::ok, "/stores/online failed");
        control_plane::OnlineStoresResponse parsed{};
        require(!glz::read_json(parsed, res.body()), "Parse /stores/online failed");
        require(parsed.stores.size() == 1U, "Expected 1 online store");
        require(parsed.stores[0].reputation_tag == "New Seller",
                "Expected New Seller, got: " + parsed.stores[0].reputation_tag);
        require(parsed.stores[0].rating_count == 0, "Expected 0 ratings initially");
    }

    // 2. Verified-purchase rating & reputation transition: New Seller -> Trusted
    {
        // Fake receipt must fail with 404
        const control_plane::CreateRatingRequest fake_req{
            .receipt_id = control_plane::generate_uuid_v4(),
            .buyer_id = buyer1_id,
            .stars = 5,
            .comment = "Fake",
        };
        std::string fake_body;
        (void)glz::write_json(fake_req, fake_body);
        const auto fake_res = co_await send_http_request(port, http::verb::post, "/ratings", fake_body);
        require(fake_res.result() == http::status::not_found, "Expected 404 for fake receipt rating");

        const std::string r1 = co_await topup_and_buy(
            port, cfg.paddle_webhook_secret, buyer1_id, seller_id, pack_id, 1000);
        const std::string r2 = co_await topup_and_buy(
            port, cfg.paddle_webhook_secret, buyer2_id, seller_id, pack_id, 1000);
        const std::string r3 = co_await topup_and_buy(
            port, cfg.paddle_webhook_secret, buyer3_id, seller_id, pack_id, 1000);

        auto submit_rate = [&](const std::string& rid, const std::string& bid, int stars) -> asio::awaitable<http::status> {
            const control_plane::CreateRatingRequest req{
                .receipt_id = rid,
                .buyer_id = bid,
                .stars = stars,
                .comment = "Great sound",
            };
            std::string body;
            (void)glz::write_json(req, body);
            const auto res = co_await send_http_request(port, http::verb::post, "/ratings", body);
            co_return res.result();
        };

        require((co_await submit_rate(r1, buyer1_id, 5)) == http::status::ok, "Rating 1 failed");
        require((co_await submit_rate(r1, buyer1_id, 5)) == http::status::conflict, "Duplicate rating must return 409");
        require((co_await submit_rate(r2, buyer2_id, 5)) == http::status::ok, "Rating 2 failed");
        require((co_await submit_rate(r3, buyer3_id, 4)) == http::status::ok, "Rating 3 failed");

        const auto stores_res = co_await send_http_request(port, http::verb::get, "/stores/online", {});
        control_plane::OnlineStoresResponse parsed{};
        require(!glz::read_json(parsed, stores_res.body()), "Parse /stores/online failed");
        require(parsed.stores.size() == 1U, "Expected 1 online store");
        require(parsed.stores[0].reputation_tag == "Trusted",
                "Expected Trusted after 3 high ratings, got: " + parsed.stores[0].reputation_tag);
        require(parsed.stores[0].rating_count == 3, "Expected rating_count == 3");
        require(std::abs(parsed.stores[0].avg_rating - 4.67) < 0.05, "Expected avg_rating ~ 4.67");
    }

    // 3. Abuse reports -> Caution -> Resolved -> Trusted
    std::string rep1_id;
    std::string rep2_id;
    {
        auto create_rep = [&](const std::string& reporter, const std::string& target) -> asio::awaitable<std::string> {
            const control_plane::CreateReportRequest req{
                .reporter_id = reporter,
                .target_user_id = target,
                .pack_id = pack_id,
                .category = "DMCA / Copyright",
                .details = "Test report",
            };
            std::string body;
            (void)glz::write_json(req, body);
            const auto res = co_await send_http_request(port, http::verb::post, "/reports", body);
            require(res.result() == http::status::ok, "POST /reports failed: " + res.body());
            control_plane::CreateReportResponse parsed{};
            require(!glz::read_json(parsed, res.body()), "Parse /reports failed");
            co_return parsed.report_id;
        };

        rep1_id = co_await create_rep(buyer1_id, seller_id);
        rep2_id = co_await create_rep(buyer2_id, seller_id);

        const auto stores_res = co_await send_http_request(port, http::verb::get, "/stores/online", {});
        control_plane::OnlineStoresResponse parsed{};
        require(!glz::read_json(parsed, stores_res.body()), "Parse /stores/online failed");
        require(parsed.stores[0].reputation_tag == "Caution",
                "Expected Caution with 2 open reports, got: " + parsed.stores[0].reputation_tag);

        const auto admin_reps = co_await send_http_request(
            port, http::verb::get, "/admin/reports?status=OPEN", {}, kAdminKey);
        require(admin_reps.result() == http::status::ok, "GET /admin/reports failed");
        control_plane::AdminReportsResponse reps_dto{};
        require(!glz::read_json(reps_dto, admin_reps.body()), "Parse /admin/reports failed");
        require(reps_dto.reports.size() >= 2U, "Expected >= 2 open reports");

        for (const auto& rid : {rep1_id, rep2_id}) {
            const control_plane::AdminResolveReportRequest res_req{
                .report_id = rid,
                .status = "DISMISSED",
                .resolution_note = "Verified false positive",
            };
            std::string body;
            (void)glz::write_json(res_req, body);
            const auto r = co_await send_http_request(
                port, http::verb::post, "/admin/reports/resolve", body, kAdminKey);
            require(r.result() == http::status::ok, "POST /admin/reports/resolve failed");
        }

        const auto stores_after = co_await send_http_request(port, http::verb::get, "/stores/online", {});
        control_plane::OnlineStoresResponse parsed_after{};
        require(!glz::read_json(parsed_after, stores_after.body()), "Parse /stores/online failed");
        require(parsed_after.stores[0].reputation_tag == "Trusted",
                "Expected Trusted after dismissing reports, got: " + parsed_after.stores[0].reputation_tag);
    }

    // 4. Low-star rating -> Caution
    {
        const std::string low_r = co_await topup_and_buy(
            port, cfg.paddle_webhook_secret, buyer1_id, low_seller_id, low_pack_id, 1000);
        const control_plane::CreateRatingRequest req{
            .receipt_id = low_r,
            .buyer_id = buyer1_id,
            .stars = 1,
            .comment = "Corrupt audio",
        };
        std::string body;
        (void)glz::write_json(req, body);
        const auto res = co_await send_http_request(port, http::verb::post, "/ratings", body);
        require(res.result() == http::status::ok, "Low rating failed");
        control_plane::CreateRatingResponse parsed{};
        require(!glz::read_json(parsed, res.body()), "Parse low rating failed");
        require(parsed.seller_reputation.reputation_tag == "Caution",
                "Expected Caution for 1-star seller");
    }

    // 5. Admin message delivery (targeted + broadcast) via WS and GET /messages
    {
        const control_plane::AdminSendMessageRequest targeted{
            .target_user_id = buyer1_id,
            .title = "Targeted Warning",
            .body = "Please review your recent upload.",
        };
        std::string t_body;
        (void)glz::write_json(targeted, t_body);
        const auto t_res = co_await send_http_request(
            port, http::verb::post, "/admin/message", t_body, kAdminKey);
        require(t_res.result() == http::status::ok, "POST /admin/message (targeted) failed");
        control_plane::AdminSendMessageResponse t_parsed{};
        require(!glz::read_json(t_parsed, t_res.body()), "Parse admin message response failed");
        require(t_parsed.delivered_live_sessions >= 1U, "Expected live delivery to buyer WS");

        const auto ws_ev = co_await read_ws_until_type(buyer_ws, "admin_message");
        require(ws_ev.type == "admin_message" && ws_ev.title == "Targeted Warning" && !ws_ev.is_broadcast,
                "Buyer WS did not receive targeted admin_message");

        // Broadcast to all online nodes (seller_ws + buyer_ws)
        const control_plane::AdminSendMessageRequest broadcast{
            .target_user_id = "",
            .title = "Network Maintenance",
            .body = "Scheduled window at 03:00 UTC.",
        };
        std::string b_body;
        (void)glz::write_json(broadcast, b_body);
        const auto b_res = co_await send_http_request(
            port, http::verb::post, "/admin/message", b_body, kAdminKey);
        require(b_res.result() == http::status::ok, "POST /admin/message (broadcast) failed");

        const auto seller_ev = co_await read_ws_until_type(seller_ws, "admin_message");
        const auto buyer_bc = co_await read_ws_until_type(buyer_ws, "admin_message");
        require(seller_ev.type == "admin_message" && seller_ev.is_broadcast,
                "Seller WS did not receive broadcast admin_message");
        require(buyer_bc.type == "admin_message" && buyer_bc.is_broadcast,
                "Buyer WS did not receive broadcast admin_message");

        const auto msg_res = co_await send_http_request(
            port, http::verb::get, "/messages?user_id=" + buyer1_id, {});
        require(msg_res.result() == http::status::ok, "GET /messages failed");
        control_plane::UserMessagesResponse msgs{};
        require(!glz::read_json(msgs, msg_res.body()), "Parse /messages failed");
        require(msgs.messages.size() >= 2U, "Expected >= 2 persisted messages for buyer1");
    }

    // 6. Telemetry verification (while seller_ws & buyer_ws are active)
    {
        const auto res = co_await send_http_request(
            port, http::verb::get, "/admin/telemetry", {}, kAdminKey);
        require(res.result() == http::status::ok, "GET /admin/telemetry failed");
        control_plane::AdminTelemetryResponse tel{};
        require(!glz::read_json(tel, res.body()), "Parse telemetry failed");
        require(tel.pg_ok && tel.pg_ping_ms >= 0.0, "Telemetry pg_ok/pg_ping_ms invalid");
        require(tel.redis_status == "disabled", "Expected redis_status == disabled");
        require(tel.active_ws_connections == 2U, "Expected 2 active WS connections");
        require(tel.active_sellers == 1U && tel.active_buyers == 1U, "Expected 1 seller and 1 buyer");
        require(!tel.regional_breakdown.empty() && tel.regional_breakdown[0].region == "Local",
                "Expected Local regional_breakdown entry");
        // 4 purchases * 1000 cents = +4000 cents volume; 15% fee = +600 cents revenue
        require(tel.volume_all_time_cents - baseline_tel.volume_all_time_cents == 4000,
                "Unexpected all-time volume delta");
        require(tel.revenue_all_time_cents - baseline_tel.revenue_all_time_cents == 600,
                "Unexpected all-time revenue delta");
        require(tel.volume_24h_cents - baseline_tel.volume_24h_cents == 4000,
                "Unexpected 24h volume delta");
        require(tel.revenue_24h_cents - baseline_tel.revenue_24h_cents == 600,
                "Unexpected 24h revenue delta");
    }

    // 7. User ban enforcement: live WS disconnect, store eviction, HTTP 403, WS upgrade reject, unban
    {
        const control_plane::AdminBanUserRequest ban_req{
            .user_id = seller_id,
            .reason = "Policy violation",
            .duration_seconds = 0,
        };
        std::string ban_body;
        (void)glz::write_json(ban_req, ban_body);
        const auto ban_res = co_await send_http_request(
            port, http::verb::post, "/admin/ban-user", ban_body, kAdminKey);
        require(ban_res.result() == http::status::ok, "POST /admin/ban-user failed: " + ban_res.body());
        control_plane::AdminBanResponse ban_parsed{};
        require(!glz::read_json(ban_parsed, ban_res.body()), "Parse ban-user response failed");
        require(ban_parsed.disconnected_sessions == 1U, "Expected 1 disconnected seller WS");

        // Store must be evicted immediately
        const auto stores_res = co_await send_http_request(port, http::verb::get, "/stores/online", {});
        control_plane::OnlineStoresResponse parsed{};
        require(!glz::read_json(parsed, stores_res.body()), "Parse /stores/online failed");
        require(parsed.stores.empty(), "Banned seller store must be evicted from /stores/online");

        // HTTP endpoint for banned user must return 403
        const auto sales_res = co_await send_http_request(
            port, http::verb::get, "/seller/sales?seller_id=" + seller_id, {});
        require(sales_res.result() == http::status::forbidden, "Expected 403 for banned user HTTP");

        // WS upgrade with ?user_id=<banned> must be rejected
        websocket::stream<beast::tcp_stream> banned_ws(ex);
        auto [c_ec] = co_await beast::get_lowest_layer(banned_ws).async_connect(ep, asio::as_tuple(asio::use_awaitable));
        require(!c_ec, "TCP connect failed");
        auto [h_ec] = co_await banned_ws.async_handshake(
            host, "/ws?user_id=" + seller_id, asio::as_tuple(asio::use_awaitable));
        require(bool(h_ec), "Banned user WS upgrade must be rejected");

        // Unban user and verify access restored
        const control_plane::AdminUnbanUserRequest unban_req{.user_id = seller_id};
        std::string unban_body;
        (void)glz::write_json(unban_req, unban_body);
        const auto unban_res = co_await send_http_request(
            port, http::verb::post, "/admin/unban-user", unban_body, kAdminKey);
        require(unban_res.result() == http::status::ok, "POST /admin/unban-user failed");

        const auto sales_after = co_await send_http_request(
            port, http::verb::get, "/seller/sales?seller_id=" + seller_id, {});
        require(sales_after.result() == http::status::ok, "Expected 200 after unbanning user");
    }

    // 8. IP & CIDR ban enforcement + DB sync on restart
    {
        // CIDR ban via X-Forwarded-For (203.0.113.0/24)
        const control_plane::AdminBanIpRequest cidr_ban{
            .network = "203.0.113.55/24",
            .reason = "Subnet abuse",
            .duration_seconds = 0,
        };
        std::string cidr_body;
        (void)glz::write_json(cidr_ban, cidr_body);
        const auto cidr_res = co_await send_http_request(
            port, http::verb::post, "/admin/ban-ip", cidr_body, kAdminKey);
        require(cidr_res.result() == http::status::ok, "POST /admin/ban-ip (CIDR) failed");

        const auto blocked_xff = co_await send_http_request(
            port, http::verb::get, "/stores/online", {}, {}, {}, "203.0.113.42");
        require(blocked_xff.result() == http::status::forbidden, "Expected 403 for banned CIDR IP");

        const auto allowed_xff = co_await send_http_request(
            port, http::verb::get, "/stores/online", {}, {}, {}, "203.0.114.42");
        require(allowed_xff.result() == http::status::ok, "Expected 200 for non-banned IP");

        // Test sync_bans_now() loads persisted CIDR from PostgreSQL into fresh BanCache
        server.ban_cache().remove_ip_ban("203.0.113.0/24");
        require(!server.ban_cache().is_ip_banned("203.0.113.42"), "Expected CIDR removed locally");
        require(co_await server.sync_bans_now(), "sync_bans_now() failed");
        require(server.ban_cache().is_ip_banned("203.0.113.42"),
                "Expected sync_bans_now() to reload persisted CIDR from PostgreSQL");

        // Unban CIDR
        const control_plane::AdminUnbanIpRequest cidr_unban{.network = "203.0.113.0/24"};
        std::string cidr_unban_body;
        (void)glz::write_json(cidr_unban, cidr_unban_body);
        require((co_await send_http_request(
                    port, http::verb::post, "/admin/unban-ip", cidr_unban_body, kAdminKey))
                    .result() == http::status::ok,
                "Unban CIDR failed");

        // Ban 127.0.0.1 -> disconnects buyer_ws & blocks regular HTTP, while authenticated /admin/unban-ip works
        const control_plane::AdminBanIpRequest lo_ban{
            .network = "127.0.0.1",
            .reason = "Localhost test ban",
            .duration_seconds = 0,
        };
        std::string lo_body;
        (void)glz::write_json(lo_ban, lo_body);
        const auto lo_res = co_await send_http_request(
            port, http::verb::post, "/admin/ban-ip", lo_body, kAdminKey);
        require(lo_res.result() == http::status::ok, "Ban 127.0.0.1 failed");
        control_plane::AdminBanResponse lo_parsed{};
        require(!glz::read_json(lo_parsed, lo_res.body()), "Parse lo_ban failed");
        require(lo_parsed.disconnected_sessions >= 1U, "Expected buyer_ws disconnected on IP ban");

        const auto blocked_lo = co_await send_http_request(port, http::verb::get, "/stores/online", {});
        require(blocked_lo.result() == http::status::forbidden, "Expected 403 for banned 127.0.0.1");

        const control_plane::AdminUnbanIpRequest lo_unban{.network = "127.0.0.1/32"};
        std::string lo_unban_body;
        (void)glz::write_json(lo_unban, lo_unban_body);
        const auto lo_unban_res = co_await send_http_request(
            port, http::verb::post, "/admin/unban-ip", lo_unban_body, kAdminKey);
        require(lo_unban_res.result() == http::status::ok, "Unban 127.0.0.1 failed");

        const auto ok_after = co_await send_http_request(port, http::verb::get, "/stores/online", {});
        require(ok_after.result() == http::status::ok, "Expected 200 after unbanning 127.0.0.1");
    }

    boost::system::error_code close_ec;
    seller_ws.next_layer().close();
    buyer_ws.next_layer().close();
    (void)close_ec;
}

#ifdef _WIN32
void run_desktop_pass3_checks(
    const control_plane::ServerConfig& srv_cfg,
    std::uint16_t port) {
    const std::filesystem::path temp_root =
        std::filesystem::temp_directory_path() / ("kaarbit_pass3_desktop_" + control_plane::generate_uuid_v4());
    std::filesystem::create_directories(temp_root);

    desktop::DesktopController buyer;
    desktop::DesktopConfig buyer_cfg{};
    buyer_cfg.server_http_url = "http://127.0.0.1:" + std::to_string(port);
    buyer_cfg.user_id = control_plane::generate_uuid_v4();
    buyer_cfg.user_handle = "Pass3DesktopBuyer";
    buyer_cfg.storage_dir = temp_root / "buyer_data";
    buyer_cfg.state_file_path = temp_root / "buyer_state.json";
    buyer_cfg.dev_paddle_secret = srv_cfg.paddle_webhook_secret;

    {
        desktop::ControlPlaneClient reg_client(buyer_cfg.server_http_url);
        std::string reg_err;
        require(reg_client.register_user(buyer_cfg.user_id, buyer_cfg.user_handle, "", reg_err),
                "Register desktop buyer failed: " + reg_err);
    }

    std::string err;
    require(buyer.connect(buyer_cfg, err), "Desktop buyer connect failed: " + err);
    std::this_thread::sleep_for(std::chrono::milliseconds{300});

    // Trigger an admin broadcast while desktop client is connected
    {
        boost::asio::io_context tmp_ioc{1};
        const control_plane::AdminSendMessageRequest msg{
            .target_user_id = buyer_cfg.user_id,
            .title = "Desktop Live Notice",
            .body = "Your account is verified.",
        };
        std::string body;
        (void)glz::write_json(msg, body);
        http::response<http::string_body> res;
        boost::asio::co_spawn(
            tmp_ioc.get_executor(),
            [&]() -> boost::asio::awaitable<void> {
                res = co_await send_http_request(
                    port, http::verb::post, "/admin/message", body, kAdminKey);
            },
            boost::asio::detached);
        tmp_ioc.run();
        require(res.result() == http::status::ok, "Desktop admin message send failed");
    }

    bool saw_notice = false;
    for (int i = 0; i < 30; ++i) {
        const auto notices = buyer.active_admin_notices();
        if (!notices.empty() && notices[0].title == "Desktop Live Notice") {
            saw_notice = true;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds{100});
    }
    require(saw_notice, "DesktopController did not receive live admin_message notice");

    // Submit abuse report via DesktopController
    require(
        buyer.submit_abuse_report(
            control_plane::generate_uuid_v4(),
            {},
            {},
            "Fraud / Scam",
            "Desktop report test",
            err),
        "DesktopController::submit_abuse_report failed: " + err);

    // Pass 7E: Verify network notice deduplication and persistent dismissal across polls & restarts
    {
        auto send_admin_msg = [&](std::string title, std::string body_text) {
            boost::asio::io_context tmp_ioc{1};
            const control_plane::AdminSendMessageRequest msg{
                .target_user_id = buyer_cfg.user_id,
                .title = std::move(title),
                .body = std::move(body_text),
            };
            std::string body;
            (void)glz::write_json(msg, body);
            http::response<http::string_body> res;
            boost::asio::co_spawn(
                tmp_ioc.get_executor(),
                [&]() -> boost::asio::awaitable<void> {
                    res = co_await send_http_request(
                        port, http::verb::post, "/admin/message", body, kAdminKey);
                },
                boost::asio::detached);
            tmp_ioc.run();
            require(res.result() == http::status::ok, "Pass 7E admin message send failed");
        };

        // Send a duplicate of "Desktop Live Notice" (same title + body) and a second distinct notice
        send_admin_msg("Desktop Live Notice", "Your account is verified.");
        send_admin_msg("Maintenance Window", "Scheduled upgrade at 02:00 UTC.");

        require(buyer.refresh_admin_messages_now(err), "refresh_admin_messages_now failed: " + err);

        auto count_title = [](const std::vector<desktop::AdminNoticeEntry>& list, std::string_view title) {
            int cnt = 0;
            for (const auto& item : list) {
                if (item.title == title) {
                    ++cnt;
                }
            }
            return cnt;
        };

        const auto after_poll = buyer.active_admin_notices();
        require(count_title(after_poll, "Desktop Live Notice") == 1,
                "Expected duplicate network notice to be deduplicated to 1 entry");
        require(count_title(after_poll, "Maintenance Window") == 1,
                "Expected distinct Maintenance Window notice to appear once");

        std::string dismissed_id;
        for (const auto& item : after_poll) {
            if (item.title == "Desktop Live Notice") {
                dismissed_id = item.id;
                break;
            }
        }
        require(!dismissed_id.empty(), "Expected non-empty notice ID for Desktop Live Notice");

        buyer.dismiss_admin_notice(dismissed_id);
        {
            const auto after_dismiss = buyer.active_admin_notices();
            require(count_title(after_dismiss, "Desktop Live Notice") == 0,
                    "Dismissed notice must disappear immediately");
            require(count_title(after_dismiss, "Maintenance Window") == 1,
                    "Undismissed notice must remain visible");
        }

        // Repeated poll refreshes must not bring back the dismissed notice
        for (int poll_i = 0; poll_i < 3; ++poll_i) {
            require(buyer.refresh_admin_messages_now(err), "Repeated refresh_admin_messages_now failed: " + err);
            const auto refreshed = buyer.active_admin_notices();
            require(count_title(refreshed, "Desktop Live Notice") == 0,
                    "Dismissed notice reappeared after poll refresh");
            require(count_title(refreshed, "Maintenance Window") == 1,
                    "Maintenance Window notice missing after poll refresh");
        }

        // Verify dismissed_notice_ids persisted to disk
        desktop::PersistedProfileState saved{};
        const bool reloaded = desktop::DesktopController::load_profile_state(
            buyer_cfg.state_file_path, saved, err);
        require(reloaded, "Failed to reload buyer state.json: " + err);
        bool persisted_found = false;
        for (const auto& did : saved.dismissed_notice_ids) {
            if (did == dismissed_id) {
                persisted_found = true;
                break;
            }
        }
        require(persisted_found, "dismissed_notice_ids was not persisted to state.json");

        buyer.disconnect();

        // Simulate app restart with same state.json and verify dismissed notice stays dismissed
        desktop::DesktopController buyer_restarted;
        require(buyer_restarted.connect(buyer_cfg, err), "Desktop buyer restart connect failed: " + err);
        require(buyer_restarted.refresh_admin_messages_now(err),
                "Restarted refresh_admin_messages_now failed: " + err);
        const auto after_restart = buyer_restarted.active_admin_notices();
        require(count_title(after_restart, "Desktop Live Notice") == 0,
                "Dismissed notice reappeared after client restart");
        require(count_title(after_restart, "Maintenance Window") == 1,
                "Maintenance Window notice missing after client restart");
        buyer_restarted.disconnect();
    }

    std::error_code ec;
    std::filesystem::remove_all(temp_root, ec);
}
#endif

} // namespace

int main() {
    DbBanCleanupGuard cleanup_guard;
    try {
        control_plane::ensure_sodium_init();
        const auto kp = control_plane::generate_ed25519_keypair();

        control_plane::ServerConfig cfg{};
        cfg.bind_address = "127.0.0.1";
        cfg.port = 0;
        cfg.pg_conninfo = std::string(kPgConninfo);
        cfg.paddle_webhook_secret = "test_paddle_secret_pass3";
        cfg.default_fx_rate_ngn = "1600.0000";
        cfg.ed25519_public_key = kp.public_key;
        cfg.ed25519_secret_key = kp.secret_key;
        cfg.enable_redis = false;
        cfg.admin_key = std::string(kAdminKey);
        cfg.trust_forwarded_for = true;

        asio::io_context ioc{1};
        control_plane::ControlPlaneServer server{ioc, cfg};
        server.start();
        const std::uint16_t port = server.bound_port();

        std::exception_ptr cp_error;
        asio::co_spawn(
            ioc.get_executor(),
            [&]() -> asio::awaitable<void> {
                try {
                    co_await run_pass3_control_plane_checks(server);
                } catch (...) {
                    cp_error = std::current_exception();
                }
                ioc.stop();
            },
            asio::detached);

        ioc.run();
        if (cp_error) {
            server.stop();
            std::rethrow_exception(cp_error);
        }

#ifdef _WIN32
        ioc.restart();
        std::thread srv_thread([&ioc]() {
            ioc.run();
        });
        try {
            run_desktop_pass3_checks(cfg, port);
        } catch (...) {
            asio::post(ioc, [&]() {
                server.stop();
                ioc.stop();
            });
            if (srv_thread.joinable()) {
                srv_thread.join();
            }
            throw;
        }
        asio::post(ioc, [&]() {
            server.stop();
            ioc.stop();
        });
        if (srv_thread.joinable()) {
            srv_thread.join();
        }
#else
        server.stop();
#endif

        std::cout << "[PASS] Dogfooding Pass 3 Gate (e2e_pass3_moderation)\n"
                  << "  Hard Ban Gate (IP/CIDR + User + live WS kill) = verified\n"
                  << "  Verified Ratings & Reputation Tag transitions  = verified\n"
                  << "  Abuse Reports & Admin Message WS push/persist  = verified\n"
                  << "  GET /admin & /admin/telemetry JSON accuracy    = verified\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "[FAIL] e2e_pass3_moderation: " << ex.what() << '\n';
        return 1;
    }
}
