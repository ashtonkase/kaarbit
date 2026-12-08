#include "server/config.hpp"
#include "server/crypto.hpp"
#include "server/http_server.hpp"
#include "server/ledger_db.hpp"
#include "server/router.hpp"

#ifdef _WIN32
#include "desktop/desktop_controller.hpp"
#endif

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
#include <libpq-fe.h>

#include <chrono>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace paystack_test_detail {

struct WsWalletCreditedFrame {
    std::string type;
    std::string buyer_id;
    std::string provider;
    std::string reference;
    std::int64_t credited_cents{0};
    std::int64_t balance_cents{0};
    std::string currency;
    std::int64_t original_amount_minor{0};
};

} // namespace paystack_test_detail

namespace {

namespace asio = boost::asio;
namespace beast = boost::beast;
namespace http = beast::http;
namespace websocket = beast::websocket;

constexpr std::string_view kPgConninfo = "host=127.0.0.1 port=5432 dbname=kaarbit user=postgres";
constexpr std::string_view kPaystackSecret = "sk_test_kaarbit_paystack_secret_0123456789abcdef";
constexpr std::string_view kPaystackPublic = "pk_test_kaarbit_paystack_public_0123456789abcdef";

void require(bool condition, std::string_view message) {
    if (!condition) {
        throw std::runtime_error("ASSERTION FAILED: " + std::string(message));
    }
}

struct PgConnDeleter {
    void operator()(PGconn* conn) const noexcept {
        if (conn != nullptr) {
            PQfinish(conn);
        }
    }
};

struct PgResultDeleter {
    void operator()(PGresult* res) const noexcept {
        if (res != nullptr) {
            PQclear(res);
        }
    }
};

using PgConnPtr = std::unique_ptr<PGconn, PgConnDeleter>;
using PgResultPtr = std::unique_ptr<PGresult, PgResultDeleter>;

asio::awaitable<http::response<http::string_body>> send_http_request(
    std::uint16_t port,
    http::verb method,
    std::string_view target,
    std::string body,
    std::string_view paystack_signature = {}) {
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
    if (!paystack_signature.empty()) {
        req.set("x-paystack-signature", paystack_signature);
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

void verify_journal_in_pg(
    const std::string& journal_entry_id,
    std::string_view expected_fx_rate) {
    PgConnPtr conn(PQconnectdb(std::string(kPgConninfo).c_str()));
    require(conn && PQstatus(conn.get()) == CONNECTION_OK, "Failed to connect to PostgreSQL");

    const char* params[1] = {journal_entry_id.c_str()};
    PgResultPtr je_res(PQexecParams(
        conn.get(),
        "SELECT reference_type, fx_rate_ngn::text FROM journal_entries WHERE id = $1::uuid",
        1,
        nullptr,
        params,
        nullptr,
        nullptr,
        0));
    require(je_res && PQresultStatus(je_res.get()) == PGRES_TUPLES_OK && PQntuples(je_res.get()) == 1,
            "journal_entries row missing for Paystack credit");
    require(std::string_view(PQgetvalue(je_res.get(), 0, 0)) == "WALLET_TOPUP",
            "journal_entries.reference_type must be WALLET_TOPUP");
    require(std::string_view(PQgetvalue(je_res.get(), 0, 1)) == expected_fx_rate,
            std::string("journal_entries.fx_rate_ngn mismatch: got ") + PQgetvalue(je_res.get(), 0, 1));

    PgResultPtr sum_res(PQexecParams(
        conn.get(),
        "SELECT COALESCE(SUM(amount_cents), -1)::text FROM ledger_lines WHERE journal_entry_id = $1::uuid",
        1,
        nullptr,
        params,
        nullptr,
        nullptr,
        0));
    require(sum_res && PQresultStatus(sum_res.get()) == PGRES_TUPLES_OK && PQntuples(sum_res.get()) == 1,
            "Failed to query ledger_lines sum");
    require(std::string_view(PQgetvalue(sum_res.get(), 0, 0)) == "0",
            "Double-entry ledger_lines SUM(amount_cents) must equal 0");
}

asio::awaitable<void> run_paystack_tests(control_plane::ControlPlaneServer& server) {
    const std::uint16_t port = server.bound_port();
    auto& db = server.ledger_db();

    const auto cash_before = co_await db.get_account_balance("SYS_PAYSTACK_CASH");
    require(cash_before.ok, "Failed to query SYS_PAYSTACK_CASH: " + cash_before.error_message);

    const std::string buyer_id = control_plane::generate_uuid_v4();
    const std::string ngn_ref = "psk_ngn_" + control_plane::generate_uuid_v4();
    const std::string usd_ref = "psk_usd_" + control_plane::generate_uuid_v4();

    require((co_await db.register_user(buyer_id, "Paystack Buyer", "")).status == control_plane::LedgerStatus::Ok, "Failed to register buyer");

    const std::string ngn_payload =
        R"({"event":"charge.success","data":{"reference":")" + ngn_ref +
        R"(","amount":1650000,"currency":"NGN","metadata":{"buyer_id":")" + buyer_id + R"("}}})";
    const std::string ngn_sig = control_plane::compute_paystack_signature(kPaystackSecret, ngn_payload);
    require(ngn_sig.size() == 128U, "HMAC-SHA512 hex signature must be 128 chars");

    // 1. Missing, tampered, and body-mismatch signatures must return 401 Unauthorized.
    {
        const auto missing_res = co_await send_http_request(
            port, http::verb::post, "/webhook/paystack", ngn_payload);
        require(missing_res.result() == http::status::unauthorized,
                "Expected 401 when x-paystack-signature is missing");

        std::string tampered_sig = ngn_sig;
        tampered_sig[0] = (tampered_sig[0] == 'a') ? 'b' : 'a';
        const auto tampered_res = co_await send_http_request(
            port, http::verb::post, "/webhook/paystack", ngn_payload, tampered_sig);
        require(tampered_res.result() == http::status::unauthorized,
                "Expected 401 when x-paystack-signature is tampered");

        std::string modified_body = ngn_payload;
        modified_body.replace(modified_body.find("1650000"), 7, "9999999");
        const auto body_mismatch_res = co_await send_http_request(
            port, http::verb::post, "/webhook/paystack", modified_body, ngn_sig);
        require(body_mismatch_res.result() == http::status::unauthorized,
                "Expected 401 when body is modified after signing");
    }

    // 2. Non-charge.success valid Paystack event returns 200 OK no-op.
    {
        const std::string other_payload =
            R"({"event":"transfer.success","data":{"reference":"trf_123","amount":50000,"currency":"NGN","metadata":""}})";
        const std::string other_sig = control_plane::compute_paystack_signature(kPaystackSecret, other_payload);
        const auto other_res = co_await send_http_request(
            port, http::verb::post, "/webhook/paystack", other_payload, other_sig);
        require(other_res.result() == http::status::ok,
                "Expected 200 OK for non-charge.success Paystack event");
        control_plane::PaystackWebhookResponse parsed{};
        require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(parsed, other_res.body()),
                "Failed to parse non-charge.success response");
        require(parsed.status == "ignored", "Non-charge.success event must be ignored");
    }

    // 3. Connect buyer WebSocket so live wallet_credited push can be verified.
    auto ex = co_await asio::this_coro::executor;
    const asio::ip::tcp::endpoint ep{asio::ip::make_address("127.0.0.1"), port};
    const std::string host = "127.0.0.1:" + std::to_string(port);
    websocket::stream<beast::tcp_stream> buyer_ws(ex);
    {
        auto [ec] = co_await beast::get_lowest_layer(buyer_ws).async_connect(
            ep, asio::as_tuple(asio::use_awaitable));
        require(!ec, "buyer WS TCP connect failed");
        auto [hs] = co_await buyer_ws.async_handshake(
            host, "/ws", asio::as_tuple(asio::use_awaitable));
        require(!hs, "buyer WS handshake failed");

        const std::string reg =
            R"({"type":"register","peer_id":")" + buyer_id + R"(","role":"buyer"})";
        auto [w_ec, wn] = co_await buyer_ws.async_write(
            asio::buffer(reg), asio::as_tuple(asio::use_awaitable));
        (void)wn;
        require(!w_ec, "buyer WS register write failed");

        beast::flat_buffer ack_buf;
        auto [r_ec, rn] = co_await buyer_ws.async_read(ack_buf, asio::as_tuple(asio::use_awaitable));
        (void)rn;
        require(!r_ec, "buyer WS register ack failed");
    }

    // 4. Valid NGN charge.success (1,650,000 kobo @ 1650.0000 -> 1000 USD cents = $10.00).
    {
        const auto res = co_await send_http_request(
            port, http::verb::post, "/webhook/paystack", ngn_payload, ngn_sig);
        require(res.result() == http::status::ok,
                "Expected 200 OK for valid NGN Paystack charge.success, got: " + res.body());

        control_plane::PaystackWebhookResponse parsed{};
        require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(parsed, res.body()),
                "Failed to parse NGN Paystack webhook response");
        require(parsed.status == "credited", "Expected status=credited");
        require(parsed.credited_cents == 1000, "1650000 kobo @ 1650.0000 must equal 1000 USD cents");
        require(parsed.balance_cents == 1000, "Balance after first top-up must be 1000 cents");
        require(parsed.fx_rate_ngn == "1650.0000", "Expected fx_rate_ngn=1650.0000");
        require(!parsed.idempotent_replay, "First delivery must not be idempotent replay");

        verify_journal_in_pg(parsed.journal_entry_id, "1650.0000");

        beast::flat_buffer ws_buf;
        auto [r_ec, rn] = co_await buyer_ws.async_read(ws_buf, asio::as_tuple(asio::use_awaitable));
        (void)rn;
        require(!r_ec, "Failed to receive live wallet_credited WS event for NGN top-up");
        paystack_test_detail::WsWalletCreditedFrame ws_ev{};
        const std::string ws_raw = beast::buffers_to_string(ws_buf.data());
        require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(ws_ev, ws_raw),
                "Failed to parse wallet_credited WS event JSON");
        require(ws_ev.type == "wallet_credited", "WS event type must be wallet_credited");
        require(ws_ev.buyer_id == buyer_id, "WS event buyer_id mismatch");
        require(ws_ev.provider == "paystack", "WS event provider mismatch");
        require(ws_ev.reference == ngn_ref, "WS event reference mismatch");
        require(ws_ev.credited_cents == 1000, "WS event credited_cents mismatch");
        require(ws_ev.balance_cents == 1000, "WS event balance_cents mismatch");
        require(ws_ev.currency == "NGN", "WS event currency mismatch");
        require(ws_ev.original_amount_minor == 1650000, "WS event original_amount_minor mismatch");
    }

    // 5. Valid USD charge.success (2500 cents = $25.00 -> total 3500 cents).
    const std::string usd_payload =
        R"({"event":"charge.success","data":{"reference":")" + usd_ref +
        R"(","amount":2500,"currency":"USD","metadata":{"buyer_id":")" + buyer_id + R"("}}})";
    const std::string usd_sig = control_plane::compute_paystack_signature(kPaystackSecret, usd_payload);
    {
        const auto res = co_await send_http_request(
            port, http::verb::post, "/webhook/paystack", usd_payload, usd_sig);
        require(res.result() == http::status::ok,
                "Expected 200 OK for valid USD Paystack charge.success, got: " + res.body());

        control_plane::PaystackWebhookResponse parsed{};
        require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(parsed, res.body()),
                "Failed to parse USD Paystack webhook response");
        require(parsed.credited_cents == 2500, "USD top-up must credit 2500 cents");
        require(parsed.balance_cents == 3500, "Balance after USD top-up must be 3500 cents");
        require(!parsed.idempotent_replay, "First USD delivery must not be idempotent replay");

        verify_journal_in_pg(parsed.journal_entry_id, "1650.0000");

        beast::flat_buffer ws_buf;
        auto [r_ec, rn] = co_await buyer_ws.async_read(ws_buf, asio::as_tuple(asio::use_awaitable));
        (void)rn;
        require(!r_ec, "Failed to receive live wallet_credited WS event for USD top-up");
        paystack_test_detail::WsWalletCreditedFrame ws_ev{};
        require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(
                    ws_ev, beast::buffers_to_string(ws_buf.data())),
                "Failed to parse USD wallet_credited WS event JSON");
        require(ws_ev.type == "wallet_credited" && ws_ev.balance_cents == 3500 && ws_ev.currency == "USD",
                "USD wallet_credited WS payload mismatch");
    }

    // 6. Duplicate data.reference replay must be idempotent (200 OK, no double credit).
    {
        const auto replay_res = co_await send_http_request(
            port, http::verb::post, "/webhook/paystack", ngn_payload, ngn_sig);
        require(replay_res.result() == http::status::ok,
                "Expected 200 OK for duplicate Paystack reference");
        control_plane::PaystackWebhookResponse parsed{};
        require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(parsed, replay_res.body()),
                "Failed to parse Paystack replay response");
        require(parsed.idempotent_replay, "Duplicate Paystack reference must set idempotent_replay=true");
        require(parsed.balance_cents == 3500, "Replay must not double-credit wallet");

        const auto bal_res = co_await send_http_request(
            port, http::verb::get, "/wallet/balance?user_id=" + buyer_id, {});
        require(bal_res.result() == http::status::ok, "GET /wallet/balance failed");
        control_plane::WalletBalanceResponse bal{};
        require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(bal, bal_res.body()),
                "Failed to parse /wallet/balance JSON");
        require(bal.wallet_balance_cents == 3500, "Wallet balance must remain 3500 cents");
    }

    // 7. Hosted checkout page GET /checkout/paystack.
    {
        const auto html_res = co_await send_http_request(
            port,
            http::verb::get,
            "/checkout/paystack?buyer_id=" + buyer_id + "&tier=10&email=test%40example.com",
            {});
        require(html_res.result() == http::status::ok, "GET /checkout/paystack must return 200 OK");
        require(html_res[http::field::content_type].find("text/html") != std::string_view::npos,
                "Checkout response must be text/html");
        require(html_res.body().find("https://js.paystack.co/v1/inline.js") != std::string::npos,
                "Checkout HTML must include Paystack Inline script");
        require(html_res.body().find(kPaystackPublic) != std::string::npos,
                "Checkout HTML must include configured Paystack public key");
        require(html_res.body().find(buyer_id) != std::string::npos,
                "Checkout HTML must include buyer_id metadata");
        require(html_res.body().find("1650000") != std::string::npos,
                "Checkout HTML must convert $10 tier at 1650.0000 to 1650000 kobo");
        require(html_res.body().find("test@example.com") != std::string::npos,
                "Checkout HTML must include decoded email");

        const auto bad_tier = co_await send_http_request(
            port,
            http::verb::get,
            "/checkout/paystack?buyer_id=" + buyer_id + "&tier=99",
            {});
        require(bad_tier.result() == http::status::bad_request,
                "Invalid checkout tier must return 400 Bad Request");
    }

    (void)co_await buyer_ws.async_close(
        websocket::close_code::normal, asio::as_tuple(asio::use_awaitable));

    // 8. Verify SYS_PAYSTACK_CASH delta and global ledger zero-sum audit.
    const auto cash_after = co_await db.get_account_balance("SYS_PAYSTACK_CASH");
    require(cash_after.ok, "Failed to query SYS_PAYSTACK_CASH after top-ups");
    require(cash_after.debit_balance_cents - cash_before.debit_balance_cents == 3500,
            "SYS_PAYSTACK_CASH debit delta must equal +3500 cents");

    const auto audit = co_await db.audit_global_ledger();
    require(audit.ok, "audit_global_ledger failed: " + audit.error_message);
    require(audit.global_sum_cents == 0, "Global ledger sum must be 0");
    require(audit.unbalanced_journal_count == 0, "Unbalanced journal count must be 0");
}

} // namespace

int main() {
    try {
        control_plane::ensure_sodium_init();
        const auto kp = control_plane::generate_ed25519_keypair();

        control_plane::ServerConfig cfg{};
        cfg.bind_address = "127.0.0.1";
        cfg.port = 0;
        cfg.pg_conninfo = std::string(kPgConninfo);
        cfg.enable_redis = false;
        cfg.default_fx_rate_ngn = "1650.0000";
        cfg.paystack_secret_key = std::string(kPaystackSecret);
        cfg.paystack_public_key = std::string(kPaystackPublic);
        cfg.ed25519_public_key = kp.public_key;
        cfg.ed25519_secret_key = kp.secret_key;

        boost::asio::io_context ioc{1};
        control_plane::ControlPlaneServer server{ioc, cfg};
        server.start();

        std::exception_ptr test_error;
        boost::asio::co_spawn(
            ioc,
            [&]() -> boost::asio::awaitable<void> {
                try {
                    co_await run_paystack_tests(server);
                } catch (...) {
                    test_error = std::current_exception();
                }
                if (!test_error) {
                    server.stop();
                    ioc.stop();
                } else {
                    server.stop();
                    ioc.stop();
                }
            },
            boost::asio::detached);

        ioc.run();
        if (test_error) {
            std::rethrow_exception(test_error);
        }

#ifdef _WIN32
        // Verify DesktopController handles live wallet_credited push & persists paystack_email.
        {
            boost::asio::io_context win_ioc{1};
            control_plane::ControlPlaneServer win_server{win_ioc, cfg};
            win_server.start();
            std::thread srv_thread([&]() { win_ioc.run(); });

            const std::filesystem::path tmp_dir =
                std::filesystem::temp_directory_path() / "kaarbit_e2e_paystack_desktop";
            std::error_code ec;
            std::filesystem::remove_all(tmp_dir, ec);

            {
                desktop::DesktopController controller;
                desktop::DesktopConfig dcfg{};
                dcfg.profile_name = "paystack_test";
                dcfg.server_http_url =
                    "http://127.0.0.1:" + std::to_string(win_server.bound_port());
                dcfg.user_id = control_plane::generate_uuid_v4();
                dcfg.storage_dir = tmp_dir;
                dcfg.download_dir = tmp_dir / "downloads";
                dcfg.state_file_path = tmp_dir / "state.json";

                {
                    desktop::ControlPlaneClient reg_client(dcfg.server_http_url);
                    std::string reg_err;
                    require(reg_client.register_user(dcfg.user_id, "PaystackDesktopBuyer", "", reg_err),
                            "Register desktop buyer failed: " + reg_err);
                }

                std::string err;
                require(controller.connect(dcfg, err), "DesktopController::connect failed: " + err);
                require(controller.set_paystack_email("buyer.ng@example.com", err),
                        "set_paystack_email failed: " + err);

                const std::string checkout_url = controller.build_paystack_checkout_url(25);
                require(checkout_url.find("/checkout/paystack?buyer_id=" + dcfg.user_id) != std::string::npos &&
                        checkout_url.find("&tier=25&email=buyer.ng%40example.com") != std::string::npos,
                        "Unexpected desktop checkout URL: " + checkout_url);

                desktop::PersistedProfileState reloaded{};
                require(desktop::DesktopController::load_profile_state(dcfg.state_file_path, reloaded, err),
                        "load_profile_state failed: " + err);
                require(reloaded.paystack_email == "buyer.ng@example.com",
                        "paystack_email was not persisted to state.json");

                // Wait briefly for WebSocket registration before firing webhook.
                std::this_thread::sleep_for(std::chrono::milliseconds(300));

                const std::string desktop_ref = "psk_desk_" + control_plane::generate_uuid_v4();
                const std::string desktop_payload =
                    R"({"event":"charge.success","data":{"reference":")" + desktop_ref +
                    R"(","amount":500,"currency":"USD","metadata":{"buyer_id":")" + dcfg.user_id + R"("}}})";
                const std::string desktop_sig =
                    control_plane::compute_paystack_signature(kPaystackSecret, desktop_payload);

                boost::asio::io_context cli_ioc{1};
                http::response<http::string_body> wh_res;
                boost::asio::co_spawn(
                    cli_ioc,
                    [&]() -> boost::asio::awaitable<void> {
                        wh_res = co_await send_http_request(
                            win_server.bound_port(),
                            http::verb::post,
                            "/webhook/paystack",
                            desktop_payload,
                            desktop_sig);
                    },
                    boost::asio::detached);
                cli_ioc.run();
                require(wh_res.result() == http::status::ok, "Desktop Paystack webhook failed");

                bool saw_balance = false;
                bool saw_toast = false;
                const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
                while (std::chrono::steady_clock::now() < deadline) {
                    if (controller.wallet_balance().wallet_balance_cents == 500) {
                        saw_balance = true;
                    }
                    for (const auto& t : controller.active_toasts()) {
                        if (t.event_type == "wallet_credited") {
                            saw_toast = true;
                        }
                    }
                    if (saw_balance && saw_toast) {
                        break;
                    }
                    std::this_thread::sleep_for(std::chrono::milliseconds(50));
                }
                require(saw_balance, "DesktopController did not refresh wallet balance to 500 cents");
                require(saw_toast, "DesktopController did not emit wallet_credited toast");

                controller.disconnect();
            }

            win_server.stop();
            win_ioc.stop();
            if (srv_thread.joinable()) {
                srv_thread.join();
            }
            std::filesystem::remove_all(tmp_dir, ec);
        }
#endif

        std::cout << "e2e_paystack_webhook: ALL CHECKS PASSED\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "e2e_paystack_webhook FAILED: " << ex.what() << '\n';
        return 1;
    }
}
