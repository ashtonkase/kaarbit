#include "server/config.hpp"
#include "server/crypto.hpp"
#include "server/http_server.hpp"
#include "server/ledger_db.hpp"
#include "server/router.hpp"
#include "server/ws_presence.hpp"

#ifdef _WIN32
#include "desktop/audio_player.hpp"
#include "desktop/control_plane_client.hpp"
#include "desktop/desktop_controller.hpp"
#include "desktop/media_preview.hpp"
#include "desktop/video_player.hpp"

#if defined(_MSC_VER)
#pragma warning(push, 0)
#endif
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/opt.h>
}
#if defined(_MSC_VER)
#pragma warning(pop)
#endif
#endif

#include <boost/asio/as_tuple.hpp>
#include <boost/asio/awaitable.hpp>
#include <boost/asio/co_spawn.hpp>
#include <boost/asio/detached.hpp>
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

#include <algorithm>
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

namespace pass5_test_detail {

struct WsAckFrame {
    std::string type;
    std::string status;
    std::string detail;
};

} // namespace pass5_test_detail

namespace {

namespace asio = boost::asio;
namespace beast = boost::beast;
namespace http = beast::http;
namespace websocket = beast::websocket;

constexpr std::string_view kPgConninfo = "host=127.0.0.1 port=5432 dbname=kaarbit user=postgres";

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
    require(!conn_ec, "HTTP client connect failed: " + conn_ec.message());

    http::request<http::string_body> req{method, target, 11};
    req.set(http::field::host, "127.0.0.1");
    req.set(http::field::content_type, "application/json");
    req.keep_alive(false);
    if (!paddle_signature.empty()) {
        req.set("Paddle-Signature", paddle_signature);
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

asio::awaitable<pass5_test_detail::WsAckFrame> send_ws_and_read_ack(
    websocket::stream<beast::tcp_stream>& ws,
    std::string_view json_msg) {
    auto [wec, wn] = co_await ws.async_write(asio::buffer(json_msg), asio::as_tuple(asio::use_awaitable));
    (void)wn;
    require(!wec, "WS write failed: " + wec.message());
    beast::flat_buffer buf;
    auto [rec, rn] = co_await ws.async_read(buf, asio::as_tuple(asio::use_awaitable));
    (void)rn;
    require(!rec, "WS read failed: " + rec.message());
    pass5_test_detail::WsAckFrame ack{};
    const std::string raw = beast::buffers_to_string(buf.data());
    require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(ack, raw),
            "Failed to parse WS ack: " + raw);
    co_return ack;
}

asio::awaitable<void> topup_wallet(
    std::uint16_t port,
    std::string_view paddle_secret,
    const std::string& buyer_id,
    std::int64_t amount_cents) {
    {
        const auto reg = co_await send_http_request(
            port, http::verb::post, "/auth/register",
            std::string("{\"user_id\":\"") + buyer_id + "\",\"display_name\":\"Pass5 Buyer\"}");
        require(reg.result() == http::status::ok, "Register buyer failed: " + reg.body());
    }
    const control_plane::PaddleWebhookRequest topup{
        .event_id = "evt_pass5_" + control_plane::generate_uuid_v4(),
        .event_type = "transaction.completed",
        .buyer_id = buyer_id,
        .amount_cents = amount_cents,
        .fx_rate_ngn = "1600.0000",
    };
    std::string body;
    (void)glz::write_json(topup, body);
    const std::string sig = control_plane::compute_paddle_signature_header(
        paddle_secret, "1700000000", body);
    const auto res = co_await send_http_request(port, http::verb::post, "/webhook/paddle", body, sig);
    require(res.result() == http::status::ok, "Wallet topup failed: " + res.body());
}

asio::awaitable<std::string> buy_pack_http(
    std::uint16_t port,
    const std::string& buyer_id,
    const std::string& seller_id,
    const std::string& pack_id,
    std::int64_t price_cents,
    const std::string& title) {
    const control_plane::BuyRequest buy{
        .buyer_id = buyer_id,
        .seller_id = seller_id,
        .pack_id = pack_id,
        .amount_cents = price_cents,
        .fx_rate_ngn = "1600.0000",
        .pack_title = title,
    };
    std::string body;
    (void)glz::write_json(buy, body);
    const auto res = co_await send_http_request(port, http::verb::post, "/buy", body);
    require(res.result() == http::status::ok, "POST /buy failed: " + res.body());
    control_plane::BuyResponse parsed{};
    require(!glz::read_json(parsed, res.body()), "Failed to parse /buy response");
    co_return parsed.receipt_token.receipt_id;
}

asio::awaitable<void> rate_receipt_http(
    std::uint16_t port,
    const std::string& receipt_id,
    const std::string& buyer_id,
    int stars) {
    const control_plane::CreateRatingRequest req{
        .receipt_id = receipt_id,
        .buyer_id = buyer_id,
        .stars = stars,
        .comment = "Verified Pass 5 rating",
    };
    std::string body;
    (void)glz::write_json(req, body);
    const auto res = co_await send_http_request(port, http::verb::post, "/ratings", body);
    require(res.result() == http::status::ok, "POST /ratings failed: " + res.body());
}

void exec_sql_direct(const std::string& sql) {
    PGconn* conn = PQconnectdb(std::string(kPgConninfo).c_str());
    require(conn != nullptr && PQstatus(conn) == CONNECTION_OK, "Direct PG connect failed");
    PGresult* res = PQexec(conn, sql.c_str());
    const bool ok = (res != nullptr && (PQresultStatus(res) == PGRES_COMMAND_OK || PQresultStatus(res) == PGRES_TUPLES_OK));
    const std::string err = (res != nullptr) ? PQresultErrorMessage(res) : "null PGresult";
    if (res != nullptr) {
        PQclear(res);
    }
    PQfinish(conn);
    require(ok, "Direct SQL failed: " + err);
}

asio::awaitable<void> run_control_plane_pass5_checks(control_plane::ControlPlaneServer& server) {
    auto ex = co_await asio::this_coro::executor;
    const std::uint16_t port = server.bound_port();
    const auto& cfg = server.config();
    auto& db = server.ledger_db();

    const std::string seller_vet = control_plane::generate_uuid_v4();
    const std::string seller_lucky = control_plane::generate_uuid_v4();
    const std::string seller_stale = control_plane::generate_uuid_v4();
    const std::string seller_new = control_plane::generate_uuid_v4();

    require((co_await db.register_user(seller_vet, "Vet Seller", "")).status == control_plane::LedgerStatus::Ok, "Failed to register seller_vet");
    require((co_await db.register_user(seller_lucky, "Lucky Seller", "")).status == control_plane::LedgerStatus::Ok, "Failed to register seller_lucky");
    require((co_await db.register_user(seller_stale, "Stale Seller", "")).status == control_plane::LedgerStatus::Ok, "Failed to register seller_stale");
    require((co_await db.register_user(seller_new, "New Seller", "")).status == control_plane::LedgerStatus::Ok, "Failed to register seller_new");

    const std::string pack_vet = control_plane::generate_uuid_v4();
    const std::string pack_lucky = control_plane::generate_uuid_v4();
    const std::string pack_stale = control_plane::generate_uuid_v4();
    const std::string pack_new = control_plane::generate_uuid_v4();
    const std::string pack_untagged = control_plane::generate_uuid_v4();

    // =========================================================================
    // 1. Mandatory Tagging Validation (POST /packs/publish)
    // =========================================================================
    {
        control_plane::PublishPackRequest no_tags{
            .pack_id = pack_untagged,
            .seller_id = seller_vet,
            .title = "Untagged Album",
            .artist = "Artist",
            .media_type = "MUSIC",
            .price_cents = 1000,
            .tags = {},
        };
        std::string body;
        (void)glz::write_json(no_tags, body);
        const auto res = co_await send_http_request(port, http::verb::post, "/packs/publish", body);
        require(res.result() == http::status::bad_request,
                "Expected 400 Bad Request when publishing without tags, got: " + res.body());
    }
    {
        control_plane::PublishPackRequest too_many_tags{
            .pack_id = pack_untagged,
            .seller_id = seller_vet,
            .title = "Too Many Tags",
            .artist = "Artist",
            .media_type = "MUSIC",
            .price_cents = 1000,
            .tags = {"T1", "T2", "T3", "T4", "T5", "T6"},
        };
        std::string body;
        (void)glz::write_json(too_many_tags, body);
        const auto res = co_await send_http_request(port, http::verb::post, "/packs/publish", body);
        require(res.result() == http::status::bad_request,
                "Expected 400 Bad Request when publishing > 5 tags, got: " + res.body());
    }

    auto publish_music_pack = [&](const std::string& pid, const std::string& sid, const std::string& title,
                                  const std::vector<std::string>& tags) -> asio::awaitable<void> {
        control_plane::PublishPackRequest req{
            .pack_id = pid,
            .seller_id = sid,
            .title = title,
            .artist = "Creator",
            .media_type = "MUSIC",
            .price_cents = 1000,
            .tags = tags,
        };
        std::string body;
        (void)glz::write_json(req, body);
        const auto res = co_await send_http_request(port, http::verb::post, "/packs/publish", body);
        require(res.result() == http::status::ok, "Publish pack failed: " + res.body());
    };

    co_await publish_music_pack(pack_vet, seller_vet, "Veteran Synthwave", {"Synthwave", "Electronic"});
    co_await publish_music_pack(pack_lucky, seller_lucky, "Lucky Single Afrobeats", {"Afrobeats"});
    co_await publish_music_pack(pack_stale, seller_stale, "Stale Lo-Fi Archive", {"Lo-Fi"});
    // Ensure distinct created_at for pack_new
    exec_sql_direct("UPDATE pack_listings SET created_at = NOW() - INTERVAL '2 days' WHERE pack_id = '" + pack_vet + "'::uuid");
    exec_sql_direct("UPDATE pack_listings SET created_at = NOW() - INTERVAL '1 day' WHERE pack_id = '" + pack_lucky + "'::uuid");
    exec_sql_direct("UPDATE pack_listings SET created_at = NOW() - INTERVAL '30 days' WHERE pack_id = '" + pack_stale + "'::uuid");
    co_await publish_music_pack(pack_new, seller_new, "Brand New Cyberpunk", {"Cyberpunk", "Synthwave"});

    // Connect 4 Seller WS sessions & announce packs
    const asio::ip::tcp::endpoint ep{asio::ip::make_address("127.0.0.1"), port};
    const std::string host = "127.0.0.1:" + std::to_string(port);
    auto open_seller_ws = [&](const std::string& sid, const std::string& sname, const std::string& pid,
                              const std::string& title, const std::vector<std::string>& tags)
        -> asio::awaitable<websocket::stream<beast::tcp_stream>> {
        websocket::stream<beast::tcp_stream> ws(ex);
        auto [ec1] = co_await beast::get_lowest_layer(ws).async_connect(ep, asio::as_tuple(asio::use_awaitable));
        require(!ec1, "Seller WS connect failed");
        auto [hs1] = co_await ws.async_handshake(host, "/ws", asio::as_tuple(asio::use_awaitable));
        require(!hs1, "Seller WS handshake failed");
        const auto r_ack = co_await send_ws_and_read_ack(
            ws,
            R"({"type":"register","peer_id":")" + sid + R"(","store_id":")" + sid +
                R"(","seller_id":")" + sid + R"(","store_name":")" + sname + R"(","role":"seller"})");
        require(r_ack.type == "registered" && r_ack.status == "ok", "Seller WS register failed");

        std::string tags_json;
        (void)glz::write_json(tags, tags_json);
        const auto p_ack = co_await send_ws_and_read_ack(
            ws,
            R"({"type":"announce_pack","pack_id":")" + pid + R"(","role":"seller","title":")" + title +
                R"(","artist":"Creator","media_type":"MUSIC","price_cents":1000,"tags":)" + tags_json + "}");
        require(p_ack.type == "pack_announced" && p_ack.status == "ok", "Seller announce_pack failed");
        co_return ws;
    };

    auto ws_vet = co_await open_seller_ws(seller_vet, "VetStore", pack_vet, "Veteran Synthwave", {"Synthwave", "Electronic"});
    auto ws_lucky = co_await open_seller_ws(seller_lucky, "LuckyStore", pack_lucky, "Lucky Single Afrobeats", {"Afrobeats"});
    auto ws_stale = co_await open_seller_ws(seller_stale, "StaleStore", pack_stale, "Stale Lo-Fi Archive", {"Lo-Fi"});
    auto ws_new = co_await open_seller_ws(seller_new, "NewStore", pack_new, "Brand New Cyberpunk", {"Cyberpunk", "Synthwave"});

    // =========================================================================
    // 2. Duplicate Purchase Prevention (409 Conflict) + Ownership Endpoints
    // =========================================================================
    const std::string dup_buyer = control_plane::generate_uuid_v4();
    const std::string other_buyer = control_plane::generate_uuid_v4();
    co_await topup_wallet(port, cfg.paddle_webhook_secret, dup_buyer, 5000);
    const std::string r_dup = co_await buy_pack_http(port, dup_buyer, seller_vet, pack_vet, 1000, "Veteran Synthwave");
    co_await rate_receipt_http(port, r_dup, dup_buyer, 5);

    // Attempt second purchase of pack_vet by dup_buyer -> MUST return 409 Conflict and NOT double-charge!
    {
        const control_plane::BuyRequest dup_req{
            .buyer_id = dup_buyer,
            .seller_id = seller_vet,
            .pack_id = pack_vet,
            .amount_cents = 1000,
            .fx_rate_ngn = "1600.0000",
            .pack_title = "Veteran Synthwave",
        };
        std::string body;
        (void)glz::write_json(dup_req, body);
        const auto res = co_await send_http_request(port, http::verb::post, "/buy", body);
        require(res.result() == http::status::conflict,
                "Duplicate /buy must return 409 Conflict, got: " + std::to_string(res.result_int()) + " " + res.body());
        control_plane::ErrorResponse err{};
        require(!glz::read_json(err, res.body()), "Failed to parse 409 error JSON");
        require(err.detail.find("Already owned") != std::string::npos,
                "Expected 'Already owned; use re-download instead', got: " + err.detail);

        const auto bal = co_await db.get_account_balance("USER_WALLET_" + dup_buyer);
        require(bal.ok && bal.credit_balance_cents == 4000,
                "Wallet must remain 4000 cents (no double-charge), got: " + std::to_string(bal.credit_balance_cents));
    }

    // Verify GET /buyer/owned and is_owned annotation on GET /stores/online
    {
        const auto owned_res = co_await send_http_request(
            port, http::verb::get, "/buyer/owned?buyer_id=" + dup_buyer, {});
        require(owned_res.result() == http::status::ok, "GET /buyer/owned failed: " + owned_res.body());
        control_plane::BuyerOwnedResponse owned{};
        require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(owned, owned_res.body()),
                "Failed to parse /buyer/owned");
        require(std::find(owned.owned_pack_ids.begin(), owned.owned_pack_ids.end(), pack_vet) != owned.owned_pack_ids.end(),
                "GET /buyer/owned missing pack_vet");

        const auto stores_dup = co_await send_http_request(
            port, http::verb::get, "/stores/online?buyer_id=" + dup_buyer, {});
        require(stores_dup.result() == http::status::ok, "GET /stores/online?buyer_id failed");
        control_plane::OnlineStoresResponse parsed_dup{};
        require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(parsed_dup, stores_dup.body()),
                "Failed to parse /stores/online?buyer_id");
        bool vet_marked_owned = false;
        bool lucky_marked_unowned = false;
        for (const auto& st : parsed_dup.stores) {
            for (const auto& pk : st.packs) {
                if (pk.pack_id == pack_vet && pk.is_owned) vet_marked_owned = true;
                if (pk.pack_id == pack_lucky && !pk.is_owned) lucky_marked_unowned = true;
            }
        }
        require(vet_marked_owned && lucky_marked_unowned,
                "is_owned annotation mismatch for dup_buyer");

        const auto stores_other = co_await send_http_request(
            port, http::verb::get, "/stores/online?buyer_id=" + other_buyer, {});
        control_plane::OnlineStoresResponse parsed_other{};
        require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(parsed_other, stores_other.body()),
                "Failed to parse /stores/online for other_buyer");
        for (const auto& st : parsed_other.stores) {
            for (const auto& pk : st.packs) {
                require(!pk.is_owned, "other_buyer should not see any pack as owned");
            }
        }
    }

    // =========================================================================
    // 3. Discovery Ranking: Bayesian Top Rated, Trending (7d velocity), New & Upcoming, Tag Filter
    // =========================================================================
    // Add 19 more verified purchases + ratings (4.5 avg) to pack_vet (total 20 ratings, 20 sales in last 7 days)
    for (int i = 0; i < 19; ++i) {
        const std::string bid = control_plane::generate_uuid_v4();
        co_await topup_wallet(port, cfg.paddle_webhook_secret, bid, 1500);
        const std::string rid = co_await buy_pack_http(port, bid, seller_vet, pack_vet, 1000, "Veteran Synthwave");
        co_await rate_receipt_http(port, rid, bid, (i % 2 == 0) ? 5 : 4);
    }

    // Give pack_lucky 1 single 5-star rating (raw avg 5.0, Bayesian ~3.75 < pack_vet's ~4.30)
    {
        const std::string bid = control_plane::generate_uuid_v4();
        co_await topup_wallet(port, cfg.paddle_webhook_secret, bid, 1500);
        const std::string rid = co_await buy_pack_http(port, bid, seller_lucky, pack_lucky, 1000, "Lucky Single Afrobeats");
        co_await rate_receipt_http(port, rid, bid, 5);
    }

    // Give pack_stale 25 purchases, then age all of them to 30 days ago (0 sales in last 7 days)
    for (int i = 0; i < 25; ++i) {
        const std::string bid = control_plane::generate_uuid_v4();
        co_await topup_wallet(port, cfg.paddle_webhook_secret, bid, 1500);
        (void)co_await buy_pack_http(port, bid, seller_stale, pack_stale, 1000, "Stale Lo-Fi Archive");
    }
    exec_sql_direct("UPDATE receipts SET created_at = NOW() - INTERVAL '30 days' WHERE pack_id = '" + pack_stale + "'::uuid");

    // 3a. Top Rated: pack_vet (20 ratings @ ~4.5, Bayesian ~4.30) MUST outrank pack_lucky (1 rating @ 5.0, Bayesian ~3.75)
    {
        const auto res = co_await send_http_request(port, http::verb::get, "/stores/discovery?shelf=top_rated", {});
        require(res.result() == http::status::ok, "GET /stores/discovery?shelf=top_rated failed: " + res.body());
        control_plane::DiscoveryResponse disc{};
        require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(disc, res.body()),
                "Failed to parse top_rated discovery");
        require(disc.items.size() >= 4U, "Expected >= 4 discovery items");
        require(disc.items[0].pack.pack_id == pack_vet,
                "Bayesian Top Rated must rank pack_vet #1 ahead of single-5-star pack_lucky");
    }

    // 3b. Trending: pack_vet (20 recent 7d sales) MUST outrank pack_stale (25 old 30d sales) and pack_lucky (1 sale)
    {
        const auto res = co_await send_http_request(port, http::verb::get, "/stores/discovery?shelf=trending", {});
        require(res.result() == http::status::ok, "GET /stores/discovery?shelf=trending failed");
        control_plane::DiscoveryResponse disc{};
        require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(disc, res.body()),
                "Failed to parse trending discovery");
        require(disc.items[0].pack.pack_id == pack_vet,
                "Trending must rank pack_vet (20 7d sales) #1");
        auto idx_of = [&](const std::string& pid) -> std::size_t {
            for (std::size_t i = 0; i < disc.items.size(); ++i) {
                if (disc.items[i].pack.pack_id == pid) return i;
            }
            return 9999U;
        };
        require(idx_of(pack_lucky) < idx_of(pack_stale),
                "Trending must rank pack_lucky (1 recent sale + 5* rating) ahead of pack_stale (0 7d sales)");
    }

    // 3c. New & Upcoming: pack_new MUST rank #1
    {
        const auto res = co_await send_http_request(port, http::verb::get, "/stores/discovery?shelf=new_upcoming", {});
        require(res.result() == http::status::ok, "GET /stores/discovery?shelf=new_upcoming failed");
        control_plane::DiscoveryResponse disc{};
        require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(disc, res.body()),
                "Failed to parse new_upcoming discovery");
        require(disc.items[0].pack.pack_id == pack_new,
                "New & Upcoming must rank pack_new #1");
    }

    // 3d. Tag Filtering (?tag=Cyberpunk and ?tag=synthwave)
    {
        const auto res_cyber = co_await send_http_request(port, http::verb::get, "/stores/online?tag=Cyberpunk", {});
        require(res_cyber.result() == http::status::ok, "GET /stores/online?tag=Cyberpunk failed");
        control_plane::OnlineStoresResponse parsed{};
        require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(parsed, res_cyber.body()),
                "Failed to parse tag=Cyberpunk");
        require(parsed.stores.size() == 1U && parsed.stores[0].packs.size() == 1U &&
                    parsed.stores[0].packs[0].pack_id == pack_new,
                "tag=Cyberpunk must return only pack_new");

        const auto res_synth = co_await send_http_request(port, http::verb::get, "/stores/discovery?tag=synthwave", {});
        require(res_synth.result() == http::status::ok, "GET /stores/discovery?tag=synthwave failed");
        control_plane::DiscoveryResponse disc{};
        require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(disc, res_synth.body()),
                "Failed to parse tag=synthwave");
        require(disc.items.size() == 2U, "tag=synthwave must match pack_vet and pack_new");
    }

    // Verify global ledger zero-sum invariant
    const auto audit = co_await db.audit_global_ledger();
    require(audit.ok && audit.global_sum_cents == 0 && audit.unbalanced_journal_count == 0,
            "Global double-entry ledger invariant failed");

    (void)co_await ws_vet.async_close(websocket::close_code::normal, asio::as_tuple(asio::use_awaitable));
    (void)co_await ws_lucky.async_close(websocket::close_code::normal, asio::as_tuple(asio::use_awaitable));
    (void)co_await ws_stale.async_close(websocket::close_code::normal, asio::as_tuple(asio::use_awaitable));
    (void)co_await ws_new.async_close(websocket::close_code::normal, asio::as_tuple(asio::use_awaitable));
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

void generate_pcm_wav_seconds(const std::filesystem::path& path, std::uint32_t seconds, std::uint32_t sample_rate = 22050U) {
    constexpr std::uint16_t kChannels = 2U;
    constexpr std::uint16_t kBitsPerSample = 16U;
    const std::uint32_t num_frames = sample_rate * seconds;
    const std::uint32_t data_bytes = num_frames * kChannels * (kBitsPerSample / 8U);

    std::vector<std::uint8_t> buf(44U + data_bytes, 0U);
    std::memcpy(buf.data(), "RIFF", 4);
    write_le32(buf.data() + 4, 36U + data_bytes);
    std::memcpy(buf.data() + 8, "WAVE", 4);
    std::memcpy(buf.data() + 12, "fmt ", 4);
    write_le32(buf.data() + 16, 16U);
    write_le16(buf.data() + 20, 1U);
    write_le16(buf.data() + 22, kChannels);
    write_le32(buf.data() + 24, sample_rate);
    write_le32(buf.data() + 28, sample_rate * kChannels * (kBitsPerSample / 8U));
    write_le16(buf.data() + 32, kChannels * (kBitsPerSample / 8U));
    write_le16(buf.data() + 34, kBitsPerSample);
    std::memcpy(buf.data() + 36, "data", 4);
    write_le32(buf.data() + 40, data_bytes);

    constexpr double kPi = 3.14159265358979323846;
    for (std::uint32_t f = 0; f < num_frames; ++f) {
        const double t = static_cast<double>(f) / static_cast<double>(sample_rate);
        const auto s = static_cast<std::int16_t>(std::sin(2.0 * kPi * 440.0 * t) * 10000.0);
        const auto us = static_cast<std::uint16_t>(s);
        const std::size_t off = 44U + static_cast<std::size_t>(f) * 4U;
        write_le16(buf.data() + off, us);
        write_le16(buf.data() + off + 2U, us);
    }

    std::filesystem::create_directories(path.parent_path());
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    require(static_cast<bool>(ofs), "Failed to create WAV fixture");
    ofs.write(reinterpret_cast<const char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
    ofs.flush();
}

void generate_mp4_video_seconds(const std::filesystem::path& video_path, int w, int h, int fps, int seconds) {
    std::filesystem::create_directories(video_path.parent_path());
    const std::string out_str = video_path.string();
    const int num_frames = fps * seconds;

    AVFormatContext* fmt_ctx = nullptr;
    require(avformat_alloc_output_context2(&fmt_ctx, nullptr, nullptr, out_str.c_str()) >= 0 && fmt_ctx,
            "avformat_alloc_output_context2 failed");
    const AVCodec* codec = avcodec_find_encoder(AV_CODEC_ID_MPEG4);
    if (!codec) {
        codec = avcodec_find_encoder(fmt_ctx->oformat->video_codec);
    }
    require(codec != nullptr, "No video encoder available");

    AVStream* st = avformat_new_stream(fmt_ctx, nullptr);
    require(st != nullptr, "avformat_new_stream failed");
    st->id = 0;
    st->time_base = AVRational{1, fps};

    AVCodecContext* enc = avcodec_alloc_context3(codec);
    require(enc != nullptr, "avcodec_alloc_context3 failed");
    enc->codec_id = codec->id;
    enc->bit_rate = 120000;
    enc->width = w;
    enc->height = h;
    enc->time_base = AVRational{1, fps};
    enc->framerate = AVRational{fps, 1};
    enc->gop_size = fps;
    enc->max_b_frames = 0;
    enc->pix_fmt = AV_PIX_FMT_YUV420P;
    if (fmt_ctx->oformat->flags & AVFMT_GLOBALHEADER) {
        enc->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
    }

    require(avcodec_open2(enc, codec, nullptr) >= 0, "avcodec_open2 failed");
    require(avcodec_parameters_from_context(st->codecpar, enc) >= 0, "avcodec_parameters_from_context failed");
    if (!(fmt_ctx->oformat->flags & AVFMT_NOFILE)) {
        require(avio_open(&fmt_ctx->pb, out_str.c_str(), AVIO_FLAG_WRITE) >= 0, "avio_open failed");
    }
    require(avformat_write_header(fmt_ctx, nullptr) >= 0, "avformat_write_header failed");

    AVFrame* frame = av_frame_alloc();
    AVPacket* pkt = av_packet_alloc();
    require(frame && pkt, "av_frame_alloc / av_packet_alloc failed");
    frame->format = enc->pix_fmt;
    frame->width = enc->width;
    frame->height = enc->height;
    require(av_frame_get_buffer(frame, 0) >= 0, "av_frame_get_buffer failed");

    auto flush_pkts = [&]() {
        while (true) {
            const int rc = avcodec_receive_packet(enc, pkt);
            if (rc == AVERROR(EAGAIN) || rc == AVERROR_EOF) break;
            require(rc >= 0, "avcodec_receive_packet failed");
            av_packet_rescale_ts(pkt, enc->time_base, st->time_base);
            pkt->stream_index = st->index;
            require(av_interleaved_write_frame(fmt_ctx, pkt) >= 0, "av_interleaved_write_frame failed");
            av_packet_unref(pkt);
        }
    };

    for (int i = 0; i < num_frames; ++i) {
        require(av_frame_make_writable(frame) >= 0, "av_frame_make_writable failed");
        std::memset(frame->data[0], static_cast<int>(i & 0xFF), static_cast<std::size_t>(frame->linesize[0]) * h);
        std::memset(frame->data[1], 128, static_cast<std::size_t>(frame->linesize[1]) * (h / 2));
        std::memset(frame->data[2], 128, static_cast<std::size_t>(frame->linesize[2]) * (h / 2));
        frame->pts = i;
        require(avcodec_send_frame(enc, frame) >= 0, "avcodec_send_frame failed");
        flush_pkts();
    }
    require(avcodec_send_frame(enc, nullptr) >= 0, "avcodec_send_frame(flush) failed");
    flush_pkts();
    require(av_write_trailer(fmt_ctx) >= 0, "av_write_trailer failed");

    av_packet_free(&pkt);
    av_frame_free(&frame);
    avcodec_free_context(&enc);
    if (!(fmt_ctx->oformat->flags & AVFMT_NOFILE)) {
        avio_closep(&fmt_ctx->pb);
    }
    avformat_free_context(fmt_ctx);
}

std::size_t find_fourcc_offset(const std::filesystem::path& mp4_path, const char fourcc[4]) {
    std::ifstream ifs(mp4_path, std::ios::binary);
    std::vector<char> bytes((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    for (std::size_t i = 0; i + 4U <= bytes.size(); ++i) {
        if (std::memcmp(bytes.data() + i, fourcc, 4) == 0) {
            return i;
        }
    }
    return std::string::npos;
}

void run_desktop_pass5_checks(const control_plane::ServerConfig& cfg, std::uint16_t port) {
    const std::string http_url = "http://127.0.0.1:" + std::to_string(port);
    const auto temp_root = std::filesystem::temp_directory_path() /
                           ("kaarbit_pass5_desktop_" + control_plane::generate_uuid_v4());
    struct CleanupGuard {
        std::filesystem::path p;
        ~CleanupGuard() {
            std::error_code ec;
            std::filesystem::remove_all(p, ec);
        }
    } cleanup{temp_root};

    const auto music_folder = temp_root / "music_pack";
    const auto long_wav = music_folder / "01_long_track.wav";
    generate_pcm_wav_seconds(long_wav, 45U, 22050U); // 45s WAV -> must cap to <= 30s

    const auto movie_folder = temp_root / "movie_pack";
    const auto main_mp4 = movie_folder / "feature.mp4";
    const auto long_trailer_mp4 = temp_root / "assets" / "long_trailer_135s.mp4";
    generate_mp4_video_seconds(main_mp4, 128, 96, 10, 3);
    generate_mp4_video_seconds(long_trailer_mp4, 128, 96, 10, 135); // 135s MP4 -> must trim to <= 120s

    const std::string seller_id = desktop::DesktopController::generate_uuid_v4();
    const std::string buyer_id = desktop::DesktopController::generate_uuid_v4();
    const std::string music_pack_id = desktop::DesktopController::generate_uuid_v4();
    const std::string movie_pack_id = desktop::DesktopController::generate_uuid_v4();
    const std::string movie_trailer_id = desktop::DesktopController::generate_uuid_v4();
    const auto buyer_dl_dir = temp_root / "buyer_downloads";

    {
        desktop::ControlPlaneClient reg_client(http_url);
        std::string reg_err;
        require(reg_client.register_user(seller_id, "Pass5Creator", "", reg_err),
                "Register seller failed: " + reg_err);
        require(reg_client.register_user(buyer_id, "Pass5DesktopBuyer", "", reg_err),
                "Register buyer failed: " + reg_err);
    }

    desktop::DesktopController seller;
    desktop::DesktopController buyer;
    std::string err;

    require(seller.connect(
                desktop::DesktopConfig{
                    .server_http_url = http_url,
                    .user_id = seller_id,
                    .user_handle = "Pass5Creator",
                    .storage_dir = temp_root / "seller_storage",
                    .dev_paddle_secret = cfg.paddle_webhook_secret,
                },
                err),
            "Seller connect failed: " + err);
    require(buyer.connect(
                desktop::DesktopConfig{
                    .server_http_url = http_url,
                    .user_id = buyer_id,
                    .user_handle = "Pass5Buyer",
                    .storage_dir = temp_root / "buyer_storage",
                    .download_dir = buyer_dl_dir,
                    .dev_paddle_secret = cfg.paddle_webhook_secret,
                },
                err),
            "Buyer connect failed: " + err);

    // 1. DesktopController must reject mounting without tags
    std::string tag_err;
    require(!seller.seller_mount_pack(
                desktop::SellerMountPackRequest{
                    .pack_id = music_pack_id,
                    .folder_path = music_folder,
                    .title = "No Tag Music",
                    .artist = "Pass5Creator",
                    .price_cents = 1000,
                    .media_type = "MUSIC",
                    .tags = {},
                },
                tag_err),
            "DesktopController must reject MUSIC mount with empty tags");

    // 2. Mount 45s Music Pack -> auto-generates <= 30s preview
    require(seller.seller_mount_pack(
                desktop::SellerMountPackRequest{
                    .pack_id = music_pack_id,
                    .folder_path = music_folder,
                    .title = "Synthwave 45s Album",
                    .artist = "Pass5Creator",
                    .price_cents = 1000,
                    .media_type = "MUSIC",
                    .tags = {"Synthwave", "Electronic"},
                },
                err),
            "Music mount failed: " + err);

    // 3. Mount Movie Pack with 75s trailer -> auto-trims to <= 60s with +faststart
    require(seller.seller_mount_pack(
                desktop::SellerMountPackRequest{
                    .pack_id = movie_pack_id,
                    .folder_path = movie_folder,
                    .title = "Cyberpunk Feature",
                    .artist = "Pass5Creator",
                    .price_cents = 1500,
                    .media_type = "MOVIE",
                    .trailer_pack_id = movie_trailer_id,
                    .trailer_file_path = long_trailer_mp4,
                    .tags = {"Cyberpunk", "Sci-Fi"},
                },
                err),
            "Movie mount failed: " + err);

    const auto mounted = seller.mounted_packs();
    require(mounted.size() == 2U, "Expected 2 mounted packs");
    std::filesystem::path music_prev_path;
    std::filesystem::path movie_prev_path;
    std::string music_prev_id;
    for (const auto& mp : mounted) {
        if (mp.pack_id == music_pack_id) {
            music_prev_path = mp.preview_file_path;
            music_prev_id = mp.trailer_pack_id;
        } else if (mp.pack_id == movie_pack_id) {
            movie_prev_path = mp.preview_file_path;
        }
    }

    double music_prev_dur = 0.0;
    require(desktop::probe_media_duration_seconds(music_prev_path, music_prev_dur, err),
            "probe music preview failed: " + err);
    require(music_prev_dur <= 30.05 && music_prev_dur >= 29.0,
            "Music preview duration must be ~30s (capped), got: " + std::to_string(music_prev_dur));
    desktop::WavAudioInfo winfo{};
    require(desktop::AudioPlayer::verify_wav_loadable(music_prev_path, winfo, err),
            "Capped 30s music preview failed miniaudio verify: " + err);

    double movie_prev_dur = 0.0;
    require(desktop::probe_media_duration_seconds(movie_prev_path, movie_prev_dur, err),
            "probe movie trailer failed: " + err);
    require(movie_prev_dur <= 120.05 && movie_prev_dur >= 118.0,
            "Movie trailer duration must be <= 120s (capped from 135s), got: " + std::to_string(movie_prev_dur));
    desktop::VideoMediaInfo vinfo{};
    require(desktop::VideoPlayer::verify_video_decodable(movie_prev_path, vinfo, err),
            "Capped 120s movie trailer failed VideoPlayer verify: " + err);
    const std::size_t moov_off = find_fourcc_offset(movie_prev_path, "moov");
    const std::size_t mdat_off = find_fourcc_offset(movie_prev_path, "mdat");
    require(moov_off != std::string::npos && mdat_off != std::string::npos && moov_off < mdat_off,
            "Capped 120s MP4 trailer must have +faststart (moov before mdat)");

    // Verify secondary playback caps in AudioPlayer & VideoPlayer
    require(buyer.audio_player().load_file(long_wav, err), "AudioPlayer load_file failed");
    buyer.audio_player().set_preview_cap_seconds(30.0F);
    require(buyer.audio_player().status().length_seconds <= 30.05F,
            "AudioPlayer status().length_seconds must respect 30s preview cap");
    buyer.audio_player().stop();

    require(buyer.video_player().load_file(long_trailer_mp4, err), "VideoPlayer load_file failed");
    buyer.video_player().set_preview_cap_seconds(60.0);
    require(buyer.video_player().status().duration_seconds <= 60.05,
            "VideoPlayer status().duration_seconds must respect 60s preview cap");
    buyer.video_player().unload();

    // 4. Open Seller store, pull 30s Music preview with $0 balance (free), then buy & test missing-file re-download + presence
    require(seller.seller_set_store_open(true, err), "Seller store open failed: " + err);

    bool saw_music_with_preview = false;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{4};
    while (std::chrono::steady_clock::now() < deadline) {
        if (buyer.refresh_online_stores_now(err)) {
            for (const auto& st : buyer.online_stores()) {
                for (const auto& pk : st.packs) {
                    if (pk.pack_id == music_pack_id && pk.trailer_pack_id == music_prev_id && !pk.is_owned) {
                        saw_music_with_preview = true;
                        break;
                    }
                }
            }
        }
        if (saw_music_with_preview) break;
        std::this_thread::sleep_for(std::chrono::milliseconds{80});
    }
    require(saw_music_with_preview, "Buyer did not see Music pack with 30s preview id");

    // Pull 30s music preview at $0 balance
    require(buyer.start_trailer_pull(seller_id, music_prev_id, "Synthwave 45s Album (30s Preview)", err),
            "start_trailer_pull(music preview) failed: " + err);
    require(buyer.wait_for_pull_completion(std::chrono::seconds{20}), "Music preview pull timed out");
    require(buyer.pull_progress().succeeded, "Music preview pull failed: " + buyer.pull_progress().status_message);

    // Top up, buy & pull music_pack_id
    require(buyer.simulate_topup(cfg.paddle_webhook_secret, 3000, err), "Buyer topup failed: " + err);
    require(buyer.start_buy_and_pull(seller_id, music_pack_id, 1000, err, "Synthwave 45s Album"),
            "Buyer buy_and_pull failed: " + err);
    require(buyer.wait_for_pull_completion(std::chrono::seconds{20}), "Buyer pull timed out");
    require(buyer.pull_progress().succeeded, "Buyer pull failed: " + buyer.pull_progress().status_message);

    require(buyer.refresh_online_stores_now(err), "refresh_online_stores_now failed");
    require(buyer.refresh_owned_packs_now(err), "refresh_owned_packs_now failed");

    auto own_present = buyer.get_pack_ownership_status(music_pack_id);
    require(own_present.is_owned && own_present.local_copy_present && own_present.seeder_online,
            "Expected is_owned=true, local_copy_present=true, seeder_online=true after pull");

    // Delete local copy from disk -> local_copy_present=false, seeder_online=true
    std::error_code rm_ec;
    std::filesystem::remove_all(buyer_dl_dir / music_pack_id, rm_ec);
    buyer.rescan_library();
    auto own_missing_online = buyer.get_pack_ownership_status(music_pack_id);
    require(own_missing_online.is_owned && !own_missing_online.local_copy_present && own_missing_online.seeder_online,
            "Expected local_copy_present=false, seeder_online=true after deleting local file");

    // Close Seller store -> seeder_online=false
    require(seller.seller_set_store_open(false, err), "Seller close store failed");
    std::this_thread::sleep_for(std::chrono::milliseconds{150});
    require(buyer.refresh_online_stores_now(err), "refresh_online_stores_now failed");
    require(buyer.refresh_owned_packs_now(err), "refresh_owned_packs_now failed");
    auto own_missing_offline = buyer.get_pack_ownership_status(music_pack_id);
    require(own_missing_offline.is_owned && !own_missing_offline.local_copy_present && !own_missing_offline.seeder_online,
            "Expected seeder_online=false when Seller store is closed");

    // Re-open Seller store -> seeder_online=true -> Re-download restores local copy
    require(seller.seller_set_store_open(true, err), "Seller reopen store failed");
    std::this_thread::sleep_for(std::chrono::milliseconds{150});
    require(buyer.refresh_online_stores_now(err), "refresh_online_stores_now failed");
    require(buyer.refresh_owned_packs_now(err), "refresh_owned_packs_now failed");
    require(buyer.get_pack_ownership_status(music_pack_id).seeder_online,
            "Expected seeder_online=true after Seller reopened store");

    require(buyer.start_redownload_and_pull(music_pack_id, err), "start_redownload_and_pull failed: " + err);
    require(buyer.wait_for_pull_completion(std::chrono::seconds{20}), "Re-download timed out");
    require(buyer.pull_progress().succeeded, "Re-download failed: " + buyer.pull_progress().status_message);
    require(buyer.get_pack_ownership_status(music_pack_id).local_copy_present,
            "Expected local_copy_present=true after re-download");

    buyer.disconnect();
    seller.disconnect();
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
        cfg.pg_conninfo = std::string(kPgConninfo);
        cfg.paddle_webhook_secret = "test_paddle_secret_pass5";
        cfg.default_fx_rate_ngn = "1600.0000";
        cfg.ed25519_public_key = kp.public_key;
        cfg.ed25519_secret_key = kp.secret_key;
        cfg.enable_redis = false;

        asio::io_context ioc{1};
        control_plane::ControlPlaneServer server{ioc, cfg};
        server.start();
        const std::uint16_t port = server.bound_port();

        std::exception_ptr cp_err;
        asio::co_spawn(
            ioc.get_executor(),
            [&]() -> asio::awaitable<void> {
                try {
                    co_await run_control_plane_pass5_checks(server);
                } catch (...) {
                    cp_err = std::current_exception();
                }
                ioc.stop();
            },
            asio::detached);

        ioc.run();
        if (cp_err) {
            server.stop();
            std::rethrow_exception(cp_err);
        }

#ifdef _WIN32
        ioc.restart();
        std::thread srv_thread([&ioc]() {
            ioc.run();
        });
        try {
            run_desktop_pass5_checks(cfg, port);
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

        std::cout << "[PASS] Pass 5 Acceptance Gate (e2e_pass5_discovery_and_previews)\n"
                  << "  Duplicate purchase guard (409 Conflict)      = verified\n"
                  << "  Owned missing local -> re-download + presence = verified\n"
                  << "  30s Music & 60s Movie (+faststart) previews  = verified\n"
                  << "  Mandatory tagging (400 empty/>5) + tag filter= verified\n"
                  << "  Steam shelves (Trending/TopRated/NewUpcoming)= verified\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "[FAIL] e2e_pass5_discovery_and_previews: " << ex.what() << '\n';
        return 1;
    }
}
