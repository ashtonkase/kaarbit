#include "server/config.hpp"
#include "server/crypto.hpp"
#include "server/http_server.hpp"
#include "server/router.hpp"

#ifdef _WIN32
#include "desktop/control_plane_client.hpp"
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
#include <sodium.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>

namespace {

namespace asio = boost::asio;
namespace beast = boost::beast;
namespace http = beast::http;

constexpr std::string_view kPgConninfo = "host=127.0.0.1 port=5432 dbname=kaarbit user=postgres";
constexpr std::string_view kPaddleSecret = "dev_paddle_webhook_secret";

void require(bool condition, std::string_view message) {
    if (!condition) {
        throw std::runtime_error("ASSERTION FAILED: " + std::string(message));
    }
}

std::string to_hex(const unsigned char* data, std::size_t len) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(len * 2U);
    for (std::size_t i = 0; i < len; ++i) {
        out.push_back(kHex[(data[i] >> 4U) & 0x0FU]);
        out.push_back(kHex[data[i] & 0x0FU]);
    }
    return out;
}

std::string compute_paddle_sig(std::string_view secret, std::string_view ts, std::string_view body) {
    const std::string payload = std::string(ts) + ":" + std::string(body);
    crypto_auth_hmacsha256_state state{};
    crypto_auth_hmacsha256_init(
        &state,
        reinterpret_cast<const unsigned char*>(secret.data()),
        secret.size());
    crypto_auth_hmacsha256_update(
        &state,
        reinterpret_cast<const unsigned char*>(payload.data()),
        payload.size());
    std::array<unsigned char, crypto_auth_hmacsha256_BYTES> mac{};
    crypto_auth_hmacsha256_final(&state, mac.data());
    return "ts=" + std::string(ts) + ";h1=" + to_hex(mac.data(), mac.size());
}

asio::awaitable<http::response<http::string_body>> send_http_request(
    std::uint16_t port,
    http::verb method,
    std::string_view target,
    std::string body = {},
    std::string_view x_user_id = {},
    std::string_view auth_bearer = {},
    std::string_view paddle_sig = {}) {
    auto ex = co_await asio::this_coro::executor;
    beast::tcp_stream stream(ex);
    const asio::ip::tcp::endpoint ep{asio::ip::make_address("127.0.0.1"), port};

    stream.expires_after(std::chrono::seconds{10});
    auto [conn_ec] = co_await stream.async_connect(ep, asio::as_tuple(asio::use_awaitable));
    require(!conn_ec, "HTTP client connect failed: " + conn_ec.message());

    http::request<http::string_body> req{method, target, 11};
    req.set(http::field::host, "127.0.0.1");
    req.keep_alive(false);
    if (!x_user_id.empty()) {
        req.set("X-User-Id", x_user_id);
    }
    if (!auth_bearer.empty()) {
        req.set(http::field::authorization, "Bearer " + std::string(auth_bearer));
    }
    if (!paddle_sig.empty()) {
        req.set("Paddle-Signature", paddle_sig);
    }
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

asio::awaitable<void> run_pass7c_e2e(
    std::uint16_t port,
    const std::string& creator_id,
    const std::string& buyer_id,
    const std::string& outsider_id,
    const std::string& pack_a_id,
    const std::string& pack_b_id) {
    // 1. Unauthenticated /library, /library/:id/delete, /library/:id/restore -> 401
    {
        const auto r1 = co_await send_http_request(port, http::verb::get, "/library");
        require(r1.result() == http::status::unauthorized, "Expected 401 on unauthenticated GET /library");
        const auto r2 = co_await send_http_request(port, http::verb::post, "/library/" + pack_a_id + "/delete");
        require(r2.result() == http::status::unauthorized, "Expected 401 on unauthenticated POST /library/:id/delete");
        const auto r3 = co_await send_http_request(port, http::verb::post, "/library/" + pack_a_id + "/restore");
        require(r3.result() == http::status::unauthorized, "Expected 401 on unauthenticated POST /library/:id/restore");
    }

    // 2. Creator publishes pack_a via POST /packs/publish and pack_b via POST /packs alias
    const std::string pack_a_title = "Pass7C Creator Drop A " + pack_a_id.substr(0, 6);
    const std::string pack_b_title = "Pass7C Creator Drop B " + pack_b_id.substr(0, 6);
    {
        std::string pub_a;
        (void)glz::write_json(
            control_plane::PublishPackRequest{
                .pack_id = pack_a_id,
                .seller_id = creator_id,
                .title = pack_a_title,
                .artist = "KAARBIT Creator",
                .media_type = "MUSIC",
                .is_trailer = false,
                .price_cents = 1500,
                .tags = {"Synthwave", "Electronic"},
            },
            pub_a);
        const auto res_a = co_await send_http_request(port, http::verb::post, "/packs/publish", pub_a);
        require(res_a.result() == http::status::ok, "POST /packs/publish failed: " + res_a.body());

        std::string pub_b;
        (void)glz::write_json(
            control_plane::PublishPackRequest{
                .pack_id = pack_b_id,
                .seller_id = creator_id,
                .title = pack_b_title,
                .artist = "KAARBIT Creator",
                .media_type = "MUSIC",
                .is_trailer = false,
                .price_cents = 1800,
                .tags = {"Afrobeats"},
            },
            pub_b);
        const auto res_b = co_await send_http_request(port, http::verb::post, "/packs", pub_b);
        require(res_b.result() == http::status::ok, "POST /packs failed: " + res_b.body());
    }

    // 3. Auto-Library on Publish + Ownership Flags in GET /packs
    {
        const auto lib_res = co_await send_http_request(
            port, http::verb::get, "/library", {}, creator_id);
        require(lib_res.result() == http::status::ok, "GET /library failed: " + lib_res.body());
        control_plane::LibraryResponse lib{};
        require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(lib, lib_res.body()),
                "Failed to parse GET /library");
        require(!lib.archived, "Expected archived=false by default");
        bool found_a = false;
        bool found_b = false;
        for (const auto& it : lib.items) {
            if (it.pack_id == pack_a_id) {
                found_a = true;
                require(it.source == "creator" && it.is_creator && !it.is_archived,
                        "Expected creator entitlement flags for pack_a");
            }
            if (it.pack_id == pack_b_id) {
                found_b = true;
                require(it.source == "creator" && it.is_creator && !it.is_archived,
                        "Expected creator entitlement flags for pack_b");
            }
        }
        require(found_a && found_b, "Creator's published packs must appear automatically in /library");

        // Verify GET /packs with Authorization: Bearer <creator_id>
        const auto packs_res = co_await send_http_request(
            port, http::verb::get, "/packs?q=" + pack_a_id.substr(0, 6), {}, {}, creator_id);
        require(packs_res.result() == http::status::ok, "GET /packs failed: " + packs_res.body());
        control_plane::CatalogPacksResponse cat{};
        require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(cat, packs_res.body()),
                "Failed to parse GET /packs");
        bool saw_a = false;
        for (const auto& pk : cat.packs) {
            if (pk.pack_id == pack_a_id) {
                saw_a = true;
                require(pk.is_owned && pk.is_creator && !pk.is_archived,
                        "GET /packs must set is_owned=true, is_creator=true, is_archived=false for creator");
            }
        }
        require(saw_a, "pack_a missing from GET /packs search");

        // Outsider sees is_owned=false, is_creator=false, is_archived=false
        const auto out_packs = co_await send_http_request(
            port, http::verb::get, "/packs?q=" + pack_a_id.substr(0, 6), {}, outsider_id);
        require(out_packs.result() == http::status::ok, "GET /packs (outsider) failed");
        control_plane::CatalogPacksResponse out_cat{};
        require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(out_cat, out_packs.body()),
                "Failed to parse outsider GET /packs");
        for (const auto& pk : out_cat.packs) {
            if (pk.pack_id == pack_a_id) {
                require(!pk.is_owned && !pk.is_creator && !pk.is_archived,
                        "Outsider must see is_owned=false");
            }
        }
    }

    // 4. Non-owner delete -> 404
    {
        const auto del_404 = co_await send_http_request(
            port, http::verb::post, "/library/" + pack_a_id + "/delete", {}, outsider_id);
        require(del_404.result() == http::status::not_found,
                "Expected 404 when non-owner calls /library/:pack_id/delete, got: " +
                    std::to_string(del_404.result_int()));
    }

    // 5. Creator deletes pack_a -> removed from active /library, moved to /library?archived=true, is_archived=true in /packs
    {
        const auto del_res = co_await send_http_request(
            port, http::verb::post, "/library/" + pack_a_id + "/delete", {}, creator_id);
        require(del_res.result() == http::status::ok, "POST /library/:id/delete failed: " + del_res.body());
        control_plane::LibraryMutationResponse mut{};
        require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(mut, del_res.body()),
                "Failed to parse delete response");
        require(mut.status == "archived" && mut.is_archived, "Expected archived=true in delete response");

        const auto active_res = co_await send_http_request(port, http::verb::get, "/library", {}, creator_id);
        control_plane::LibraryResponse active_lib{};
        require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(active_lib, active_res.body()),
                "Failed to parse active /library");
        for (const auto& it : active_lib.items) {
            require(it.pack_id != pack_a_id, "Deleted pack_a must not appear in active /library");
        }

        const auto arch_res = co_await send_http_request(
            port, http::verb::get, "/library?archived=true", {}, creator_id);
        require(arch_res.result() == http::status::ok, "GET /library?archived=true failed");
        control_plane::LibraryResponse arch_lib{};
        require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(arch_lib, arch_res.body()),
                "Failed to parse archived /library");
        require(arch_lib.archived, "Expected archived=true in response");
        bool found_arch = false;
        for (const auto& it : arch_lib.items) {
            if (it.pack_id == pack_a_id) {
                found_arch = true;
                require(it.is_archived && it.is_creator, "Archived item flags mismatch");
            }
        }
        require(found_arch, "Deleted pack_a missing from /library?archived=true");

        const auto packs_res = co_await send_http_request(
            port, http::verb::get, "/packs?q=" + pack_a_id.substr(0, 6), {}, creator_id);
        control_plane::CatalogPacksResponse cat{};
        require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(cat, packs_res.body()),
                "Failed to parse /packs after delete");
        for (const auto& pk : cat.packs) {
            if (pk.pack_id == pack_a_id) {
                require(pk.is_owned && pk.is_creator && pk.is_archived,
                        "Expected is_archived=true in GET /packs after delete");
            }
        }
    }

    // 6. Creator restores pack_a -> returns to active /library, absent from /library?archived=true
    {
        const auto rest_res = co_await send_http_request(
            port, http::verb::post, "/library/" + pack_a_id + "/restore", {}, creator_id);
        require(rest_res.result() == http::status::ok, "POST /library/:id/restore failed: " + rest_res.body());
        control_plane::LibraryMutationResponse mut{};
        require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(mut, rest_res.body()),
                "Failed to parse restore response");
        require(mut.status == "restored" && !mut.is_archived, "Expected is_archived=false in restore response");

        const auto active_res = co_await send_http_request(port, http::verb::get, "/library", {}, creator_id);
        control_plane::LibraryResponse active_lib{};
        require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(active_lib, active_res.body()),
                "Failed to parse active /library after restore");
        bool found_active = false;
        for (const auto& it : active_lib.items) {
            if (it.pack_id == pack_a_id) {
                found_active = true;
                require(!it.is_archived, "Restored pack_a must have is_archived=false");
            }
        }
        require(found_active, "Restored pack_a missing from active /library");

        const auto arch_res = co_await send_http_request(
            port, http::verb::get, "/library?archived=true", {}, creator_id);
        control_plane::LibraryResponse arch_lib{};
        require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(arch_lib, arch_res.body()),
                "Failed to parse archived /library after restore");
        for (const auto& it : arch_lib.items) {
            require(it.pack_id != pack_a_id, "Restored pack_a must not remain in /library?archived=true");
        }
    }

    // 7. Buyer purchases pack_a -> appears in buyer's active /library with source='purchase', delete & restore work
    {
        std::string topup_body;
        (void)glz::write_json(
            control_plane::PaddleWebhookRequest{
                .event_id = "evt_p7c_" + buyer_id.substr(0, 8),
                .event_type = "transaction.completed",
                .buyer_id = buyer_id,
                .amount_cents = 5000,
                .fx_rate_ngn = "1600.0000",
            },
            topup_body);
        const auto now_s = std::to_string(
            std::chrono::duration_cast<std::chrono::seconds>(
                std::chrono::system_clock::now().time_since_epoch()).count());
        const std::string sig = compute_paddle_sig(kPaddleSecret, now_s, topup_body);
        const auto topup_res = co_await send_http_request(
            port, http::verb::post, "/webhook/paddle", topup_body, {}, {}, sig);
        require(topup_res.result() == http::status::ok, "Buyer topup failed: " + topup_res.body());

        std::string buy_body;
        (void)glz::write_json(
            control_plane::BuyRequest{
                .buyer_id = buyer_id,
                .seller_id = creator_id,
                .pack_id = pack_a_id,
                .amount_cents = 1500,
                .fx_rate_ngn = "1600.0000",
                .pack_title = pack_a_title,
            },
            buy_body);
        const auto buy_res = co_await send_http_request(port, http::verb::post, "/buy", buy_body);
        require(buy_res.result() == http::status::ok, "Buyer /buy failed: " + buy_res.body());

        const auto b_lib_res = co_await send_http_request(port, http::verb::get, "/library", {}, buyer_id);
        control_plane::LibraryResponse b_lib{};
        require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(b_lib, b_lib_res.body()),
                "Failed to parse buyer /library");
        bool b_found = false;
        for (const auto& it : b_lib.items) {
            if (it.pack_id == pack_a_id) {
                b_found = true;
                require(it.source == "purchase" && !it.is_creator && !it.is_archived,
                        "Buyer entitlement flags mismatch");
            }
        }
        require(b_found, "Purchased pack_a missing from buyer /library");

        const auto b_del = co_await send_http_request(
            port, http::verb::post, "/library/" + pack_a_id + "/delete", {}, buyer_id);
        require(b_del.result() == http::status::ok, "Buyer delete failed");
        const auto b_rest = co_await send_http_request(
            port, http::verb::post, "/library/" + pack_a_id + "/restore", {}, buyer_id);
        require(b_rest.result() == http::status::ok, "Buyer restore failed");
    }

    // 8. Web storefront HTML includes Pass 7C owned/upload/restore UI
    {
        const auto web_res = co_await send_http_request(port, http::verb::get, "/");
        require(web_res.result() == http::status::ok, "GET / failed");
        require(web_res.body().find("Your Upload") != std::string::npos,
                "Web storefront missing 'Your Upload' owned-state badge");
        require(web_res.body().find("Restore") != std::string::npos,
                "Web storefront missing 'Restore' button");
    }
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
        cfg.paddle_webhook_secret = std::string(kPaddleSecret);
        cfg.ed25519_public_key = kp.public_key;
        cfg.ed25519_secret_key = kp.secret_key;

        asio::io_context ioc{1};
        control_plane::ControlPlaneServer server{ioc, cfg};
        server.start();
        const std::uint16_t port = server.bound_port();

        const std::string creator_id = control_plane::generate_uuid_v4();
        const std::string buyer_id = control_plane::generate_uuid_v4();
        const std::string outsider_id = control_plane::generate_uuid_v4();
        const std::string pack_a_id = control_plane::generate_uuid_v4();
        const std::string pack_b_id = control_plane::generate_uuid_v4();

        std::exception_ptr test_err;
        asio::co_spawn(
            ioc.get_executor(),
            [&]() -> asio::awaitable<void> {
                try {
                    for (const auto& uid : {creator_id, buyer_id, outsider_id}) {
                        require((co_await server.ledger_db().register_user(uid, "Pass7c User", "")).status == control_plane::LedgerStatus::Ok,
                                "Failed to register pass7c user");
                    }
                    co_await run_pass7c_e2e(port, creator_id, buyer_id, outsider_id, pack_a_id, pack_b_id);
                } catch (...) {
                    test_err = std::current_exception();
                }
                ioc.stop();
            },
            asio::detached);

        ioc.run();
        if (test_err) {
            server.stop();
            std::rethrow_exception(test_err);
        }

#ifdef _WIN32
        ioc.restart();
        std::thread srv_thread([&ioc]() {
            ioc.run();
        });
        try {
            desktop::ControlPlaneClient client("http://127.0.0.1:" + std::to_string(port));
            std::string err;
            desktop::LibraryApiResponse active{};
            require(client.fetch_library(creator_id, false, active, err),
                    "Desktop client fetch_library(active) failed: " + err);
            require(active.items.size() == 2U, "Expected 2 active packs for creator via desktop client");

            desktop::LibraryMutationApiResponse mut{};
            require(client.delete_library_pack(creator_id, pack_b_id, mut, err),
                    "Desktop client delete_library_pack failed: " + err);
            require(mut.is_archived, "Expected is_archived=true");

            desktop::LibraryApiResponse archived{};
            require(client.fetch_library(creator_id, true, archived, err),
                    "Desktop client fetch_library(archived) failed: " + err);
            require(archived.items.size() == 1U && archived.items.front().pack_id == pack_b_id,
                    "Expected pack_b_id in archived library via desktop client");

            require(client.restore_library_pack(creator_id, pack_b_id, mut, err),
                    "Desktop client restore_library_pack failed: " + err);
            require(!mut.is_archived, "Expected is_archived=false after restore");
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

        std::cout << "[PASS] Pass 7C Acceptance Gate (e2e_pass7c_library_ownership)\n"
                  << "  Auto-library on creator publish               = verified\n"
                  << "  GET /packs ownership flags (is_owned/creator) = verified\n"
                  << "  POST /library/:id/delete + ?archived=true     = verified\n"
                  << "  POST /library/:id/restore + active /library   = verified\n"
                  << "  Desktop client + Web Storefront               = verified\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "[FAIL] e2e_pass7c_library_ownership: " << ex.what() << '\n';
        return 1;
    }
}
