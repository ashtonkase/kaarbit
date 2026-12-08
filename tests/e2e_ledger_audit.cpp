#include "server/config.hpp"
#include "server/crypto.hpp"
#include "server/http_server.hpp"
#include "server/ledger_db.hpp"
#include "server/router.hpp"

#include <boost/asio/as_tuple.hpp>
#include <boost/asio/awaitable.hpp>
#include <boost/asio/co_spawn.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/address.hpp>
#include <boost/asio/ip/tcp.hpp>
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

#include <chrono>
#include <cstdint>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace test_detail {

struct WsTestFrame {
    std::string type;
    std::string peer_id;
    std::string from_peer_id;
    std::string target_peer_id;
    std::string sdp;
    std::string status;
};

} // namespace test_detail

namespace {

namespace asio = boost::asio;
namespace beast = boost::beast;
namespace http = beast::http;
namespace websocket = beast::websocket;

void require(bool condition, std::string_view message) {
    if (!condition) {
        throw std::runtime_error("ASSERTION FAILED: " + std::string(message));
    }
}

asio::awaitable<http::response<http::string_body>> send_http_request(
    std::uint16_t port,
    http::verb method,
    std::string_view target,
    std::string body,
    std::string_view paddle_signature = {}) {
    auto ex = co_await asio::this_coro::executor;
    beast::tcp_stream stream(ex);
    const asio::ip::tcp::endpoint ep{asio::ip::make_address("127.0.0.1"), port};

    stream.expires_after(std::chrono::seconds{10});
    auto [conn_ec] = co_await stream.async_connect(ep, asio::as_tuple(asio::use_awaitable));
    if (conn_ec) {
        throw std::runtime_error("HTTP client connect failed: " + conn_ec.message());
    }

    http::request<http::string_body> req{method, target, 11};
    req.set(http::field::host, "127.0.0.1");
    req.set(http::field::content_type, "application/json");
    req.keep_alive(false);
    if (!paddle_signature.empty()) {
        req.set("Paddle-Signature", paddle_signature);
    }
    req.body() = std::move(body);
    req.prepare_payload();

    auto [write_ec, bytes_written] = co_await http::async_write(
        stream, req, asio::as_tuple(asio::use_awaitable));
    (void)bytes_written;
    if (write_ec) {
        throw std::runtime_error("HTTP client write failed: " + write_ec.message());
    }

    beast::flat_buffer buffer;
    http::response<http::string_body> res;
    auto [read_ec, bytes_read] = co_await http::async_read(
        stream, buffer, res, asio::as_tuple(asio::use_awaitable));
    (void)bytes_read;
    if (read_ec) {
        throw std::runtime_error("HTTP client read failed: " + read_ec.message());
    }

    boost::system::error_code ec;
    stream.socket().shutdown(asio::ip::tcp::socket::shutdown_both, ec);
    co_return res;
}

using test_detail::WsTestFrame;

asio::awaitable<void> verify_websocket_signaling_on_same_port(std::uint16_t port) {
    auto ex = co_await asio::this_coro::executor;
    const asio::ip::tcp::endpoint ep{asio::ip::make_address("127.0.0.1"), port};
    const std::string host = "127.0.0.1:" + std::to_string(port);

    websocket::stream<beast::tcp_stream> seller_ws(ex);
    websocket::stream<beast::tcp_stream> buyer_ws(ex);

    auto [ec1] = co_await beast::get_lowest_layer(seller_ws).async_connect(
        ep, asio::as_tuple(asio::use_awaitable));
    require(!ec1, "seller WS TCP connect failed");
    auto [hs1] = co_await seller_ws.async_handshake(
        host, "/ws", asio::as_tuple(asio::use_awaitable));
    require(!hs1, "seller WS handshake failed");

    auto [ec2] = co_await beast::get_lowest_layer(buyer_ws).async_connect(
        ep, asio::as_tuple(asio::use_awaitable));
    require(!ec2, "buyer WS TCP connect failed");
    auto [hs2] = co_await buyer_ws.async_handshake(
        host, "/ws", asio::as_tuple(asio::use_awaitable));
    require(!hs2, "buyer WS handshake failed");

    const std::string seller_peer = "seller-" + control_plane::generate_uuid_v4();
    const std::string buyer_peer = "buyer-" + control_plane::generate_uuid_v4();

    const std::string reg_seller =
        R"({"type":"register","peer_id":")" + seller_peer + R"(","role":"seller"})";
    const std::string reg_buyer =
        R"({"type":"register","peer_id":")" + buyer_peer + R"(","role":"buyer"})";

    auto [w1, n1] = co_await seller_ws.async_write(
        asio::buffer(reg_seller), asio::as_tuple(asio::use_awaitable));
    (void)n1;
    require(!w1, "seller register write failed");

    beast::flat_buffer buf1;
    auto [r1, rn1] = co_await seller_ws.async_read(buf1, asio::as_tuple(asio::use_awaitable));
    (void)rn1;
    require(!r1, "seller register ack read failed");

    auto [w2, n2] = co_await buyer_ws.async_write(
        asio::buffer(reg_buyer), asio::as_tuple(asio::use_awaitable));
    (void)n2;
    require(!w2, "buyer register write failed");

    beast::flat_buffer buf2;
    auto [r2, rn2] = co_await buyer_ws.async_read(buf2, asio::as_tuple(asio::use_awaitable));
    (void)rn2;
    require(!r2, "buyer register ack read failed");

    const std::string offer_json =
        R"({"type":"sdp_offer","target_peer_id":")" + seller_peer +
        R"(","sdp":"v=0\r\no=- 1 1 IN IP4 127.0.0.1\r\n"})";
    auto [w3, n3] = co_await buyer_ws.async_write(
        asio::buffer(offer_json), asio::as_tuple(asio::use_awaitable));
    (void)n3;
    require(!w3, "buyer sdp_offer write failed");

    beast::flat_buffer buf3;
    auto [r3, rn3] = co_await seller_ws.async_read(buf3, asio::as_tuple(asio::use_awaitable));
    (void)rn3;
    require(!r3, "seller sdp_offer relay read failed");

    WsTestFrame relayed{};
    const std::string relayed_raw = beast::buffers_to_string(buf3.data());
    const auto parse_err = glz::read<glz::opts{.error_on_unknown_keys = false}>(relayed, relayed_raw);
    require(!parse_err, "failed to parse relayed sdp_offer JSON");
    require(relayed.type == "sdp_offer", "relayed WS message type must be sdp_offer");
    require(relayed.from_peer_id == buyer_peer, "relayed from_peer_id mismatch");
    require(relayed.target_peer_id == seller_peer, "relayed target_peer_id mismatch");
    require(!relayed.sdp.empty(), "relayed SDP payload must not be empty");

    (void)co_await seller_ws.async_close(
        websocket::close_code::normal, asio::as_tuple(asio::use_awaitable));
    (void)co_await buyer_ws.async_close(
        websocket::close_code::normal, asio::as_tuple(asio::use_awaitable));
}

asio::awaitable<void> run_acceptance_gate(control_plane::ControlPlaneServer& server) {
    const std::uint16_t port = server.bound_port();
    const auto& cfg = server.config();
    auto& db = server.ledger_db();

    // Baseline system accounts before this test run (ledger_lines is append-only).
    const auto rev_before = co_await db.get_account_balance("SYS_REV_FEE");
    require(rev_before.ok, "Failed to query baseline SYS_REV_FEE: " + rev_before.error_message);
    const auto cash_before = co_await db.get_account_balance("SYS_PADDLE_CASH");
    require(cash_before.ok, "Failed to query baseline SYS_PADDLE_CASH: " + cash_before.error_message);

    const std::string buyer_id = control_plane::generate_uuid_v4();
    const std::string seller_id = control_plane::generate_uuid_v4();
    const std::string relay_id = control_plane::generate_uuid_v4();
    const std::string other_relay_id = control_plane::generate_uuid_v4();
    const std::string pack_id = control_plane::generate_uuid_v4();
    const std::string paddle_event_id = "evt_" + control_plane::generate_uuid_v4();

    require((co_await db.register_user(buyer_id, "Audit Buyer", "")).status == control_plane::LedgerStatus::Ok, "Failed to register buyer");
    require((co_await db.register_user(seller_id, "Audit Seller", "")).status == control_plane::LedgerStatus::Ok, "Failed to register seller");
    require((co_await db.register_user(relay_id, "Audit Relay", "")).status == control_plane::LedgerStatus::Ok, "Failed to register relay");
    require((co_await db.register_user(other_relay_id, "Audit Other Relay", "")).status == control_plane::LedgerStatus::Ok, "Failed to register other relay");

    // 1. Verify invalid Paddle HMAC-SHA256 signature is rejected (HTTP 401).
    const control_plane::PaddleWebhookRequest topup_req{
        .event_id = paddle_event_id,
        .event_type = "transaction.completed",
        .buyer_id = buyer_id,
        .amount_cents = 2000,
        .fx_rate_ngn = "1600.0000",
    };
    std::string topup_body;
    (void)glz::write_json(topup_req, topup_body);

    {
        const auto bad_res = co_await send_http_request(
            port,
            http::verb::post,
            "/webhook/paddle",
            topup_body,
            "ts=1700000000;h1=0000000000000000000000000000000000000000000000000000000000000000");
        require(bad_res.result() == http::status::unauthorized,
                "Expected 401 Unauthorized for invalid Paddle signature");
    }

    // 2. Simulated Paddle top-up: $20.00 (2000 cents) with valid HMAC-SHA256 signature.
    const std::string valid_sig = control_plane::compute_paddle_signature_header(
        cfg.paddle_webhook_secret, "1700000000", topup_body);
    {
        const auto res = co_await send_http_request(
            port, http::verb::post, "/webhook/paddle", topup_body, valid_sig);
        require(res.result() == http::status::ok,
                "Expected 200 OK for valid Paddle top-up, got: " + res.body());

        control_plane::PaddleWebhookResponse parsed{};
        const auto err = glz::read_json(parsed, res.body());
        require(!err, "Failed to parse Paddle webhook response JSON");
        require(parsed.balance_cents == 2000, "Buyer wallet after $20 top-up must be 2000 cents");
        require(!parsed.idempotent_replay, "First Paddle webhook must not be idempotent replay");
    }

    // 2b. Verify Paddle webhook idempotency (replaying same event_id does not double-credit).
    {
        const auto replay_res = co_await send_http_request(
            port, http::verb::post, "/webhook/paddle", topup_body, valid_sig);
        require(replay_res.result() == http::status::ok,
                "Expected 200 OK for idempotent Paddle replay");

        control_plane::PaddleWebhookResponse parsed{};
        const auto err = glz::read_json(parsed, replay_res.body());
        require(!err, "Failed to parse Paddle replay response JSON");
        require(parsed.idempotent_replay, "Replayed Paddle webhook must set idempotent_replay=true");
        require(parsed.balance_cents == 2000, "Idempotent replay must keep balance at 2000 cents");
    }

    // 3. Pack purchase: $10.00 (1000 cents) -> Seller 85% (850), Platform 15% (150).
    control_plane::SignedReceiptToken receipt_token{};
    {
        const control_plane::BuyRequest buy_req{
            .buyer_id = buyer_id,
            .seller_id = seller_id,
            .pack_id = pack_id,
            .amount_cents = 1000,
            .fx_rate_ngn = "1600.0000",
        };
        std::string buy_body;
        (void)glz::write_json(buy_req, buy_body);

        const auto res = co_await send_http_request(
            port, http::verb::post, "/buy", buy_body);
        require(res.result() == http::status::ok,
                "Expected 200 OK for /buy, got: " + res.body());

        control_plane::BuyResponse parsed{};
        const auto err = glz::read_json(parsed, res.body());
        require(!err, "Failed to parse /buy response JSON");
        require(parsed.buyer_balance_cents == 1000, "Buyer balance after $10 purchase must be 1000");
        require(parsed.seller_payable_cents == 850, "Seller payable must be 850 cents (85%)");
        require(parsed.platform_fee_cents == 150, "Platform fee must be 150 cents (15%)");
        require(parsed.receipt_token.amount_cents == 1000, "ReceiptToken amount mismatch");
        require(parsed.receipt_token.buyer_id == buyer_id, "ReceiptToken buyer_id mismatch");
        require(parsed.receipt_token.seller_id == seller_id, "ReceiptToken seller_id mismatch");
        require(parsed.receipt_token.pack_id == pack_id, "ReceiptToken pack_id mismatch");

        receipt_token = std::move(parsed.receipt_token);
    }

    // 4. Offline Ed25519 ReceiptToken signature verification (valid + tamper rejection).
    require(
        control_plane::verify_signed_receipt_token(receipt_token, cfg.ed25519_public_key),
        "Offline Ed25519 ReceiptToken signature verification failed");
    {
        control_plane::SignedReceiptToken tampered = receipt_token;
        tampered.amount_cents += 1;
        require(
            !control_plane::verify_signed_receipt_token(tampered, cfg.ed25519_public_key),
            "Tampered ReceiptToken must fail offline Ed25519 verification");
    }

    // 5. Opt-In Relay claim: 3% of 1000 cents = 30 cents from SYS_REV_FEE to Relay wallet.
    {
        const control_plane::RelayClaimRequest claim_req{
            .receipt_id = receipt_token.receipt_id,
            .relay_user_id = relay_id,
            .fx_rate_ngn = "1600.0000",
        };
        std::string claim_body;
        (void)glz::write_json(claim_req, claim_body);

        const auto res = co_await send_http_request(
            port, http::verb::post, "/relay/claim", claim_body);
        require(res.result() == http::status::ok,
                "Expected 200 OK for /relay/claim, got: " + res.body());

        control_plane::RelayClaimResponse parsed{};
        const auto err = glz::read_json(parsed, res.body());
        require(!err, "Failed to parse /relay/claim response JSON");
        require(parsed.reward_cents == 30, "Relay reward must be 30 cents (3% of 1000)");
        require(parsed.relay_balance_cents == 30, "Relay wallet balance must be 30 cents");
        require(!parsed.idempotent_replay, "First relay claim must not be replay");

        // Idempotent replay for same relay user.
        const auto replay_res = co_await send_http_request(
            port, http::verb::post, "/relay/claim", claim_body);
        require(replay_res.result() == http::status::ok,
                "Expected 200 OK for idempotent relay claim replay");
        control_plane::RelayClaimResponse replay_parsed{};
        require(!glz::read_json(replay_parsed, replay_res.body()),
                "Failed to parse relay replay JSON");
        require(replay_parsed.idempotent_replay, "Relay replay must set idempotent_replay=true");
        require(replay_parsed.relay_balance_cents == 30, "Relay replay must not double-credit");
    }

    // 5b. Different relay user attempting to claim same receipt must fail with 409 Conflict.
    {
        const control_plane::RelayClaimRequest conflict_req{
            .receipt_id = receipt_token.receipt_id,
            .relay_user_id = other_relay_id,
            .fx_rate_ngn = "1600.0000",
        };
        std::string conflict_body;
        (void)glz::write_json(conflict_req, conflict_body);
        const auto conflict_res = co_await send_http_request(
            port, http::verb::post, "/relay/claim", conflict_body);
        require(conflict_res.result() == http::status::conflict,
                "Second distinct relay user claim must return 409 Conflict");
    }

    // 6. Verify WebSocket upgrade and SDP/ICE signaling relay on the unified port.
    co_await verify_websocket_signaling_on_same_port(port);

    // 7. Direct PostgreSQL double-entry ledger audit.
    const auto audit = co_await db.audit_global_ledger();
    require(audit.ok, "Global ledger audit query failed: " + audit.error_message);
    require(audit.global_sum_cents == 0,
            "Global SUM(amount_cents) across ledger_lines must be 0");
    require(audit.unbalanced_journal_count == 0,
            "Every journal_entry_id must satisfy SUM(amount_cents) == 0");

    const auto buyer_bal = co_await db.get_account_balance("USER_WALLET_" + buyer_id);
    const auto seller_bal = co_await db.get_account_balance("CREATOR_PAYABLE_" + seller_id);
    const auto relay_bal = co_await db.get_account_balance("USER_WALLET_" + relay_id);
    const auto rev_after = co_await db.get_account_balance("SYS_REV_FEE");
    const auto cash_after = co_await db.get_account_balance("SYS_PADDLE_CASH");

    require(buyer_bal.ok && seller_bal.ok && relay_bal.ok && rev_after.ok && cash_after.ok,
            "Failed to query post-test account balances");

    const std::int64_t platform_net_delta =
        rev_after.credit_balance_cents - rev_before.credit_balance_cents;
    const std::int64_t paddle_cash_delta =
        cash_after.debit_balance_cents - cash_before.debit_balance_cents;

    require(buyer_bal.credit_balance_cents == 1000,
            "Buyer balance must be 1000 cents, got " + std::to_string(buyer_bal.credit_balance_cents));
    require(seller_bal.credit_balance_cents == 850,
            "Seller payable must be 850 cents, got " + std::to_string(seller_bal.credit_balance_cents));
    require(relay_bal.credit_balance_cents == 30,
            "Relay balance must be 30 cents, got " + std::to_string(relay_bal.credit_balance_cents));
    require(platform_net_delta == 120,
            "Platform net revenue delta must be 120 cents, got " + std::to_string(platform_net_delta));
    require(paddle_cash_delta == 2000,
            "Paddle cash delta must be 2000 cents, got " + std::to_string(paddle_cash_delta));

    std::cout << "[PASS] Phase 1 Acceptance Gate (e2e_ledger_audit)\n"
              << "  SUM(ledger_lines.amount_cents) = " << audit.global_sum_cents << "\n"
              << "  Unbalanced journal entries     = " << audit.unbalanced_journal_count << "\n"
              << "  Buyer wallet balance           = " << buyer_bal.credit_balance_cents << " cents\n"
              << "  Seller payable balance         = " << seller_bal.credit_balance_cents << " cents\n"
              << "  Relay wallet balance           = " << relay_bal.credit_balance_cents << " cents\n"
              << "  Platform net revenue (delta)   = " << platform_net_delta << " cents\n"
              << "  Paddle cash inflow (delta)     = " << paddle_cash_delta << " cents\n"
              << "  Ed25519 ReceiptToken verified  = true (offline)\n"
              << "  Unified HTTP + WS SDP relay    = true\n";
}

} // namespace

int main() {
    try {
        control_plane::ensure_sodium_init();
        const auto kp = control_plane::generate_ed25519_keypair();

        control_plane::ServerConfig cfg{};
        cfg.bind_address = "127.0.0.1";
        cfg.port = 0; // Ephemeral localhost port for isolated E2E test.
        cfg.pg_conninfo = "host=127.0.0.1 port=5432 dbname=kaarbit user=postgres";
        cfg.paddle_webhook_secret = "test_paddle_secret_phase1_audit";
        cfg.default_fx_rate_ngn = "1600.0000";
        cfg.ed25519_public_key = kp.public_key;
        cfg.ed25519_secret_key = kp.secret_key;
        cfg.enable_redis = false;

        boost::asio::io_context ioc{1};
        control_plane::ControlPlaneServer server{ioc, cfg};
        server.start();

        std::exception_ptr test_error;
        asio::co_spawn(
            ioc.get_executor(),
            [&]() -> asio::awaitable<void> {
                try {
                    co_await run_acceptance_gate(server);
                } catch (...) {
                    test_error = std::current_exception();
                }
                server.stop();
                ioc.stop();
            },
            asio::detached);

        ioc.run();

        if (test_error) {
            std::rethrow_exception(test_error);
        }
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "[FAIL] e2e_ledger_audit: " << ex.what() << '\n';
        return 1;
    }
}
