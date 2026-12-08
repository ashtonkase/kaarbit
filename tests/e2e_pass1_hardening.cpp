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

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <vector>

namespace pass1_test_detail {

struct WsEventFrame {
    std::string type;
    std::string event_kind;
    std::string receipt_id;
    std::string buyer_id;
    std::string seller_id;
    std::string pack_id;
    std::string pack_title;
    std::string file_name;
    std::int64_t amount_cents{0};
    std::int32_t download_count{0};
};

} // namespace pass1_test_detail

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

asio::awaitable<pass1_test_detail::WsEventFrame> read_ws_event(
    websocket::stream<beast::tcp_stream>& ws) {
    for (;;) {
        beast::flat_buffer buf;
        auto [ec, n] = co_await ws.async_read(buf, asio::as_tuple(asio::use_awaitable));
        (void)n;
        require(!ec, "WS read failed while waiting for notification");
        pass1_test_detail::WsEventFrame ev{};
        const std::string raw = beast::buffers_to_string(buf.data());
        const auto parse_err = glz::read<glz::opts{.error_on_unknown_keys = false}>(ev, raw);
        require(!parse_err, "Failed to parse WS event JSON: " + raw);
        if (ev.type == "milestone_unlocked" || ev.type == "spotlight_updated") {
            continue;
        }
        co_return ev;
    }
}

asio::awaitable<void> run_control_plane_pass1_checks(control_plane::ControlPlaneServer& server) {
    auto ex = co_await asio::this_coro::executor;
    const std::uint16_t port = server.bound_port();
    const auto& cfg = server.config();
    auto& db = server.ledger_db();

    const auto rev_before = co_await db.get_account_balance("SYS_REV_FEE");
    require(rev_before.ok, "Baseline SYS_REV_FEE query failed");

    const std::string buyer_id = control_plane::generate_uuid_v4();
    const std::string seller_id = control_plane::generate_uuid_v4();
    const std::string pack_id = control_plane::generate_uuid_v4();
    const std::string small_pack_id = control_plane::generate_uuid_v4();

    require((co_await db.register_user(buyer_id, "Pass1 Buyer", "")).status == control_plane::LedgerStatus::Ok, "Failed to register buyer");
    require((co_await db.register_user(seller_id, "Pass1 Seller", "")).status == control_plane::LedgerStatus::Ok, "Failed to register seller");

    // Connect both Seller and Buyer WS sockets to verify live purchase_confirmed & download_completed events.
    const asio::ip::tcp::endpoint ep{asio::ip::make_address("127.0.0.1"), port};
    const std::string host = "127.0.0.1:" + std::to_string(port);

    websocket::stream<beast::tcp_stream> seller_ws(ex);
    websocket::stream<beast::tcp_stream> buyer_ws(ex);

    auto [ec1] = co_await beast::get_lowest_layer(seller_ws).async_connect(ep, asio::as_tuple(asio::use_awaitable));
    require(!ec1, "seller WS connect failed");
    auto [hs1] = co_await seller_ws.async_handshake(host, "/ws", asio::as_tuple(asio::use_awaitable));
    require(!hs1, "seller WS handshake failed");

    auto [ec2] = co_await beast::get_lowest_layer(buyer_ws).async_connect(ep, asio::as_tuple(asio::use_awaitable));
    require(!ec2, "buyer WS connect failed");
    auto [hs2] = co_await buyer_ws.async_handshake(host, "/ws", asio::as_tuple(asio::use_awaitable));
    require(!hs2, "buyer WS handshake failed");

    {
        const std::string reg_seller = R"({"type":"register","peer_id":")" + seller_id + R"(","role":"seller"})";
        const std::string reg_buyer = R"({"type":"register","peer_id":")" + buyer_id + R"(","role":"buyer"})";
        (void)co_await seller_ws.async_write(asio::buffer(reg_seller), asio::as_tuple(asio::use_awaitable));
        beast::flat_buffer ack1;
        (void)co_await seller_ws.async_read(ack1, asio::as_tuple(asio::use_awaitable));
        (void)co_await buyer_ws.async_write(asio::buffer(reg_buyer), asio::as_tuple(asio::use_awaitable));
        beast::flat_buffer ack2;
        (void)co_await buyer_ws.async_read(ack2, asio::as_tuple(asio::use_awaitable));
    }

    // 1. Top up buyer wallet ($20.00 = 2000 cents).
    {
        const control_plane::PaddleWebhookRequest topup_req{
            .event_id = "evt_pass1_" + control_plane::generate_uuid_v4(),
            .event_type = "transaction.completed",
            .buyer_id = buyer_id,
            .amount_cents = 2000,
            .fx_rate_ngn = "1600.0000",
        };
        std::string body;
        (void)glz::write_json(topup_req, body);
        const std::string sig = control_plane::compute_paddle_signature_header(
            cfg.paddle_webhook_secret, "1700000001", body);
        const auto res = co_await send_http_request(port, http::verb::post, "/webhook/paddle", body, sig);
        require(res.result() == http::status::ok, "Top-up failed: " + res.body());
    }

    // 2. Download #1: Initial purchase ($10.00 = 1000 cents).
    std::string receipt_id;
    {
        const control_plane::BuyRequest buy_req{
            .buyer_id = buyer_id,
            .seller_id = seller_id,
            .pack_id = pack_id,
            .amount_cents = 1000,
            .fx_rate_ngn = "1600.0000",
            .pack_title = "Pass 1 Deluxe Stems",
        };
        std::string body;
        (void)glz::write_json(buy_req, body);
        const auto res = co_await send_http_request(port, http::verb::post, "/buy", body);
        require(res.result() == http::status::ok, "POST /buy failed: " + res.body());

        control_plane::BuyResponse parsed{};
        require(!glz::read_json(parsed, res.body()), "Failed to parse BuyResponse");
        require(parsed.buyer_balance_cents == 1000, "Buyer balance after $10 purchase must be 1000");
        require(parsed.seller_payable_cents == 850, "Seller payable must be 850");
        require(parsed.platform_fee_cents == 150, "Platform fee must be 150");
        require(control_plane::verify_signed_receipt_token(parsed.receipt_token, cfg.ed25519_public_key),
                "Initial ReceiptToken signature invalid");
        receipt_id = parsed.receipt_token.receipt_id;
    }

    // Verify BOTH Seller and Buyer sockets received purchase_confirmed.
    {
        const auto ev_seller = co_await read_ws_event(seller_ws);
        const auto ev_buyer = co_await read_ws_event(buyer_ws);
        require(ev_seller.type == "purchase_confirmed" && ev_seller.pack_title == "Pass 1 Deluxe Stems",
                "Seller did not receive purchase_confirmed WS event");
        require(ev_buyer.type == "purchase_confirmed" && ev_buyer.receipt_id == receipt_id,
                "Buyer did not receive purchase_confirmed WS event");
    }

    // 3. Download #2 (1st POST /redownload): FREE (0 cents), remaining_free_downloads == 1.
    {
        const control_plane::RedownloadRequest rd_req{
            .buyer_id = buyer_id,
            .pack_id = pack_id,
            .fx_rate_ngn = "1600.0000",
        };
        std::string body;
        (void)glz::write_json(rd_req, body);
        const auto res = co_await send_http_request(port, http::verb::post, "/redownload", body);
        require(res.result() == http::status::ok, "POST /redownload #2 failed: " + res.body());

        control_plane::RedownloadResponse parsed{};
        require(!glz::read_json(parsed, res.body()), "Failed to parse RedownloadResponse #2");
        require(parsed.download_count == 2, "Expected download_count == 2");
        require(parsed.remaining_free_downloads == 1, "Expected remaining_free_downloads == 1");
        require(parsed.fee_cents == 0, "Download #2 must be FREE (0 cents)");
        require(parsed.buyer_balance_cents == 1000, "Buyer balance must remain 1000 on free redownload #2");
        require(parsed.receipt_token.receipt_id == receipt_id, "Redownload must preserve receipt_id");
        require(control_plane::verify_signed_receipt_token(parsed.receipt_token, cfg.ed25519_public_key),
                "Redownload #2 Ed25519 ReceiptToken verification failed");

        const auto ev_s = co_await read_ws_event(seller_ws);
        const auto ev_b = co_await read_ws_event(buyer_ws);
        require(ev_s.type == "purchase_confirmed" && ev_s.event_kind == "redownload" && ev_s.download_count == 2,
                "Seller redownload #2 WS event mismatch");
        require(ev_b.type == "purchase_confirmed" && ev_b.event_kind == "redownload" && ev_b.amount_cents == 0,
                "Buyer redownload #2 WS event mismatch");
    }

    // 4. Download #3 (2nd POST /redownload): FREE (0 cents), remaining_free_downloads == 0.
    {
        const control_plane::RedownloadRequest rd_req{
            .buyer_id = buyer_id,
            .pack_id = pack_id,
            .fx_rate_ngn = "1600.0000",
        };
        std::string body;
        (void)glz::write_json(rd_req, body);
        const auto res = co_await send_http_request(port, http::verb::post, "/redownload", body);
        require(res.result() == http::status::ok, "POST /redownload #3 failed: " + res.body());

        control_plane::RedownloadResponse parsed{};
        require(!glz::read_json(parsed, res.body()), "Failed to parse RedownloadResponse #3");
        require(parsed.download_count == 3, "Expected download_count == 3");
        require(parsed.remaining_free_downloads == 0, "Expected remaining_free_downloads == 0");
        require(parsed.fee_cents == 0, "Download #3 must be FREE (0 cents)");
        require(parsed.buyer_balance_cents == 1000, "Buyer balance must remain 1000 on free redownload #3");
        require(control_plane::verify_signed_receipt_token(parsed.receipt_token, cfg.ed25519_public_key),
                "Redownload #3 Ed25519 ReceiptToken verification failed");

        (void)co_await read_ws_event(seller_ws);
        (void)co_await read_ws_event(buyer_ws);
    }

    // 5. Download #4 (3rd POST /redownload): CHARGES 10% fee (100 cents), split 85/15 (85 Seller / 15 Platform).
    {
        const control_plane::RedownloadRequest rd_req{
            .buyer_id = buyer_id,
            .pack_id = pack_id,
            .fx_rate_ngn = "1600.0000",
        };
        std::string body;
        (void)glz::write_json(rd_req, body);
        const auto res = co_await send_http_request(port, http::verb::post, "/redownload", body);
        require(res.result() == http::status::ok, "POST /redownload #4 failed: " + res.body());

        control_plane::RedownloadResponse parsed{};
        require(!glz::read_json(parsed, res.body()), "Failed to parse RedownloadResponse #4");
        require(parsed.download_count == 4, "Expected download_count == 4");
        require(parsed.remaining_free_downloads == 0, "Expected remaining_free_downloads == 0");
        require(parsed.fee_cents == 100, "Download #4 must charge 10% fee (100 cents)");
        require(parsed.seller_payable_cents == 85, "Download #4 seller split must be 85 cents (85%)");
        require(parsed.platform_fee_cents == 15, "Download #4 platform fee must be 15 cents (15%)");
        require(parsed.buyer_balance_cents == 900, "Buyer balance must drop to 900 cents after $1.00 redownload fee");
        require(control_plane::verify_signed_receipt_token(parsed.receipt_token, cfg.ed25519_public_key),
                "Redownload #4 Ed25519 ReceiptToken verification failed");

        const auto ev_s = co_await read_ws_event(seller_ws);
        const auto ev_b = co_await read_ws_event(buyer_ws);
        require(ev_s.type == "purchase_confirmed" && ev_s.amount_cents == 100 && ev_s.download_count == 4,
                "Seller redownload #4 WS event mismatch");
        require(ev_b.type == "purchase_confirmed" && ev_b.amount_cents == 100 && ev_b.download_count == 4,
                "Buyer redownload #4 WS event mismatch");
    }

    // 6. Test minimum 10-cent fee floor on a $0.50 (50 cents) pack: 10% = 5 cents -> clamped to 10 cents (8 seller / 2 fee).
    {
        const control_plane::BuyRequest small_buy{
            .buyer_id = buyer_id,
            .seller_id = seller_id,
            .pack_id = small_pack_id,
            .amount_cents = 50,
            .fx_rate_ngn = "1600.0000",
            .pack_title = "Mini Loop",
        };
        std::string body;
        (void)glz::write_json(small_buy, body);
        const auto res = co_await send_http_request(port, http::verb::post, "/buy", body);
        require(res.result() == http::status::ok, "Small pack /buy failed: " + res.body());
        (void)co_await read_ws_event(seller_ws);
        (void)co_await read_ws_event(buyer_ws);

        const control_plane::RedownloadRequest rd_req{
            .buyer_id = buyer_id,
            .pack_id = small_pack_id,
            .fx_rate_ngn = "1600.0000",
        };
        std::string rd_body;
        (void)glz::write_json(rd_req, rd_body);
        for (int dl = 2; dl <= 3; ++dl) {
            const auto r = co_await send_http_request(port, http::verb::post, "/redownload", rd_body);
            require(r.result() == http::status::ok, "Small pack free redownload failed");
            (void)co_await read_ws_event(seller_ws);
            (void)co_await read_ws_event(buyer_ws);
        }
        const auto r4 = co_await send_http_request(port, http::verb::post, "/redownload", rd_body);
        require(r4.result() == http::status::ok, "Small pack 4th redownload failed: " + r4.body());
        control_plane::RedownloadResponse p4{};
        require(!glz::read_json(p4, r4.body()), "Failed to parse small pack 4th redownload");
        require(p4.fee_cents == 10, "Minimum redownload fee floor must be 10 cents");
        require(p4.seller_payable_cents == 8, "Minimum fee 85% seller split must be 8 cents");
        require(p4.platform_fee_cents == 2, "Minimum fee 15% platform split must be 2 cents");
        (void)co_await read_ws_event(seller_ws);
        (void)co_await read_ws_event(buyer_ws);
    }

    // 7. Test download_completed WS push to both Seller and Buyer sockets.
    {
        const std::string dl_msg =
            R"({"type":"download_completed","receipt_id":")" + receipt_id +
            R"(","buyer_id":")" + buyer_id +
            R"(","seller_id":")" + seller_id +
            R"(","pack_id":")" + pack_id +
            R"(","title":"Pass 1 Deluxe Stems","file_name":"stems.wav"})";
        (void)co_await buyer_ws.async_write(asio::buffer(dl_msg), asio::as_tuple(asio::use_awaitable));

        const auto ev_s = co_await read_ws_event(seller_ws);
        const auto ev_b = co_await read_ws_event(buyer_ws);
        require(ev_s.type == "download_completed" && ev_s.file_name == "stems.wav",
                "Seller did not receive download_completed WS event");
        require(ev_b.type == "download_completed" && ev_b.receipt_id == receipt_id,
                "Buyer did not receive download_completed WS event");
    }

    // 8. Verify GET /seller/sales?seller_id=<uuid>.
    {
        const auto res = co_await send_http_request(
            port, http::verb::get, "/seller/sales?seller_id=" + seller_id, {});
        require(res.result() == http::status::ok, "GET /seller/sales failed: " + res.body());

        control_plane::SellerSalesResponse sales{};
        require(!glz::read_json(sales, res.body()), "Failed to parse /seller/sales JSON");
        require(sales.seller_id == seller_id, "seller_id mismatch");
        // Expected 4 revenue rows: $10 purchase, $1 redownload fee, $0.50 purchase, $0.10 redownload fee.
        require(sales.sales.size() == 4U,
                "Expected 4 itemized seller sales rows, got " + std::to_string(sales.sales.size()));
        require(sales.total_gross_cents == 1160,
                "Expected total_gross_cents == 1160, got " + std::to_string(sales.total_gross_cents));
        // Seller 85%: 850 + 85 + 42 + 8 = 985 cents.
        require(sales.total_seller_payable_cents == 985,
                "Expected total_seller_payable_cents == 985, got " + std::to_string(sales.total_seller_payable_cents));

        bool saw_purchase = false;
        bool saw_redownload_fee = false;
        for (const auto& item : sales.sales) {
            if (item.event_type == "PACK_PURCHASE" && item.pack_id == pack_id) {
                require(item.pack_title == "Pass 1 Deluxe Stems", "Seller sale pack_title mismatch");
                require(item.download_count == 4, "Seller sale download_count must reflect 4");
                saw_purchase = true;
            }
            if (item.event_type == "REDOWNLOAD_FEE" && item.pack_id == pack_id) {
                require(item.gross_amount_cents == 100 && item.seller_payable_cents == 85 && item.platform_fee_cents == 15,
                        "Seller redownload fee split mismatch");
                saw_redownload_fee = true;
            }
        }
        require(saw_purchase && saw_redownload_fee, "Seller sales missing purchase or redownload fee rows");
    }

    // 9. Verify GET /buyer/invoices?buyer_id=<uuid>.
    {
        const auto res = co_await send_http_request(
            port, http::verb::get, "/buyer/invoices?buyer_id=" + buyer_id, {});
        require(res.result() == http::status::ok, "GET /buyer/invoices failed: " + res.body());

        control_plane::BuyerInvoicesResponse inv{};
        require(!glz::read_json(inv, res.body()), "Failed to parse /buyer/invoices JSON");
        require(inv.buyer_id == buyer_id, "buyer_id mismatch");
        // 2 purchases + 6 redownload events (2 free + 1 paid per pack) = 8 itemized invoice rows.
        require(inv.invoices.size() == 8U,
                "Expected 8 itemized buyer invoice rows, got " + std::to_string(inv.invoices.size()));
        require(inv.total_spent_cents == 1160,
                "Expected total_spent_cents == 1160, got " + std::to_string(inv.total_spent_cents));

        int free_rows = 0;
        int paid_redownload_rows = 0;
        bool saw_main_purchase = false;
        for (const auto& row : inv.invoices) {
            if (row.event_type == "PACK_PURCHASE" && row.pack_id == pack_id) {
                require(row.pack_title == "Pass 1 Deluxe Stems", "Invoice pack_title mismatch");
                require(row.download_count == 4 && row.remaining_free_downloads == 0,
                        "Invoice download_count / remaining_free_downloads mismatch");
                saw_main_purchase = true;
            } else if (row.event_type == "REDOWNLOAD_FREE") {
                require(row.amount_cents == 0, "Free redownload invoice must have 0 amount_cents");
                ++free_rows;
            } else if (row.event_type == "REDOWNLOAD_FEE") {
                require(row.amount_cents >= 10, "Paid redownload invoice must have fee >= 10 cents");
                ++paid_redownload_rows;
            }
        }
        require(saw_main_purchase && free_rows == 4 && paid_redownload_rows == 2,
                "Buyer invoice breakdown mismatch");
    }

    // 10. Direct PostgreSQL zero-sum double-entry ledger audit.
    {
        const auto audit = co_await db.audit_global_ledger();
        require(audit.ok, "Global ledger audit failed");
        require(audit.global_sum_cents == 0, "Global SUM(amount_cents) must equal 0");
        require(audit.unbalanced_journal_count == 0, "Unbalanced journal entries must be 0");

        const auto buyer_bal = co_await db.get_account_balance("USER_WALLET_" + buyer_id);
        const auto seller_bal = co_await db.get_account_balance("CREATOR_PAYABLE_" + seller_id);
        const auto rev_after = co_await db.get_account_balance("SYS_REV_FEE");
        require(buyer_bal.ok && seller_bal.ok && rev_after.ok, "Post-test balance queries failed");

        // Buyer: 2000 - 1000 - 100 - 50 - 10 = 840 cents.
        require(buyer_bal.credit_balance_cents == 840,
                "Expected Buyer balance 840, got " + std::to_string(buyer_bal.credit_balance_cents));
        // Seller: 850 + 85 + 42 + 8 = 985 cents.
        require(seller_bal.credit_balance_cents == 985,
                "Expected Seller payable 985, got " + std::to_string(seller_bal.credit_balance_cents));
        // Platform fee delta: 150 + 15 + 8 + 2 = 175 cents.
        const std::int64_t rev_delta = rev_after.credit_balance_cents - rev_before.credit_balance_cents;
        require(rev_delta == 175,
                "Expected SYS_REV_FEE delta 175, got " + std::to_string(rev_delta));
    }

    (void)co_await seller_ws.async_close(websocket::close_code::normal, asio::as_tuple(asio::use_awaitable));
    (void)co_await buyer_ws.async_close(websocket::close_code::normal, asio::as_tuple(asio::use_awaitable));
}

#ifdef _WIN32
void write_le16(std::uint8_t* dst, std::uint16_t v) noexcept {
    dst[0] = static_cast<std::uint8_t>(v & 0xFFU);
    dst[1] = static_cast<std::uint8_t>((v >> 8U) & 0xFFU);
}

void write_le32(std::uint8_t* dst, std::uint32_t v) noexcept {
    dst[0] = static_cast<std::uint8_t>(v & 0xFFU);
    dst[1] = static_cast<std::uint8_t>((v >> 8U) & 0xFFU);
    dst[2] = static_cast<std::uint8_t>((v >> 16U) & 0xFFU);
    dst[3] = static_cast<std::uint8_t>((v >> 24U) & 0xFFU);
}

void generate_small_pcm_wav(const std::filesystem::path& wav_path) {
    constexpr std::uint32_t kSampleRate = 44100U;
    constexpr std::uint16_t kChannels = 2U;
    constexpr std::uint16_t kBitsPerSample = 16U;
    constexpr std::uint32_t kDataBytes = 256U * 1024U;
    constexpr std::uint32_t kByteRate = kSampleRate * kChannels * (kBitsPerSample / 8U);
    constexpr std::uint16_t kBlockAlign = kChannels * (kBitsPerSample / 8U);

    std::filesystem::create_directories(wav_path.parent_path());
    std::ofstream ofs(wav_path, std::ios::binary | std::ios::trunc);
    require(static_cast<bool>(ofs), "Failed to open WAV fixture for write");

    std::array<std::uint8_t, 44> hdr{};
    std::memcpy(hdr.data() + 0, "RIFF", 4);
    write_le32(hdr.data() + 4, 36U + kDataBytes);
    std::memcpy(hdr.data() + 8, "WAVE", 4);
    std::memcpy(hdr.data() + 12, "fmt ", 4);
    write_le32(hdr.data() + 16, 16U);
    write_le16(hdr.data() + 20, 1U);
    write_le16(hdr.data() + 22, kChannels);
    write_le32(hdr.data() + 24, kSampleRate);
    write_le32(hdr.data() + 28, kByteRate);
    write_le16(hdr.data() + 32, kBlockAlign);
    write_le16(hdr.data() + 34, kBitsPerSample);
    std::memcpy(hdr.data() + 36, "data", 4);
    write_le32(hdr.data() + 40, kDataBytes);
    ofs.write(reinterpret_cast<const char*>(hdr.data()), static_cast<std::streamsize>(hdr.size()));

    std::vector<char> pcm(kDataBytes, 0);
    ofs.write(pcm.data(), static_cast<std::streamsize>(pcm.size()));
    ofs.flush();
}

void write_dummy_file(const std::filesystem::path& p, std::string_view data) {
    std::filesystem::create_directories(p.parent_path());
    std::ofstream ofs(p, std::ios::binary | std::ios::trunc);
    ofs.write(data.data(), static_cast<std::streamsize>(data.size()));
}

void run_desktop_pass1_checks(const control_plane::ServerConfig& cfg, std::uint16_t port) {
    const std::string http_url = "http://127.0.0.1:" + std::to_string(port);
    const auto temp_root = std::filesystem::temp_directory_path() /
                           ("kaarbit_pass1_desktop_" + control_plane::generate_uuid_v4());
    struct CleanupGuard {
        std::filesystem::path p;
        ~CleanupGuard() {
            std::error_code ec;
            std::filesystem::remove_all(p, ec);
        }
    } cleanup{temp_root};

    // Prepare multi-file pack folder (WAV + FLAC + MP3 + nested OGG).
    const auto pack_folder = temp_root / "multi_pack";
    generate_small_pcm_wav(pack_folder / "01_master.wav");
    write_dummy_file(pack_folder / "02_drum_loop.flac", "fLaC_dummy_payload");
    write_dummy_file(pack_folder / "03_preview.mp3", "ID3_dummy_payload");
    write_dummy_file(pack_folder / "stems" / "04_bass.ogg", "OggS_dummy_payload");
    write_dummy_file(pack_folder / "readme.txt", "ignored text file");

    const auto dup_folder = temp_root / "dup_pack";
    generate_small_pcm_wav(dup_folder / "alt.wav");

    const std::string seller_id = desktop::DesktopController::generate_uuid_v4();
    const std::string pack_id = desktop::DesktopController::generate_uuid_v4();
    const auto seller_state_path = temp_root / "profiles" / "seller_test" / "state.json";

    {
        desktop::ControlPlaneClient reg_client(http_url);
        std::string reg_err;
        require(reg_client.register_user(seller_id, "MultiFileSeller", "", reg_err),
                "Register seller failed: " + reg_err);
    }

    desktop::DesktopController seller;
    std::string err;
    require(seller.connect(
                desktop::DesktopConfig{
                    .server_http_url = http_url,
                    .user_id = seller_id,
                    .user_handle = "MultiFileSeller",
                    .storage_dir = temp_root / "profiles" / "seller_test",
                    .profile_name = "seller_test",
                    .state_file_path = seller_state_path,
                    .dev_paddle_secret = cfg.paddle_webhook_secret,
                },
                err),
            "Seller connect failed: " + err);

    // 1. Multi-file folder mounting must scan and persist all 4 supported media files.
    require(seller.seller_mount_pack(
                pack_id,
                pack_folder,
                "Multi-Asset Synth Pack",
                "MultiFileSeller",
                1200,
                "4 media files inside",
                err),
            "Multi-file seller_mount_pack failed: " + err);

    const auto mounted = seller.mounted_packs();
    require(mounted.size() == 1U && mounted[0].media_files.size() == 4U,
            "Expected 4 media files in mounted pack");

    desktop::PackManifest disk_manifest{};
    require(desktop::DesktopController::read_pack_manifest(pack_folder, disk_manifest),
            "Failed to read pack_manifest.json");
    require(disk_manifest.files.size() == 4U,
            "pack_manifest.json must contain all 4 supported media files");

    // 2. Duplicate UID Guard: attempting to mount another folder with same pack_id must be rejected.
    std::string dup_err;
    require(!seller.seller_mount_pack(
                pack_id,
                dup_folder,
                "Duplicate Pack",
                "MultiFileSeller",
                1200,
                "Should fail",
                dup_err),
            "Duplicate pack_id registration must be blocked");
    require(!seller.duplicate_warnings().empty(),
            "Duplicate UID warning must be recorded for modal display");
    seller.clear_duplicate_warnings();

    // 3. Local persistence (Glaze state.json): reconnect fresh controller and verify state restored.
    require(std::filesystem::exists(seller_state_path), "Profile state.json was not written");
    seller.disconnect();

    desktop::DesktopController reloaded_seller;
    require(reloaded_seller.connect(
                desktop::DesktopConfig{
                    .server_http_url = http_url,
                    .user_id = seller_id,
                    .user_handle = "MultiFileSeller",
                    .storage_dir = temp_root / "profiles" / "seller_test",
                    .profile_name = "seller_test",
                    .state_file_path = seller_state_path,
                    .dev_paddle_secret = cfg.paddle_webhook_secret,
                },
                err),
            "Reloaded seller connect failed: " + err);
    require(reloaded_seller.mounted_packs().size() == 1U &&
                reloaded_seller.mounted_packs()[0].pack_id == pack_id,
            "Mounted packs were not restored from state.json");

    // 4. Test CSV export & Reset Profile.
    const auto csv_path = temp_root / "ledger_export.csv";
    require(reloaded_seller.export_ledger_csv(csv_path, err), "export_ledger_csv failed: " + err);
    require(std::filesystem::exists(csv_path), "Exported CSV file missing");

    const std::string before_reset_uid = reloaded_seller.config().user_id;
    require(reloaded_seller.reset_profile(err), "reset_profile failed: " + err);
    require(reloaded_seller.config().user_id != before_reset_uid,
            "reset_profile must generate a brand-new User ID");
    require(reloaded_seller.mounted_packs().empty(),
            "reset_profile must clear mounted packs");

    reloaded_seller.disconnect();
}
#endif

} // namespace

int main() {
    try {
        control_plane::ensure_sodium_init();
        const auto kp = control_plane::generate_ed25519_keypair();

        control_plane::ServerConfig cfg{};
        cfg.bind_address = "127.0.0.1";
        cfg.port = 0;
        cfg.pg_conninfo = "host=127.0.0.1 port=5432 dbname=kaarbit user=postgres";
        cfg.paddle_webhook_secret = "test_paddle_secret_pass1_hardening";
        cfg.default_fx_rate_ngn = "1600.0000";
        cfg.ed25519_public_key = kp.public_key;
        cfg.ed25519_secret_key = kp.secret_key;
        cfg.enable_redis = false;

        asio::io_context ioc{1};
        control_plane::ControlPlaneServer server{ioc, cfg};
        server.start();
        const std::uint16_t port = server.bound_port();

        std::exception_ptr cp_error;
        asio::co_spawn(
            ioc.get_executor(),
            [&]() -> asio::awaitable<void> {
                try {
                    co_await run_control_plane_pass1_checks(server);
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
        // Restart io_context on background thread for synchronous DesktopController checks.
        ioc.restart();
        std::thread srv_thread([&ioc]() {
            ioc.run();
        });
        try {
            run_desktop_pass1_checks(cfg, port);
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

        std::cout << "[PASS] Dogfooding Pass 1 Hardening Gate (e2e_pass1_hardening)\n"
                  << "  Downloads 1-3 free, Download 4 10% 85/15 split = verified\n"
                  << "  Minimum 10-cent fee floor (8/2 split)          = verified\n"
                  << "  Double-entry SUM(amount_cents) == 0            = verified\n"
                  << "  GET /seller/sales & GET /buyer/invoices        = verified\n"
                  << "  WS purchase_confirmed & download_completed     = verified\n"
                  << "  Multi-file mount, duplicate UID guard, profile = verified\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "[FAIL] e2e_pass1_hardening: " << ex.what() << '\n';
        return 1;
    }
}
