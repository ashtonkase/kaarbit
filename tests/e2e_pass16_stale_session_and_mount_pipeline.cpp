#include "node/node_bridge_server.hpp"

#include "server/config.hpp"
#include "server/crypto.hpp"
#include "server/http_server.hpp"

#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/address.hpp>
#include <boost/asio/ip/tcp.hpp>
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
#include <boost/beast/websocket/rfc6455.hpp>
#include <boost/beast/websocket/stream.hpp>
#include <glaze/json.hpp>
#include <libpq-fe.h>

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
#include <thread>
#include <vector>

namespace pass16_test_dto {

struct ErrorView {
    std::string error;
    std::string reason;
    std::string detail;
};

struct WsErrorView {
    std::string type;
    std::string status;
    std::string error;
    std::string reason;
    std::string detail;
};

struct MountedPackManifestView {
    std::string pack_id;
    std::string title;
    std::string artist;
    std::string media_type;
    std::int64_t price_cents{0};
    std::string preview_track_rel_path;
    std::string cover_art_b64;
    std::vector<std::string> tags;
    std::uint32_t file_count{0};
};

struct NodeMountRespView {
    bool ok{false};
    MountedPackManifestView mounted_pack{};
    std::size_t mounted_packs_count{0};
};

struct PackMetaView {
    std::string pack_id;
    std::string seller_id;
    std::string title;
    std::string artist;
    std::string media_type;
    std::int64_t price_cents{0};
    std::uint32_t file_count{0};
    bool seeder_online{false};
};

struct DiscoveryItemView {
    std::string store_id;
    std::string seller_id;
    std::string store_name;
    PackMetaView pack;
};

struct DiscoveryRespView {
    std::vector<DiscoveryItemView> items;
};

struct LiveStoreItemView {
    std::string store_id;
    std::string seller_id;
    std::string store_name;
    std::size_t online_pack_count{0};
    std::string peer_status;
    std::vector<PackMetaView> packs;
};

struct LiveStoresRespView {
    std::vector<LiveStoreItemView> stores;
};

struct StoreDetailRespView {
    bool online{false};
    std::string store_id;
    std::string seller_id;
    std::string store_name;
    std::size_t online_pack_count{0};
    std::string peer_status;
    std::vector<PackMetaView> packs;
};

} // namespace pass16_test_dto

namespace {

using namespace pass16_test_dto;

namespace asio = boost::asio;
namespace beast = boost::beast;
namespace http = beast::http;
namespace websocket = beast::websocket;
using tcp = asio::ip::tcp;

constexpr const char* kPgAdminConninfo = "host=127.0.0.1 port=5432 dbname=postgres user=postgres";
constexpr const char* kAdminKey = "pass16_test_admin_key";

void require(bool condition, std::string_view message) {
    if (!condition) {
        throw std::runtime_error("ASSERTION FAILED: " + std::string(message));
    }
}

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

void generate_pcm16_wav(const std::filesystem::path& wav_path, std::uint32_t num_frames = 22050U) {
    constexpr std::uint32_t kSampleRate = 44100U;
    constexpr std::uint16_t kChannels = 2U;
    constexpr std::uint16_t kBitsPerSample = 16U;
    const std::uint32_t data_bytes = num_frames * kChannels * (kBitsPerSample / 8U);
    const std::uint32_t byte_rate = kSampleRate * kChannels * (kBitsPerSample / 8U);
    constexpr std::uint16_t kBlockAlign = kChannels * (kBitsPerSample / 8U);

    std::filesystem::create_directories(wav_path.parent_path());
    std::ofstream ofs(wav_path, std::ios::binary | std::ios::trunc);
    require(static_cast<bool>(ofs), "Failed to open WAV fixture for write");

    std::array<std::uint8_t, 44> hdr{};
    std::memcpy(hdr.data() + 0, "RIFF", 4);
    write_le32(hdr.data() + 4, 36U + data_bytes);
    std::memcpy(hdr.data() + 8, "WAVE", 4);
    std::memcpy(hdr.data() + 12, "fmt ", 4);
    write_le32(hdr.data() + 16, 16U);
    write_le16(hdr.data() + 20, 1U);
    write_le16(hdr.data() + 22, kChannels);
    write_le32(hdr.data() + 24, kSampleRate);
    write_le32(hdr.data() + 28, byte_rate);
    write_le16(hdr.data() + 32, kBlockAlign);
    write_le16(hdr.data() + 34, kBitsPerSample);
    std::memcpy(hdr.data() + 36, "data", 4);
    write_le32(hdr.data() + 40, data_bytes);
    ofs.write(reinterpret_cast<const char*>(hdr.data()), static_cast<std::streamsize>(hdr.size()));

    constexpr double kTwoPi = 6.28318530717958647692;
    std::vector<std::uint8_t> buf(static_cast<std::size_t>(num_frames) * kBlockAlign);
    for (std::uint32_t i = 0; i < num_frames; ++i) {
        const double t = static_cast<double>(i) / static_cast<double>(kSampleRate);
        const auto s = static_cast<std::int16_t>(14000.0 * std::sin(kTwoPi * 440.0 * t));
        std::uint16_t u = 0;
        std::memcpy(&u, &s, sizeof(u));
        const std::size_t off = static_cast<std::size_t>(i) * 4U;
        write_le16(buf.data() + off + 0U, u);
        write_le16(buf.data() + off + 2U, u);
    }
    ofs.write(reinterpret_cast<const char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
    ofs.flush();
    require(static_cast<bool>(ofs), "Failed to flush WAV fixture");
}

std::string read_text_file(const std::filesystem::path& p) {
    std::ifstream ifs(p, std::ios::binary);
    require(static_cast<bool>(ifs), "Failed to open SQL migration file: " + p.string());
    return std::string((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
}

void exec_sql_checked(PGconn* conn, const std::string& sql, std::string_view label) {
    PGresult* res = PQexec(conn, sql.c_str());
    if (!res) {
        throw std::runtime_error("PGexec returned null for " + std::string(label) + ": " + PQerrorMessage(conn));
    }
    const ExecStatusType st = PQresultStatus(res);
    if (st != PGRES_COMMAND_OK && st != PGRES_TUPLES_OK) {
        const std::string err = PQresultErrorMessage(res);
        PQclear(res);
        throw std::runtime_error("SQL failed (" + std::string(label) + "): " + err);
    }
    PQclear(res);
}

std::int64_t query_count(PGconn* conn, const std::string& sql) {
    PGresult* res = PQexec(conn, sql.c_str());
    require(res != nullptr && PQresultStatus(res) == PGRES_TUPLES_OK && PQntuples(res) == 1,
            "Count query failed: " + sql);
    const std::int64_t v = std::stoll(PQgetvalue(res, 0, 0));
    PQclear(res);
    return v;
}

void create_clean_test_db(const std::string& db_name) {
    PGconn* admin = PQconnectdb(kPgAdminConninfo);
    require(admin != nullptr && PQstatus(admin) == CONNECTION_OK,
            "Failed to connect to postgres admin DB");
    try {
        exec_sql_checked(admin, "CREATE DATABASE " + db_name + ";", "CREATE DATABASE");
    } catch (...) {
        PQfinish(admin);
        throw;
    }
    PQfinish(admin);

    const std::string target_conn = "host=127.0.0.1 port=5432 dbname=" + db_name + " user=postgres";
    PGconn* conn = PQconnectdb(target_conn.c_str());
    require(conn != nullptr && PQstatus(conn) == CONNECTION_OK,
            "Failed to connect to clean test DB " + db_name);

    try {
        const std::filesystem::path sql_dir = std::filesystem::path(KAARBIT_SOURCE_DIR) / "sql";
        static constexpr std::array<const char*, 10> kMigrations = {
            "001_double_entry_ledger.sql",
            "002_seed_system_accounts.sql",
            "003_redownloads_and_invoices.sql",
            "004_media_and_trailers.sql",
            "005_moderation_and_reputation.sql",
            "006_paystack_payments.sql",
            "007_discovery_and_tags.sql",
            "008_series_and_notifications.sql",
            "009_library_entitlements.sql",
            "010_users_and_sessions.sql",
        };
        for (const char* file : kMigrations) {
            exec_sql_checked(conn, read_text_file(sql_dir / file), file);
        }
    } catch (...) {
        PQfinish(conn);
        throw;
    }
    PQfinish(conn);
}

void drop_clean_test_db(const std::string& db_name) {
    if (db_name.empty()) {
        return;
    }
    PGconn* admin = PQconnectdb(kPgAdminConninfo);
    if (!admin || PQstatus(admin) != CONNECTION_OK) {
        if (admin) {
            PQfinish(admin);
        }
        return;
    }
    PGresult* term = PQexec(
        admin,
        ("SELECT pg_terminate_backend(pid) FROM pg_stat_activity WHERE datname = '" +
         db_name + "' AND pid <> pg_backend_pid();")
            .c_str());
    if (term) {
        PQclear(term);
    }
    PGresult* drop = PQexec(admin, ("DROP DATABASE IF EXISTS " + db_name + ";").c_str());
    if (drop) {
        PQclear(drop);
    }
    PQfinish(admin);
}

http::response<http::string_body> send_http_sync(
    std::uint16_t port,
    http::verb method,
    std::string_view target,
    std::string body,
    std::string_view bearer_token = {},
    std::string_view user_id_hdr = {}) {
    asio::io_context client_ioc{1};
    beast::tcp_stream stream(client_ioc);
    const tcp::endpoint ep{asio::ip::make_address("127.0.0.1"), port};
    stream.expires_after(std::chrono::seconds{15});
    stream.connect(ep);

    http::request<http::string_body> req{method, target, 11};
    req.set(http::field::host, "127.0.0.1");
    req.set(http::field::content_type, "application/json");
    req.keep_alive(false);
    if (!bearer_token.empty()) {
        req.set(http::field::authorization, "Bearer " + std::string(bearer_token));
    }
    if (!user_id_hdr.empty()) {
        req.set("X-User-Id", std::string(user_id_hdr));
    }
    req.body() = std::move(body);
    req.prepare_payload();

    http::write(stream, req);

    beast::flat_buffer buffer;
    http::response<http::string_body> res;
    http::read(stream, buffer, res);

    boost::system::error_code ec;
    stream.socket().shutdown(tcp::socket::shutdown_both, ec);
    return res;
}

bool contains_pack(const std::vector<PackMetaView>& packs, std::string_view pid) {
    for (const auto& p : packs) {
        if (p.pack_id == pid) {
            return true;
        }
    }
    return false;
}

bool contains_discovery_pack(const std::vector<DiscoveryItemView>& items, std::string_view pid) {
    for (const auto& it : items) {
        if (it.pack.pack_id == pid) {
            return true;
        }
    }
    return false;
}

} // namespace

int main() {
    std::filesystem::path temp_root;
    std::string clean_db_name;

    try {
        control_plane::ensure_sodium_init();
        const auto kp = control_plane::generate_ed25519_keypair();

        const std::string suffix = control_plane::generate_uuid_v4().substr(0, 8);
        clean_db_name = "kaarbit_pass16_" + suffix;
        create_clean_test_db(clean_db_name);

        const std::string clean_conninfo =
            "host=127.0.0.1 port=5432 dbname=" + clean_db_name + " user=postgres";

        control_plane::ServerConfig srv_cfg{};
        srv_cfg.bind_address = "127.0.0.1";
        srv_cfg.port = 0;
        srv_cfg.pg_conninfo = clean_conninfo;
        srv_cfg.admin_key = kAdminKey;
        srv_cfg.default_fx_rate_ngn = "1600.0000";
        srv_cfg.ed25519_public_key = kp.public_key;
        srv_cfg.ed25519_secret_key = kp.secret_key;
        srv_cfg.enable_redis = false;

        asio::io_context srv_ioc{1};
        control_plane::ControlPlaneServer server(srv_ioc, srv_cfg);
        server.start();
        const std::uint16_t cp_port = server.bound_port();
        require(cp_port != 0, "ControlPlaneServer failed to bind");
        std::thread srv_thread([&]() { srv_ioc.run(); });

        const std::string cp_url = "http://127.0.0.1:" + std::to_string(cp_port);
        const std::string stale_seller_id = control_plane::generate_uuid_v4();
        const std::string fresh_seller_id = control_plane::generate_uuid_v4();
        const std::string buyer_id = control_plane::generate_uuid_v4();
        const std::string stale_pack_id = control_plane::generate_uuid_v4();
        const std::string fresh_pack_id = control_plane::generate_uuid_v4();
        const std::string http_only_pack_id = control_plane::generate_uuid_v4();

        temp_root = std::filesystem::temp_directory_path() / ("kaarbit_pass16_test_" + suffix);
        const auto pack_dir = temp_root / "fresh_pack";
        generate_pcm16_wav(pack_dir / "01_track.wav");
        generate_pcm16_wav(pack_dir / "02_track.wav");

        // =========================================================================
        // Test 1: Stale Session Auto-Rejection (401 session_invalidated) after DB Wipe
        // =========================================================================
        {
            const auto reg_res = send_http_sync(
                cp_port,
                http::verb::post,
                "/auth/register",
                "{\"user_id\":\"" + stale_seller_id + "\",\"display_name\":\"StaleUser\"}",
                stale_seller_id,
                stale_seller_id);
            require(reg_res.result() == http::status::ok, "POST /auth/register failed: " + reg_res.body());

            const auto me_ok = send_http_sync(
                cp_port, http::verb::get, "/me", {}, stale_seller_id, stale_seller_id);
            require(me_ok.result() == http::status::ok, "GET /me before wipe failed: " + me_ok.body());

            // Start kaarbit-node bound to stale_seller_id before DB wipe.
            node_bridge::NodeBridgeConfig stale_cfg{};
            stale_cfg.port = 0;
            stale_cfg.allow_ephemeral_fallback = true;
            stale_cfg.initial_config.server_http_url = cp_url;
            stale_cfg.initial_config.user_id = stale_seller_id;
            stale_cfg.initial_config.user_handle = "StaleUser";
            stale_cfg.initial_config.storage_dir = temp_root / "stale_storage";
            stale_cfg.initial_config.download_dir = temp_root / "stale_dl";

            node_bridge::NodeBridgeServer stale_node(stale_cfg);
            std::string node_err;
            require(stale_node.start(node_err), "Stale node start failed: " + node_err);

            // Simulate DB wipe: TRUNCATE users CASCADE.
            {
                PGconn* c = PQconnectdb(clean_conninfo.c_str());
                require(c != nullptr && PQstatus(c) == CONNECTION_OK, "Connect for TRUNCATE failed");
                exec_sql_checked(c, "TRUNCATE TABLE users CASCADE;", "TRUNCATE users");
                require(query_count(c, "SELECT COUNT(*) FROM users;") == 0, "Expected 0 users");
                PQfinish(c);
            }

            // 1a. GET /me returns 401 session_invalidated.
            {
                const auto me_res = send_http_sync(
                    cp_port, http::verb::get, "/me", {}, stale_seller_id, stale_seller_id);
                require(me_res.result() == http::status::unauthorized,
                        "Expected 401 on GET /me after DB wipe, got " + std::to_string(me_res.result_int()));
                ErrorView ev{};
                require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(ev, me_res.body()), "Parse 401 /me");
                require(ev.error == "session_invalidated" && ev.reason == "user_not_found",
                        "Expected session_invalidated/user_not_found on /me, got: " + me_res.body());
            }

            // 1b. POST /packs/publish returns 401 session_invalidated.
            {
                const std::string pub_body =
                    std::string("{\"pack_id\":\"") + stale_pack_id + "\"," +
                    "\"seller_id\":\"" + stale_seller_id + "\"," +
                    "\"title\":\"Should Reject\"," +
                    "\"artist\":\"StaleUser\"," +
                    "\"media_type\":\"MUSIC\"," +
                    "\"price_cents\":1000," +
                    "\"tags\":[\"Electronic\"]}";
                const auto pub_res = send_http_sync(
                    cp_port, http::verb::post, "/packs/publish", pub_body, stale_seller_id, stale_seller_id);
                require(pub_res.result() == http::status::unauthorized,
                        "Expected 401 on POST /packs/publish after DB wipe, got " +
                            std::to_string(pub_res.result_int()) + " body=" + pub_res.body());
                ErrorView ev{};
                require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(ev, pub_res.body()),
                        "Parse 401 /packs/publish");
                require(ev.error == "session_invalidated" && ev.reason == "user_not_found",
                        "Expected session_invalidated/user_not_found on /packs/publish");
            }

            // 1c. POST /stores/open returns 401 session_invalidated.
            {
                const auto open_res = send_http_sync(
                    cp_port,
                    http::verb::post,
                    "/stores/open",
                    "{\"seller_id\":\"" + stale_seller_id + "\"}",
                    stale_seller_id,
                    stale_seller_id);
                require(open_res.result() == http::status::unauthorized,
                        "Expected 401 on POST /stores/open after DB wipe");
                ErrorView ev{};
                require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(ev, open_res.body()),
                        "Parse 401 /stores/open");
                require(ev.error == "session_invalidated", "Expected session_invalidated on /stores/open");
            }

            // 1d. WS announce_pack returns session_invalidated error frame.
            {
                asio::io_context ws_ioc{1};
                websocket::stream<tcp::socket> ws(ws_ioc);
                ws.next_layer().connect(tcp::endpoint{asio::ip::make_address("127.0.0.1"), cp_port});
                ws.handshake("127.0.0.1", "/ws");
                ws.text(true);
                ws.write(asio::buffer(
                    "{\"type\":\"register\",\"peer_id\":\"" + stale_seller_id + "\",\"role\":\"seller\"}"));
                beast::flat_buffer buf;
                ws.read(buf); // registered ack
                buf.consume(buf.size());

                ws.write(asio::buffer(
                    "{\"type\":\"announce_pack\",\"pack_id\":\"" + stale_pack_id + "\"," +
                    "\"peer_id\":\"" + stale_seller_id + "\",\"seller_id\":\"" + stale_seller_id + "\"," +
                    "\"title\":\"Stale WS Pack\",\"media_type\":\"MUSIC\",\"price_cents\":1000}"));
                ws.read(buf);
                const std::string frame = beast::buffers_to_string(buf.data());
                WsErrorView wev{};
                require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(wev, frame), "Parse WS error");
                require(wev.type == "error" && wev.error == "session_invalidated" && wev.reason == "user_not_found",
                        "Expected WS session_invalidated error frame, got: " + frame);
                boost::system::error_code ec;
                ws.close(websocket::close_code::normal, ec);
            }

            // 1e. kaarbit-node /node/packs/mount surfaces 401 session_invalidated (never swallows error).
            {
                const std::string mount_body =
                    std::string("{\"pack_id\":\"") + stale_pack_id + "\"," +
                    "\"folder_path\":\"" + pack_dir.generic_string() + "\"," +
                    "\"title\":\"Node Stale Reject\"," +
                    "\"artist\":\"StaleUser\"," +
                    "\"price_cents\":1500," +
                    "\"media_type\":\"MUSIC\"," +
                    "\"tags\":[\"Electronic\"]}";
                const auto mount_res = send_http_sync(
                    stale_node.bound_port(),
                    http::verb::post,
                    "/node/packs/mount",
                    mount_body,
                    stale_node.auth_token());
                require(mount_res.result() == http::status::unauthorized,
                        "Expected 401 from /node/packs/mount on stale session, got " +
                            std::to_string(mount_res.result_int()) + " body=" + mount_res.body());
                ErrorView ev{};
                require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(ev, mount_res.body()),
                        "Parse node 401");
                require(ev.error == "session_invalidated", "Expected session_invalidated from node");
            }

            // 1f. POST /node/reset clears node identity cleanly.
            {
                const auto reset_res = send_http_sync(
                    stale_node.bound_port(),
                    http::verb::post,
                    "/node/reset",
                    "{}",
                    stale_node.auth_token());
                require(reset_res.result() == http::status::ok, "POST /node/reset failed");
            }

            stale_node.stop();
        }

        // =========================================================================
        // Test 2: Fresh User -> OPEN STORE -> Mount Pack -> DB -> /catalog & /stores/:id/packs
        // =========================================================================
        {
            require(
                send_http_sync(
                    cp_port,
                    http::verb::post,
                    "/auth/register",
                    "{\"user_id\":\"" + fresh_seller_id + "\",\"display_name\":\"FreshStudio\"}",
                    fresh_seller_id,
                    fresh_seller_id)
                        .result() == http::status::ok,
                "Register fresh seller failed");
            require(
                send_http_sync(
                    cp_port,
                    http::verb::post,
                    "/auth/register",
                    "{\"user_id\":\"" + buyer_id + "\",\"display_name\":\"FreshBuyer\"}",
                    buyer_id,
                    buyer_id)
                        .result() == http::status::ok,
                "Register fresh buyer failed");

            node_bridge::NodeBridgeConfig seller_cfg{};
            seller_cfg.port = 0;
            seller_cfg.allow_ephemeral_fallback = true;
            seller_cfg.initial_config.server_http_url = cp_url;
            seller_cfg.initial_config.user_id = fresh_seller_id;
            seller_cfg.initial_config.user_handle = "FreshStudio";
            seller_cfg.initial_config.storage_dir = temp_root / "fresh_storage";
            seller_cfg.initial_config.download_dir = temp_root / "fresh_dl";

            node_bridge::NodeBridgeServer seller_node(seller_cfg);
            std::string node_err;
            require(seller_node.start(node_err), "Fresh seller node failed: " + node_err);

            const auto open_res = send_http_sync(
                seller_node.bound_port(),
                http::verb::post,
                "/node/store/open",
                "{}",
                seller_node.auth_token());
            require(open_res.result() == http::status::ok, "Fresh OPEN STORE failed: " + open_res.body());

            // Mount pack with empty optional metadata (no cover art, no series, no ratings).
            const std::string mount_body =
                std::string("{\"pack_id\":\"") + fresh_pack_id + "\"," +
                "\"folder_path\":\"" + pack_dir.generic_string() + "\"," +
                "\"title\":\"Pass16 Fresh Drop\"," +
                "\"artist\":\"FreshStudio\"," +
                "\"price_cents\":1800," +
                "\"media_type\":\"MUSIC\"," +
                "\"tags\":[\"Afrobeats\",\"Electronic\"]}";
            const auto mount_res = send_http_sync(
                seller_node.bound_port(),
                http::verb::post,
                "/node/packs/mount",
                mount_body,
                seller_node.auth_token());
            require(mount_res.result() == http::status::ok, "Fresh Mount Pack failed: " + mount_res.body());

            NodeMountRespView mresp{};
            require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(mresp, mount_res.body()),
                    "Parse /node/packs/mount response");
            require(mresp.ok && mresp.mounted_pack.pack_id == fresh_pack_id, "Manifest pack_id mismatch");
            require(mresp.mounted_pack.title == "Pass16 Fresh Drop", "Manifest title mismatch");
            require(mresp.mounted_pack.artist == "FreshStudio", "Manifest artist mismatch");
            require(mresp.mounted_pack.price_cents == 1800, "Manifest price_cents mismatch");
            require(mresp.mounted_pack.file_count == 2U, "Manifest file_count mismatch");
            require(mresp.mounted_pack.media_type == "MUSIC", "Manifest media_type mismatch");
            require(!mresp.mounted_pack.preview_track_rel_path.empty(), "Manifest preview_track_rel_path empty");
            require(mresp.mounted_pack.tags.size() == 2U, "Manifest tags mismatch");

            // Assert row exists in PostgreSQL pack_listings with full manifest columns.
            {
                PGconn* c = PQconnectdb(clean_conninfo.c_str());
                require(c != nullptr && PQstatus(c) == CONNECTION_OK, "Reconnect DB for check failed");
                const auto db_cnt = query_count(
                    c,
                    "SELECT COUNT(*) FROM pack_listings "
                    "WHERE pack_id = '" + fresh_pack_id + "'::uuid "
                    "  AND seller_id = '" + fresh_seller_id + "'::uuid "
                    "  AND file_count = 2 "
                    "  AND is_mounted = TRUE;");
                PQfinish(c);
                require(db_cnt == 1, "Pack not persisted in PostgreSQL pack_listings with full manifest");
            }

            // Publish an additional HTTP-only pack directly via POST /packs/publish (not via WS announce_pack)
            // to prove DB-to-UI hydration returns DB packs in GET /catalog and GET /stores/:seller_id/packs.
            {
                const std::string pub_http_body =
                    std::string("{\"pack_id\":\"") + http_only_pack_id + "\"," +
                    "\"seller_id\":\"" + fresh_seller_id + "\"," +
                    "\"title\":\"HTTP Hydrated Pack\"," +
                    "\"artist\":\"FreshStudio\"," +
                    "\"media_type\":\"MUSIC\"," +
                    "\"price_cents\":1200," +
                    "\"tags\":[\"Lo-Fi\"]}";
                const auto pub_http_res = send_http_sync(
                    cp_port,
                    http::verb::post,
                    "/packs/publish",
                    pub_http_body,
                    fresh_seller_id,
                    fresh_seller_id);
                require(pub_http_res.result() == http::status::ok,
                        "HTTP-only POST /packs/publish failed: " + pub_http_res.body());
            }

            const auto cat_res = send_http_sync(
                cp_port, http::verb::get, "/catalog?buyer_id=" + buyer_id, {});
            const auto live_res = send_http_sync(
                cp_port, http::verb::get, "/stores/live?buyer_id=" + buyer_id, {});
            const auto sf_packs_res = send_http_sync(
                cp_port, http::verb::get, "/stores/" + fresh_seller_id + "/packs?buyer_id=" + buyer_id, {});

            require(cat_res.result() == http::status::ok, "GET /catalog failed");
            require(live_res.result() == http::status::ok, "GET /stores/live failed");
            require(sf_packs_res.result() == http::status::ok, "GET /stores/:seller_id/packs failed");

            DiscoveryRespView cat_v{};
            LiveStoresRespView live_v{};
            StoreDetailRespView sf_v{};
            require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(cat_v, cat_res.body()), "Parse /catalog");
            require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(live_v, live_res.body()), "Parse /stores/live");
            require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(sf_v, sf_packs_res.body()),
                    "Parse /stores/:seller_id/packs");

            require(contains_discovery_pack(cat_v.items, fresh_pack_id),
                    "GET /catalog missing mounted pack");
            require(contains_discovery_pack(cat_v.items, http_only_pack_id),
                    "GET /catalog missing DB-hydrated pack");
            require(live_v.stores.size() == 1U && contains_pack(live_v.stores[0].packs, fresh_pack_id),
                    "GET /stores/live missing mounted pack");
            require(sf_v.online && contains_pack(sf_v.packs, fresh_pack_id) &&
                        contains_pack(sf_v.packs, http_only_pack_id),
                    "GET /stores/:seller_id/packs missing mounted or DB-hydrated pack");

            seller_node.stop();
        }

        server.stop();
        srv_ioc.stop();
        if (srv_thread.joinable()) {
            srv_thread.join();
        }

        drop_clean_test_db(clean_db_name);
        if (!temp_root.empty()) {
            std::error_code ec;
            std::filesystem::remove_all(temp_root, ec);
        }

        std::cout << "[PASS] e2e_pass16_stale_session_and_mount_pipeline: 401 session_invalidated + full mount-to-DB-to-UI pipeline\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "[FAIL] e2e_pass16_stale_session_and_mount_pipeline: " << ex.what() << '\n';
        drop_clean_test_db(clean_db_name);
        if (!temp_root.empty()) {
            std::error_code ec;
            std::filesystem::remove_all(temp_root, ec);
        }
        return 1;
    }
}
