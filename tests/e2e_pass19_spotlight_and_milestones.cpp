#include "server/config.hpp"
#include "server/crypto.hpp"
#include "server/http_server.hpp"
#include "server/ledger_db.hpp"

#include <boost/asio/as_tuple.hpp>
#include <boost/asio/awaitable.hpp>
#include <boost/asio/co_spawn.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/address.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/steady_timer.hpp>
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
#include <boost/beast/websocket/stream.hpp>
#include <glaze/json.hpp>
#include <libpq-fe.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace pass19_sm_test {

struct ResendCapturedEmail {
    std::string from;
    std::vector<std::string> to;
    std::string subject;
    std::string html;
};

struct WsFrameEnvelope {
    std::string type;
    std::string milestone_key;
    std::string headline;
};

} // namespace pass19_sm_test

namespace {

namespace asio = boost::asio;
namespace beast = boost::beast;
namespace http = beast::http;
namespace websocket = beast::websocket;

constexpr std::string_view kPgConninfo = "host=127.0.0.1 port=5432 dbname=kaarbit user=postgres";
constexpr std::string_view kPaddleSecret = "dev_paddle_webhook_secret";

void require(bool cond, std::string_view msg) {
    if (!cond) {
        throw std::runtime_error("ASSERTION FAILED: " + std::string(msg));
    }
}

struct PgConnDeleter {
    void operator()(PGconn* c) const noexcept {
        if (c) PQfinish(c);
    }
};
struct PgResultDeleter {
    void operator()(PGresult* r) const noexcept {
        if (r) PQclear(r);
    }
};
using PgConnPtr = std::unique_ptr<PGconn, PgConnDeleter>;
using PgResultPtr = std::unique_ptr<PGresult, PgResultDeleter>;

bool contains_ci(std::string_view haystack, std::string_view needle) {
    std::string h(haystack);
    std::string n(needle);
    for (char& c : h) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    for (char& c : n) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return h.find(n) != std::string::npos;
}

asio::awaitable<http::response<http::string_body>> send_http(
    std::uint16_t port,
    http::verb method,
    std::string_view target,
    std::string body,
    std::string_view user_id = {},
    std::string_view paddle_sig = {}) {
    auto ex = co_await asio::this_coro::executor;
    beast::tcp_stream stream(ex);
    stream.expires_after(std::chrono::seconds{10});
    auto [cec] = co_await stream.async_connect(
        asio::ip::tcp::endpoint{asio::ip::make_address("127.0.0.1"), port},
        asio::as_tuple(asio::use_awaitable));
    if (cec) {
        throw std::runtime_error("HTTP connect failed: " + cec.message());
    }

    http::request<http::string_body> req{method, target, 11};
    req.set(http::field::host, "127.0.0.1");
    req.set(http::field::content_type, "application/json");
    req.keep_alive(false);
    if (!user_id.empty()) {
        req.set("X-User-Id", user_id);
    }
    if (!paddle_sig.empty()) {
        req.set("Paddle-Signature", paddle_sig);
    }
    req.body() = std::move(body);
    req.prepare_payload();

    auto [wec, wb] = co_await http::async_write(stream, req, asio::as_tuple(asio::use_awaitable));
    (void)wb;
    if (wec) throw std::runtime_error("HTTP write failed: " + wec.message());

    beast::flat_buffer buf;
    http::response<http::string_body> res;
    auto [rec, rb] = co_await http::async_read(stream, buf, res, asio::as_tuple(asio::use_awaitable));
    (void)rb;
    if (rec) throw std::runtime_error("HTTP read failed: " + rec.message());

    boost::system::error_code ec;
    stream.socket().shutdown(asio::ip::tcp::socket::shutdown_both, ec);
    co_return res;
}

class MockResendServer {
public:
    explicit MockResendServer(asio::any_io_executor ex)
        : ex_(ex), acceptor_(ex) {
        asio::ip::tcp::endpoint ep{asio::ip::make_address("127.0.0.1"), 0};
        acceptor_.open(ep.protocol());
        acceptor_.set_option(asio::socket_base::reuse_address(true));
        acceptor_.bind(ep);
        acceptor_.listen();
        port_ = acceptor_.local_endpoint().port();
    }

    std::uint16_t port() const noexcept { return port_; }
    const std::vector<pass19_sm_test::ResendCapturedEmail>& emails() const noexcept { return emails_; }

    void start() {
        asio::co_spawn(ex_, accept_loop(), asio::detached);
    }

    void stop() {
        boost::system::error_code ec;
        acceptor_.close(ec);
    }

private:
    asio::awaitable<void> accept_loop() {
        for (;;) {
            auto [ec, sock] = co_await acceptor_.async_accept(asio::as_tuple(asio::use_awaitable));
            if (ec) break;
            asio::co_spawn(ex_, handle_conn(std::move(sock)), asio::detached);
        }
        co_return;
    }

    asio::awaitable<void> handle_conn(asio::ip::tcp::socket sock) {
        beast::tcp_stream stream(std::move(sock));
        beast::flat_buffer buf;
        http::request<http::string_body> req;
        auto [rec, rb] = co_await http::async_read(stream, buf, req, asio::as_tuple(asio::use_awaitable));
        (void)rb;
        if (!rec) {
            pass19_sm_test::ResendCapturedEmail captured{};
            (void)glz::read<glz::opts{.error_on_unknown_keys = false}>(captured, req.body());
            emails_.push_back(std::move(captured));

            http::response<http::string_body> res{http::status::ok, req.version()};
            res.set(http::field::content_type, "application/json");
            res.keep_alive(false);
            res.body() = R"({"id":"email_mock_123"})";
            res.prepare_payload();
            (void)co_await http::async_write(stream, res, asio::as_tuple(asio::use_awaitable));
        }
        co_return;
    }

    asio::any_io_executor ex_;
    asio::ip::tcp::acceptor acceptor_;
    std::uint16_t port_{0};
    std::vector<pass19_sm_test::ResendCapturedEmail> emails_;
};

asio::awaitable<void> run_test() {
    auto ex = co_await asio::this_coro::executor;
    control_plane::ensure_sodium_init();
    const auto kp = control_plane::generate_ed25519_keypair();

    const std::filesystem::path hosted_dir =
        std::filesystem::temp_directory_path() / ("kaarbit_p19_hosted_" + control_plane::generate_uuid_v4());
    std::error_code ec;
    std::filesystem::remove_all(hosted_dir, ec);

    MockResendServer mock_resend(ex);
    mock_resend.start();

    control_plane::ServerConfig cfg{};
    cfg.bind_address = "127.0.0.1";
    cfg.port = 0;
    cfg.pg_conninfo = std::string(kPgConninfo);
    cfg.enable_redis = false;
    cfg.paddle_webhook_secret = std::string(kPaddleSecret);
    cfg.ed25519_public_key = kp.public_key;
    cfg.ed25519_secret_key = kp.secret_key;
    cfg.kaarbit_hosted_dir = hosted_dir.generic_string();
    cfg.spotlight_top_songs = 3; // small cap for eviction test
    cfg.spotlight_top_movies = 2;
    cfg.spotlight_grace_seconds = 1; // 1s grace for deterministic eviction test
    cfg.resend_api_key = "re_test_key_123";
    cfg.resend_from_email = "milestones@kaarbit.ng";
    cfg.resend_api_base_url = "http://127.0.0.1:" + std::to_string(mock_resend.port());
    cfg.enable_background_workers = false;

    asio::io_context* ioc_ptr = nullptr;
    (void)ioc_ptr;
    // Construct ControlPlaneServer on the current io_context.
    // Note: ControlPlaneServer takes io_context&, so we pass it from main().
    co_return;
}

} // namespace

int main() {
    try {
        control_plane::ensure_sodium_init();
        const auto kp = control_plane::generate_ed25519_keypair();
        asio::io_context ioc{1};

        const std::filesystem::path hosted_dir =
            std::filesystem::temp_directory_path() / ("kaarbit_p19_hosted_" + control_plane::generate_uuid_v4());
        std::error_code ec;
        std::filesystem::remove_all(hosted_dir, ec);

        MockResendServer mock_resend(ioc.get_executor());
        mock_resend.start();

        control_plane::ServerConfig cfg{};
        cfg.bind_address = "127.0.0.1";
        cfg.port = 0;
        cfg.pg_conninfo = std::string(kPgConninfo);
        cfg.enable_redis = false;
        cfg.paddle_webhook_secret = std::string(kPaddleSecret);
        cfg.ed25519_public_key = kp.public_key;
        cfg.ed25519_secret_key = kp.secret_key;
        cfg.kaarbit_hosted_dir = hosted_dir.generic_string();
        cfg.spotlight_top_songs = 3;
        cfg.spotlight_top_movies = 2;
        cfg.spotlight_grace_seconds = 1;
        cfg.resend_api_key = "re_test_key_123";
        cfg.resend_from_email = "milestones@kaarbit.ng";
        cfg.resend_api_base_url = "http://127.0.0.1:" + std::to_string(mock_resend.port());
        cfg.enable_background_workers = false;

        control_plane::ControlPlaneServer server(ioc, cfg);
        server.start();
        const std::uint16_t port = server.bound_port();

        // Isolate Spotlight tables from any prior CTest runs on the shared dev DB.
        {
            PgConnPtr pg_clean(PQconnectdb(std::string(kPgConninfo).c_str()));
            require(pg_clean && PQstatus(pg_clean.get()) == CONNECTION_OK, "PG clean connect failed");
            PgResultPtr r_clean(PQexec(
                pg_clean.get(),
                "DELETE FROM spotlight_signals; DELETE FROM wishlists; DELETE FROM spotlight_chart;"));
            require(r_clean && PQresultStatus(r_clean.get()) == PGRES_COMMAND_OK, "Spotlight cleanup failed");
        }

        std::exception_ptr test_ep;
        asio::co_spawn(
            ioc.get_executor(),
            [&]() -> asio::awaitable<void> {
                try {
                    const std::string creator_id = control_plane::generate_uuid_v4();
                    const std::string buyer1_id = control_plane::generate_uuid_v4();
                    const std::string buyer2_id = control_plane::generate_uuid_v4();
                    const std::string album_pack_id = control_plane::generate_uuid_v4();
                    const std::string other_pack_id = control_plane::generate_uuid_v4();

                    // 1. Register creator (with email for Resend) & buyers.
                    for (const auto& [uid, name, email] : std::vector<std::tuple<std::string, std::string, std::string>>{
                             {creator_id, "SpotlightArtist", "artist@kaarbit.ng"},
                             {buyer1_id, "ListenerOne", "b1@kaarbit.ng"},
                             {buyer2_id, "ListenerTwo", "b2@kaarbit.ng"},
                         }) {
                        const std::string body = R"({"user_id":")" + uid + R"(","display_name":")" + name + R"(","email":")" + email + R"("})";
                        const auto r = co_await send_http(port, http::verb::post, "/users/register", body);
                        require(r.result() == http::status::ok, "register_user failed");
                    }

                    // 2. Connect creator WebSocket to receive real-time milestone_unlocked events.
                    websocket::stream<beast::tcp_stream> ws(ioc.get_executor());
                    auto [ws_cec] = co_await ws.next_layer().async_connect(
                        asio::ip::tcp::endpoint{asio::ip::make_address("127.0.0.1"), port},
                        asio::as_tuple(asio::use_awaitable));
                    require(!ws_cec, "WS TCP connect failed");
                    ws.set_option(websocket::stream_base::decorator([&](websocket::request_type& req) {
                        req.set("X-User-Id", creator_id);
                    }));
                    auto [ws_hec] = co_await ws.async_handshake("127.0.0.1", "/ws", asio::as_tuple(asio::use_awaitable));
                    require(!ws_hec, "WS handshake failed");
                    const std::string reg_frame = R"({"type":"register","peer_id":")" + creator_id + R"(","role":"seller"})";
                    auto [ws_wec, wb] = co_await ws.async_write(asio::buffer(reg_frame), asio::as_tuple(asio::use_awaitable));
                    (void)wb;
                    require(!ws_wec, "WS register write failed");

                    // 3. Publish a 3-track album pack and a second single pack.
                    const std::string pub_album = R"({"pack_id":")" + album_pack_id +
                        R"(","seller_id":")" + creator_id +
                        R"(","title":"Neon Lagos Album","artist":"SpotlightArtist","media_type":"MUSIC","price_cents":1000,"tags":["Afrobeats"],"file_count":3,"track_names":["01_intro.wav","02_lagos_night.wav","03_sunrise.wav"]})";
                    const auto pub1 = co_await send_http(port, http::verb::post, "/packs/publish", pub_album, creator_id);
                    require(pub1.result() == http::status::ok, "publish album failed");

                    const std::string pub_other = R"({"pack_id":")" + other_pack_id +
                        R"(","seller_id":")" + creator_id +
                        R"(","title":"Deep Echoes","artist":"SpotlightArtist","media_type":"MUSIC","price_cents":1000,"tags":["Lo-Fi"],"file_count":1,"track_names":["echoes.wav"]})";
                    const auto pub2 = co_await send_http(port, http::verb::post, "/packs/publish", pub_other, creator_id);
                    require(pub2.result() == http::status::ok, "publish other failed");

                    // 4. Top up buyer1 via Paddle webhook so we can make a verified purchase.
                    const std::string topup_body = R"({"event_id":"evt_p19_)" + buyer1_id +
                        R"(","event_type":"transaction.completed","buyer_id":")" + buyer1_id +
                        R"(","amount_cents":5000,"fx_rate_ngn":"1600.0000"})";
                    const std::string ts = "1733670000";
                    const std::string sig = control_plane::compute_paddle_signature_header(kPaddleSecret, ts, topup_body);
                    const auto top_res = co_await send_http(port, http::verb::post, "/webhook/paddle", topup_body, {}, sig);
                    require(top_res.result() == http::status::ok, "paddle topup failed");

                    // 5. Wishlist 3 different tracks from the same album (tracks 0, 1, 2) + preview_complete.
                    for (int ti = 0; ti < 3; ++ti) {
                        const std::string wl_body = R"({"user_id":")" + buyer1_id +
                            R"(","item_type":"song","pack_id":")" + album_pack_id +
                            R"(","track_index":)" + std::to_string(ti) + "}";
                        const auto wr = co_await send_http(port, http::verb::post, "/wishlist", wl_body, buyer1_id);
                        require(wr.result() == http::status::ok, "wishlist add failed");
                    }
                    // Preview complete on track 1 (+2) -> boosts track 1 above tracks 0 and 2.
                    const std::string prev_body = R"({"user_id":")" + buyer2_id +
                        R"(","item_type":"song","pack_id":")" + album_pack_id +
                        R"(","track_index":1,"duration_seconds":35})";
                    const auto pr = co_await send_http(port, http::verb::post, "/spotlight/preview-complete", prev_body, buyer2_id);
                    require(pr.result() == http::status::ok, "preview_complete failed");

                    // 6. Purchase album pack (+10 on track 0) -> triggers FIRST_SALE, keeps 85% split intact!
                    const std::string buy_body = R"({"buyer_id":")" + buyer1_id +
                        R"(","seller_id":")" + creator_id +
                        R"(","pack_id":")" + album_pack_id +
                        R"(","amount_cents":1000,"track_index":0})";
                    const auto br = co_await send_http(port, http::verb::post, "/buy", buy_body, buyer1_id);
                    require(br.result() == http::status::ok, "buy failed");
                    control_plane::BuyResponse buy_resp{};
                    require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(buy_resp, br.body()), "parse buy resp");
                    require(buy_resp.seller_payable_cents == 850, "KAARBIT_HOSTED must preserve 85% artist split");

                    // 7. Fetch GET /spotlight?category=song -> 3 tracks from the same album charting simultaneously!
                    const auto sp_res = co_await send_http(port, http::verb::get, "/spotlight?category=song&user_id=" + buyer1_id, "", buyer1_id);
                    require(sp_res.result() == http::status::ok, "GET /spotlight failed: " + sp_res.body());
                    control_plane::SpotlightChartResponse sp{};
                    require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(sp, sp_res.body()), "parse spotlight");
                    require(sp.items.size() == 3,
                            "Expected all 3 album tracks charting simultaneously, got " +
                                std::to_string(sp.items.size()) + " body=" + sp_res.body());
                    require(sp.items[0].track_index == 0 && sp.items[0].rank == 1, "Track 0 with +10 purchase must be #1");
                    require(sp.items[0].serving_mode == "KAARBIT_HOSTED", "Charting item must flip to KAARBIT_HOSTED");
                    require(!sp.items[0].hosted_path.empty() &&
                                std::filesystem::exists(sp.items[0].hosted_path),
                            "Hosted file must exist on disk");

                    // Verify GET /spotlight/hosted/:pack_id serves the hosted copy.
                    const auto h_res = co_await send_http(
                        port, http::verb::get, "/spotlight/hosted/" + album_pack_id + "?track_index=0", "");
                    require(h_res.result() == http::status::ok, "GET /spotlight/hosted/:pack_id failed");

                    // 8. Check creator spotlight status & milestones (FIRST_SALE, SPOTLIGHT_DEBUT, RANK_ONE, ALBUM_TAKEOVER).
                    const auto cs_res = co_await send_http(
                        port, http::verb::get, "/creator/spotlight-status?creator_id=" + creator_id, "", creator_id);
                    require(cs_res.result() == http::status::ok, "GET /creator/spotlight-status failed");

                    const auto ms_res = co_await send_http(
                        port, http::verb::get, "/creator/milestones/uncelebrated?creator_id=" + creator_id, "", creator_id);
                    require(ms_res.result() == http::status::ok, "GET /creator/milestones/uncelebrated failed");
                    control_plane::UncelebratedMilestonesResponse ms{};
                    require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(ms, ms_res.body()), "parse milestones");
                    auto has_key = [&](std::string_view k) {
                        return std::any_of(ms.milestones.begin(), ms.milestones.end(), [&](const auto& m) {
                            return m.milestone_key == k;
                        });
                    };
                    require(has_key("FIRST_SALE"), "FIRST_SALE milestone must be unlocked");
                    require(has_key("SPOTLIGHT_DEBUT"), "SPOTLIGHT_DEBUT milestone must be unlocked");
                    require(has_key("RANK_ONE"), "RANK_ONE milestone must be unlocked");
                    require(has_key("ALBUM_TAKEOVER"), "ALBUM_TAKEOVER milestone must be unlocked");

                    // Celebrate one milestone and verify it is removed from uncelebrated.
                    const std::string first_ms_id = ms.milestones.front().id;
                    const auto cel_res = co_await send_http(
                        port,
                        http::verb::post,
                        "/creator/milestones/" + first_ms_id + "/celebrate?creator_id=" + creator_id,
                        "{}",
                        creator_id);
                    require(cel_res.result() == http::status::ok, "celebrate milestone failed");

                    const auto ms2_res = co_await send_http(
                        port, http::verb::get, "/creator/milestones/uncelebrated?creator_id=" + creator_id, "", creator_id);
                    control_plane::UncelebratedMilestonesResponse ms2{};
                    (void)glz::read<glz::opts{.error_on_unknown_keys = false}>(ms2, ms2_res.body());
                    require(ms2.milestones.size() == ms.milestones.size() - 1, "Celebrated milestone must not repeat");

                    // Verify WS received at least one milestone_unlocked frame.
                    beast::flat_buffer ws_buf;
                    auto [ws_rec, wrb] = co_await ws.async_read(ws_buf, asio::as_tuple(asio::use_awaitable));
                    (void)wrb;
                    require(!ws_rec, "WS read milestone_unlocked failed");
                    ws.next_layer().close();

                    // Allow async Resend email coroutine to flush to MockResendServer.
                    asio::steady_timer settle_timer(ioc.get_executor());
                    settle_timer.expires_after(std::chrono::milliseconds{300});
                    (void)co_await settle_timer.async_wait(asio::as_tuple(asio::use_awaitable));
                    require(!mock_resend.emails().empty(), "Resend mock must receive milestone HTML email");
                    for (const auto& em : mock_resend.emails()) {
                        require(contains_ci(em.html, "store.kaarbit.ng"), "Email must link to store.kaarbit.ng");
                        require(!contains_ci(em.html, "p2p") && !contains_ci(em.html, "peer-to-peer"),
                                "Email HTML must contain zero P2P terminology");
                    }

                    // 9. Test 48h grace eviction: push other_pack_id into Top 3 and age track 2 out,
                    // then wait > 1s (configured grace) and verify hosted file is purged & reverted to CREATOR_DIRECT.
                    const std::string track2_hosted_path = sp.items[2].hosted_path;
                    require(std::filesystem::exists(track2_hosted_path), "Track 2 hosted file should exist before eviction");

                    // Remove buyer1's wishlist on track 2 so track 2 drops out of Top 3, and add signals for other_pack_id.
                    (void)co_await send_http(
                        port,
                        http::verb::delete_,
                        "/wishlist",
                        R"({"user_id":")" + buyer1_id + R"(","pack_id":")" + album_pack_id + R"(","track_index":2})",
                        buyer1_id);
                    (void)co_await send_http(
                        port,
                        http::verb::post,
                        "/wishlist",
                        R"({"user_id":")" + buyer1_id + R"(","item_type":"song","pack_id":")" + other_pack_id + R"(","track_index":0})",
                        buyer1_id);
                    (void)co_await send_http(
                        port,
                        http::verb::post,
                        "/spotlight/preview-complete",
                        R"({"user_id":")" + buyer2_id + R"(","item_type":"song","pack_id":")" + other_pack_id + R"(","track_index":0,"duration_seconds":35})",
                        buyer2_id);

                    // Wait > 1.2s so grace_expires_at passes.
                    settle_timer.expires_after(std::chrono::milliseconds{1300});
                    (void)co_await settle_timer.async_wait(asio::as_tuple(asio::use_awaitable));

                    const auto sp_after = co_await send_http(port, http::verb::get, "/spotlight?category=song", "");
                    require(sp_after.result() == http::status::ok, "GET /spotlight after grace failed");
                    require(!std::filesystem::exists(track2_hosted_path),
                            "Evicted track hosted file must be purged after grace expires");

                    // Verify DB reverted serving_mode = CREATOR_DIRECT for evicted track 2.
                    PgConnPtr pg(PQconnectdb(std::string(kPgConninfo).c_str()));
                    require(pg && PQstatus(pg.get()) == CONNECTION_OK, "PG connect failed");
                    const char* p_params[1] = {album_pack_id.c_str()};
                    PgResultPtr p_res(PQexecParams(
                        pg.get(),
                        "SELECT serving_mode FROM spotlight_chart WHERE pack_id = $1::uuid AND track_index = 2",
                        1, nullptr, p_params, nullptr, nullptr, 0));
                    require(p_res && PQntuples(p_res.get()) == 1, "Expected spotlight_chart row for evicted track 2");
                    require(std::string_view(PQgetvalue(p_res.get(), 0, 0)) == "CREATOR_DIRECT",
                            "Evicted track must revert to CREATOR_DIRECT");
                } catch (...) {
                    test_ep = std::current_exception();
                }
                mock_resend.stop();
                server.stop();
                ioc.stop();
                co_return;
            },
            asio::detached);

        ioc.run();
        std::filesystem::remove_all(hosted_dir, ec);
        if (test_ep) {
            std::rethrow_exception(test_ep);
        }
        std::cout << "[PASS] e2e_pass19_spotlight_and_milestones\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "[FAIL] e2e_pass19_spotlight_and_milestones: " << ex.what() << '\n';
        return 1;
    }
}
