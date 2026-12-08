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

void require(bool condition, std::string_view message) {
    if (!condition) {
        throw std::runtime_error("ASSERTION FAILED: " + std::string(message));
    }
}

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

asio::awaitable<void> run_series_and_notifications_e2e(
    std::uint16_t port,
    const std::string& creator_id,
    const std::string& follower_a,
    const std::string& follower_b) {
    // 1. Creator creates a series via POST /series
    const std::string series_title = "Neon Midnight Chronicles " + control_plane::generate_uuid_v4().substr(0, 6);
    std::string create_body;
    (void)glz::write_json(
        control_plane::CreateSeriesRequest{
            .creator_id = creator_id,
            .title = series_title,
            .description = "Episodic synthwave drops",
            .cover_url = "",
            .media_type = "MUSIC",
        },
        create_body);

    const auto create_res = co_await send_http_request(port, http::verb::post, "/series", create_body);
    require(create_res.result() == http::status::ok, "POST /series failed: " + create_res.body());
    control_plane::CreateSeriesResponse created{};
    require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(created, create_res.body()),
            "Failed to parse POST /series response");
    require(created.status == "created" && !created.series.id.empty(), "Expected created series ID");
    const std::string series_id = created.series.id;

    // 2. Follower A & Follower B follow the series; Follower B then unfollows
    for (const auto& uid : {follower_a, follower_b}) {
        std::string f_body;
        (void)glz::write_json(control_plane::SeriesFollowRequest{.user_id = uid}, f_body);
        const auto f_res = co_await send_http_request(
            port, http::verb::post, "/series/" + series_id + "/follow", f_body);
        require(f_res.result() == http::status::ok, "POST /series/:id/follow failed: " + f_res.body());
        control_plane::SeriesFollowResponse f_parsed{};
        require(!glz::read_json(f_parsed, f_res.body()), "Failed to parse follow response");
        require(f_parsed.is_following, "Expected is_following=true");
    }

    // Idempotent re-follow by Follower A keeps count at 2
    {
        std::string f_body;
        (void)glz::write_json(control_plane::SeriesFollowRequest{.user_id = follower_a}, f_body);
        const auto f_res = co_await send_http_request(
            port, http::verb::post, "/series/" + series_id + "/follow", f_body);
        require(f_res.result() == http::status::ok, "Idempotent follow failed");
        control_plane::SeriesFollowResponse f_parsed{};
        require(!glz::read_json(f_parsed, f_res.body()), "Failed to parse idempotent follow response");
        require(f_parsed.follower_count == 2, "Expected follower_count == 2");
    }

    // Follower B unfollows -> count drops to 1
    {
        std::string uf_body;
        (void)glz::write_json(control_plane::SeriesFollowRequest{.user_id = follower_b}, uf_body);
        const auto uf_res = co_await send_http_request(
            port, http::verb::post, "/series/" + series_id + "/unfollow", uf_body);
        require(uf_res.result() == http::status::ok, "POST /series/:id/unfollow failed: " + uf_res.body());
        control_plane::SeriesFollowResponse uf_parsed{};
        require(!glz::read_json(uf_parsed, uf_res.body()), "Failed to parse unfollow response");
        require(!uf_parsed.is_following && uf_parsed.follower_count == 1,
                "Expected is_following=false and follower_count=1 after unfollow");
    }

    // 3. Creator publishes Episode 1 to the series
    const std::string ep1_id = control_plane::generate_uuid_v4();
    const std::string ep1_title = "Episode 1: Solar Flare";
    std::string pub_body;
    (void)glz::write_json(
        control_plane::PublishPackRequest{
            .pack_id = ep1_id,
            .seller_id = creator_id,
            .title = ep1_title,
            .artist = "KAARBIT Creator",
            .media_type = "MUSIC",
            .is_trailer = false,
            .price_cents = 1200,
            .tags = {"Synthwave", "Electronic"},
            .series_id = series_id,
            .episode_number = 1,
        },
        pub_body);

    const auto pub_res = co_await send_http_request(port, http::verb::post, "/packs/publish", pub_body);
    require(pub_res.result() == http::status::ok, "POST /packs/publish failed: " + pub_res.body());
    control_plane::PublishPackResponse pub_parsed{};
    require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(pub_parsed, pub_res.body()),
            "Failed to parse publish response");
    require(pub_parsed.series_id == series_id && pub_parsed.episode_number == 1,
            "Publish response missing series_id or episode_number");
    require(pub_parsed.notifications_sent == 1,
            "Expected exactly 1 drop notification sent (to Follower A only)");

    // 4. GET /series confirms episode_count=1, follower_count=1, is_following=true for Follower A
    {
        const auto list_res = co_await send_http_request(
            port, http::verb::get, "/series?user_id=" + follower_a);
        require(list_res.result() == http::status::ok, "GET /series failed: " + list_res.body());
        control_plane::SeriesListResponse list_parsed{};
        require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(list_parsed, list_res.body()),
                "Failed to parse GET /series");
        bool found = false;
        for (const auto& s : list_parsed.series) {
            if (s.id == series_id) {
                found = true;
                require(s.episode_count == 1, "Expected episode_count == 1");
                require(s.follower_count == 1, "Expected follower_count == 1");
                require(s.is_following, "Expected is_following == true for Follower A");
                require(s.latest_pack_id == ep1_id, "Expected latest_pack_id == ep1_id");
            }
        }
        require(found, "Created series not returned in GET /series");
    }

    // 5. Follower A receives the unread drop notification; Follower B does not
    std::string notif_id;
    {
        const auto n_res = co_await send_http_request(
            port, http::verb::get, "/notifications?user_id=" + follower_a);
        require(n_res.result() == http::status::ok, "GET /notifications (A) failed: " + n_res.body());
        control_plane::NotificationsListResponse n_parsed{};
        require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(n_parsed, n_res.body()),
                "Failed to parse GET /notifications");
        require(n_parsed.unread_count == 1 && n_parsed.notifications.size() == 1U,
                "Expected 1 unread notification for Follower A");
        const auto& notif = n_parsed.notifications.front();
        require(!notif.is_read, "Expected notification is_read == false");
        require(notif.series_id == series_id && notif.pack_id == ep1_id,
                "Notification series_id/pack_id mismatch");
        require(notif.message.find(series_title) != std::string::npos &&
                    notif.message.find(ep1_title) != std::string::npos,
                "Notification message missing series or pack title: " + notif.message);
        notif_id = notif.id;
    }
    {
        const auto nb_res = co_await send_http_request(
            port, http::verb::get, "/notifications?user_id=" + follower_b);
        require(nb_res.result() == http::status::ok, "GET /notifications (B) failed");
        control_plane::NotificationsListResponse nb_parsed{};
        require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(nb_parsed, nb_res.body()),
                "Failed to parse GET /notifications (B)");
        require(nb_parsed.unread_count == 0 && nb_parsed.notifications.empty(),
                "Expected 0 notifications for unfollowed user B");
    }

    // 6. Mark notification as read via POST /notifications/read
    {
        std::string read_body;
        (void)glz::write_json(
            control_plane::MarkNotificationsReadRequest{
                .user_id = follower_a,
                .notification_id = notif_id,
            },
            read_body);
        const auto r_res = co_await send_http_request(
            port, http::verb::post, "/notifications/read", read_body);
        require(r_res.result() == http::status::ok, "POST /notifications/read failed: " + r_res.body());
        control_plane::MarkNotificationsReadResponse r_parsed{};
        require(!glz::read_json(r_parsed, r_res.body()), "Failed to parse /notifications/read");
        require(r_parsed.marked_count == 1 && r_parsed.unread_count == 0,
                "Expected marked_count == 1 and unread_count == 0");
    }

    // 7. Verify web storefront HTML reflects Pass 7D Blue/Black palette & Series tab
    {
        const auto web_res = co_await send_http_request(port, http::verb::get, "/");
        require(web_res.result() == http::status::ok, "GET / failed");
        require(web_res.body().find("#0B0E14") != std::string::npos, "Web UI missing #0B0E14");
        require(web_res.body().find("#111622") != std::string::npos, "Web UI missing #111622");
        require(web_res.body().find("#2563EB") != std::string::npos, "Web UI missing #2563EB");
        require(web_res.body().find("#F05A28") == std::string::npos, "Web UI must not contain orange #F05A28");
        require(web_res.body().find("data-shelf=\"SERIES\"") != std::string::npos,
                "Web UI missing Series tab");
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
        cfg.ed25519_public_key = kp.public_key;
        cfg.ed25519_secret_key = kp.secret_key;

        asio::io_context ioc{1};
        control_plane::ControlPlaneServer server{ioc, cfg};
        server.start();
        const std::uint16_t port = server.bound_port();

        const std::string creator_id = control_plane::generate_uuid_v4();
        const std::string follower_a = control_plane::generate_uuid_v4();
        const std::string follower_b = control_plane::generate_uuid_v4();

        std::exception_ptr test_err;
        asio::co_spawn(
            ioc.get_executor(),
            [&]() -> asio::awaitable<void> {
                try {
                    for (const auto& uid : {creator_id, follower_a, follower_b}) {
                        require((co_await server.ledger_db().register_user(uid, "Pass7b User", "")).status == control_plane::LedgerStatus::Ok,
                                "Failed to register pass7b user");
                    }
                    co_await run_series_and_notifications_e2e(port, creator_id, follower_a, follower_b);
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
            std::vector<desktop::SeriesEntry> series_list;
            require(client.fetch_series(series_list, err, follower_a),
                    "Desktop client fetch_series failed: " + err);
            require(!series_list.empty(), "Expected non-empty series list on desktop client");

            desktop::NotificationsListApiResponse notif_resp{};
            require(client.fetch_notifications(follower_a, notif_resp, err, false),
                    "Desktop client fetch_notifications failed: " + err);
            require(notif_resp.unread_count == 0 && notif_resp.notifications.size() == 1U,
                    "Expected 1 read notification via desktop client");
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

        std::cout << "[PASS] Pass 7B Acceptance Gate (e2e_pass7b_series_and_notifications)\n"
                  << "  POST/GET /series + Follow/Unfollow           = verified\n"
                  << "  Auto-notify followers on episode publish     = verified\n"
                  << "  GET /notifications + POST /notifications/read= verified\n"
                  << "  Desktop client + Web Storefront Series UI    = verified\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "[FAIL] e2e_pass7b_series_and_notifications: " << ex.what() << '\n';
        return 1;
    }
}
