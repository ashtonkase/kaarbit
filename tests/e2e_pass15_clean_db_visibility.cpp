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
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <vector>

namespace pass15_test_dto {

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

struct NodeEventView {
    std::string type;
    std::string action;
    std::string store_id;
    std::string seller_id;
    std::string pack_id;
};

} // namespace pass15_test_dto

namespace {

using namespace pass15_test_dto;

namespace asio = boost::asio;
namespace beast = boost::beast;
namespace http = beast::http;
namespace websocket = beast::websocket;
using tcp = asio::ip::tcp;

constexpr const char* kPgAdminConninfo = "host=127.0.0.1 port=5432 dbname=postgres user=postgres";
constexpr const char* kAdminKey = "pass15_test_admin_key";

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

        // Verify the fresh DB starts completely empty across catalog/series/ratings/receipts/library.
        require(query_count(conn, "SELECT COUNT(*) FROM pack_listings;") == 0, "Expected 0 rows in pack_listings");
        require(query_count(conn, "SELECT COUNT(*) FROM series;") == 0, "Expected 0 rows in series");
        require(query_count(conn, "SELECT COUNT(*) FROM user_ratings;") == 0, "Expected 0 rows in user_ratings");
        require(query_count(conn, "SELECT COUNT(*) FROM receipts;") == 0, "Expected 0 rows in receipts");
        require(query_count(conn, "SELECT COUNT(*) FROM user_library_entitlements;") == 0,
                "Expected 0 rows in user_library_entitlements");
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
    std::string_view bearer_token = {}) {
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
        clean_db_name = "kaarbit_pass15_clean_" + suffix;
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
        const std::string seller_a_id = control_plane::generate_uuid_v4();
        const std::string seller_b_id = control_plane::generate_uuid_v4();
        const std::string buyer_id = control_plane::generate_uuid_v4();
        const std::string pack_a = control_plane::generate_uuid_v4();
        const std::string pack_b = control_plane::generate_uuid_v4();

        for (const auto& uid : {seller_a_id, seller_b_id, buyer_id}) {
            const auto reg = send_http_sync(
                cp_port, http::verb::post, "/auth/register",
                std::string("{\"user_id\":\"") + uid + "\",\"display_name\":\"Pass15 User\"}");
            require(reg.result() == http::status::ok, "Register user failed: " + reg.body());
        }

        temp_root = std::filesystem::temp_directory_path() / ("kaarbit_pass15_test_" + suffix);
        const auto pack_a_dir = temp_root / "pack_a";
        const auto pack_b_dir = temp_root / "pack_b";
        generate_pcm16_wav(pack_a_dir / "01_sunrise.wav");
        generate_pcm16_wav(pack_a_dir / "02_horizon.wav");
        generate_pcm16_wav(pack_b_dir / "01_midnight.wav");

        node_bridge::NodeBridgeConfig seller_a_cfg{};
        seller_a_cfg.port = 0;
        seller_a_cfg.allow_ephemeral_fallback = true;
        seller_a_cfg.initial_config.server_http_url = cp_url;
        seller_a_cfg.initial_config.user_id = seller_a_id;
        seller_a_cfg.initial_config.user_handle = "StudioA";
        seller_a_cfg.initial_config.storage_dir = temp_root / "seller_a_storage";
        seller_a_cfg.initial_config.download_dir = temp_root / "seller_a_dl";

        node_bridge::NodeBridgeServer seller_a_node(seller_a_cfg);
        std::string node_err;
        require(seller_a_node.start(node_err), "Seller A node failed: " + node_err);

        node_bridge::NodeBridgeConfig seller_b_cfg{};
        seller_b_cfg.port = 0;
        seller_b_cfg.allow_ephemeral_fallback = true;
        seller_b_cfg.initial_config.server_http_url = cp_url;
        seller_b_cfg.initial_config.user_id = seller_b_id;
        seller_b_cfg.initial_config.user_handle = "StudioB";
        seller_b_cfg.initial_config.storage_dir = temp_root / "seller_b_storage";
        seller_b_cfg.initial_config.download_dir = temp_root / "seller_b_dl";

        node_bridge::NodeBridgeServer seller_b_node(seller_b_cfg);
        require(seller_b_node.start(node_err), "Seller B node failed: " + node_err);

        node_bridge::NodeBridgeConfig buyer_cfg{};
        buyer_cfg.port = 0;
        buyer_cfg.allow_ephemeral_fallback = true;
        buyer_cfg.initial_config.server_http_url = cp_url;
        buyer_cfg.initial_config.user_id = buyer_id;
        buyer_cfg.initial_config.user_handle = "BuyerP15";
        buyer_cfg.initial_config.storage_dir = temp_root / "buyer_storage";
        buyer_cfg.initial_config.download_dir = temp_root / "buyer_dl";

        node_bridge::NodeBridgeServer buyer_node(buyer_cfg);
        require(buyer_node.start(node_err), "Buyer node failed: " + node_err);

        // Attach a live WebSocket listener on Buyer's /node/events to verify real-time pack_mounted push.
        std::atomic<bool> ws_stop{false};
        std::mutex ev_mu;
        std::vector<NodeEventView> received_events;
        std::atomic<bool> ws_connected{false};
        std::thread buyer_ws_thread([&]() {
            try {
                asio::io_context ws_ioc{1};
                websocket::stream<tcp::socket> ws(ws_ioc);
                ws.next_layer().connect(tcp::endpoint{
                    asio::ip::make_address("127.0.0.1"), buyer_node.bound_port()});
                ws.set_option(websocket::stream_base::decorator([&](websocket::request_type& req) {
                    req.set(http::field::authorization, "Bearer " + buyer_node.auth_token());
                }));
                ws.handshake("127.0.0.1", "/node/events");
                ws_connected.store(true, std::memory_order_release);

                beast::flat_buffer buf;
                while (!ws_stop.load(std::memory_order_acquire)) {
                    buf.consume(buf.size());
                    boost::system::error_code ec;
                    ws.read(buf, ec);
                    if (ec) {
                        break;
                    }
                    const std::string raw = beast::buffers_to_string(buf.data());
                    NodeEventView ev{};
                    if (!glz::read<glz::opts{.error_on_unknown_keys = false}>(ev, raw)) {
                        std::lock_guard lock(ev_mu);
                        received_events.push_back(std::move(ev));
                    }
                }
            } catch (...) {
            }
        });

        for (int i = 0; i < 40 && !ws_connected.load(std::memory_order_acquire); ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds{25});
        }
        require(ws_connected.load(std::memory_order_acquire), "Buyer /node/events WS failed to connect");

        // =========================================================================
        // Order A: Mount-Before-Open on a completely empty DB
        // =========================================================================
        const std::string mount_a_body =
            std::string("{\"pack_id\":\"") + pack_a + "\"," +
            "\"folder_path\":\"" + pack_a_dir.generic_string() + "\"," +
            "\"title\":\"Clean DB Dawn\"," +
            "\"artist\":\"StudioA\"," +
            "\"price_cents\":1500," +
            "\"media_type\":\"MUSIC\"," +
            "\"tags\":[\"Afrobeats\"]}";
        const auto mount_a_res = send_http_sync(
            seller_a_node.bound_port(),
            http::verb::post,
            "/node/packs/mount",
            mount_a_body,
            seller_a_node.auth_token());
        require(mount_a_res.result() == http::status::ok, "Order A mount failed: " + mount_a_res.body());

        // Wipe pack_listings & user_library_entitlements BEFORE OPEN STORE to prove OPEN STORE
        // re-publishes ALL currently mounted packs from kaarbit-node to PostgreSQL + live registry.
        {
            PGconn* c = PQconnectdb(clean_conninfo.c_str());
            require(c != nullptr && PQstatus(c) == CONNECTION_OK, "Reconnect clean DB failed");
            exec_sql_checked(c, "TRUNCATE TABLE user_library_entitlements, pack_listings CASCADE;", "TRUNCATE");
            require(query_count(c, "SELECT COUNT(*) FROM pack_listings;") == 0, "Expected empty pack_listings");
            PQfinish(c);
        }

        // Now Seller A clicks OPEN STORE.
        const auto open_a_res = send_http_sync(
            seller_a_node.bound_port(),
            http::verb::post,
            "/node/store/open",
            "{}",
            seller_a_node.auth_token());
        require(open_a_res.result() == http::status::ok, "Order A OPEN STORE failed: " + open_a_res.body());

        // Immediate verification (zero polling delay): Buyer sees Pack A in GET /catalog,
        // GET /stores/live, and GET /stores/:id (both /stores/:id and /stores/:id/packs).
        {
            const auto cat_res = send_http_sync(
                cp_port, http::verb::get, "/catalog?buyer_id=" + buyer_id, {});
            const auto live_res = send_http_sync(
                cp_port, http::verb::get, "/stores/live?buyer_id=" + buyer_id, {});
            const auto sf_res = send_http_sync(
                cp_port, http::verb::get, "/stores/" + seller_a_id + "?buyer_id=" + buyer_id, {});
            const auto sf_packs_res = send_http_sync(
                cp_port, http::verb::get, "/stores/" + seller_a_id + "/packs?buyer_id=" + buyer_id, {});

            require(cat_res.result() == http::status::ok, "Order A GET /catalog failed");
            require(live_res.result() == http::status::ok, "Order A GET /stores/live failed");
            require(sf_res.result() == http::status::ok, "Order A GET /stores/:id failed");
            require(sf_packs_res.result() == http::status::ok, "Order A GET /stores/:id/packs failed");

            DiscoveryRespView cat_v{};
            LiveStoresRespView live_v{};
            StoreDetailRespView sf_v{};
            StoreDetailRespView sf_packs_v{};
            require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(cat_v, cat_res.body()), "Parse /catalog");
            require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(live_v, live_res.body()), "Parse /stores/live");
            require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(sf_v, sf_res.body()), "Parse /stores/:id");
            require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(sf_packs_v, sf_packs_res.body()),
                    "Parse /stores/:id/packs");

            require(contains_discovery_pack(cat_v.items, pack_a),
                    "Order A FAILED: Pack A missing immediately in GET /catalog on clean DB");
            require(live_v.stores.size() == 1U && contains_pack(live_v.stores[0].packs, pack_a),
                    "Order A FAILED: Pack A missing immediately in GET /stores/live");
            require(sf_v.online && sf_v.online_pack_count == 1U && contains_pack(sf_v.packs, pack_a),
                    "Order A FAILED: Pack A missing immediately in GET /stores/:id");
            require(sf_packs_v.online && sf_packs_v.online_pack_count == 1U && contains_pack(sf_packs_v.packs, pack_a),
                    "Order A FAILED: Pack A missing immediately in GET /stores/:id/packs");

            // Confirm PostgreSQL pack_listings was repopulated by OPEN STORE.
            PGconn* c = PQconnectdb(clean_conninfo.c_str());
            require(c != nullptr && PQstatus(c) == CONNECTION_OK, "Reconnect clean DB for check A");
            const auto db_cnt = query_count(
                c, "SELECT COUNT(*) FROM pack_listings WHERE pack_id = '" + pack_a + "'::uuid;");
            PQfinish(c);
            require(db_cnt == 1, "Order A FAILED: OPEN STORE did not persist Pack A to PostgreSQL pack_listings");
        }

        // =========================================================================
        // Order B: Open-Before-Mount on a clean DB + real-time WS pack_mounted push
        // =========================================================================
        const auto open_b_res = send_http_sync(
            seller_b_node.bound_port(),
            http::verb::post,
            "/node/store/open",
            "{}",
            seller_b_node.auth_token());
        require(open_b_res.result() == http::status::ok, "Order B OPEN STORE failed: " + open_b_res.body());

        const std::string mount_b_body =
            std::string("{\"pack_id\":\"") + pack_b + "\"," +
            "\"folder_path\":\"" + pack_b_dir.generic_string() + "\"," +
            "\"title\":\"Clean DB Midnight\"," +
            "\"artist\":\"StudioB\"," +
            "\"price_cents\":2000," +
            "\"media_type\":\"MUSIC\"," +
            "\"tags\":[\"Synthwave\"]}";
        const auto mount_b_res = send_http_sync(
            seller_b_node.bound_port(),
            http::verb::post,
            "/node/packs/mount",
            mount_b_body,
            seller_b_node.auth_token());
        require(mount_b_res.result() == http::status::ok, "Order B mount failed: " + mount_b_res.body());

        // Immediate verification: Buyer sees BOTH Pack A and Pack B in GET /catalog and Pack B in Storefront B.
        {
            const auto cat_res = send_http_sync(
                cp_port, http::verb::get, "/catalog?buyer_id=" + buyer_id, {});
            const auto sf_b_res = send_http_sync(
                cp_port, http::verb::get, "/stores/" + seller_b_id + "?buyer_id=" + buyer_id, {});
            require(cat_res.result() == http::status::ok, "Order B GET /catalog failed");
            require(sf_b_res.result() == http::status::ok, "Order B GET /stores/:id failed");

            DiscoveryRespView cat_v{};
            StoreDetailRespView sf_b_v{};
            require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(cat_v, cat_res.body()), "Parse /catalog B");
            require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(sf_b_v, sf_b_res.body()), "Parse /stores/:id B");

            require(contains_discovery_pack(cat_v.items, pack_a), "Order B: Pack A missing in GET /catalog");
            require(contains_discovery_pack(cat_v.items, pack_b), "Order B FAILED: Pack B missing immediately in GET /catalog");
            require(sf_b_v.online && sf_b_v.online_pack_count == 1U && contains_pack(sf_b_v.packs, pack_b),
                    "Order B FAILED: Pack B missing immediately in Storefront B");

            PGconn* c = PQconnectdb(clean_conninfo.c_str());
            require(c != nullptr && PQstatus(c) == CONNECTION_OK, "Reconnect clean DB for check B");
            const auto db_cnt = query_count(
                c, "SELECT COUNT(*) FROM pack_listings WHERE pack_id = '" + pack_b + "'::uuid;");
            PQfinish(c);
            require(db_cnt == 1, "Order B FAILED: Pack B missing in PostgreSQL pack_listings");
        }

        // Verify Buyer's live WS received pack_mounted for BOTH Pack A (from OPEN STORE) and Pack B (from Mount).
        bool saw_pack_a_ws = false;
        bool saw_pack_b_ws = false;
        for (int i = 0; i < 40 && !(saw_pack_a_ws && saw_pack_b_ws); ++i) {
            {
                std::lock_guard lock(ev_mu);
                for (const auto& ev : received_events) {
                    if (ev.type == "pack_mounted" && ev.pack_id == pack_a) {
                        saw_pack_a_ws = true;
                    }
                    if (ev.type == "pack_mounted" && ev.pack_id == pack_b) {
                        saw_pack_b_ws = true;
                    }
                }
            }
            if (!(saw_pack_a_ws && saw_pack_b_ws)) {
                std::this_thread::sleep_for(std::chrono::milliseconds{50});
            }
        }
        require(saw_pack_a_ws, "Buyer WS did not receive live pack_mounted for Pack A (Mount -> Open Store)");
        require(saw_pack_b_ws, "Buyer WS did not receive live pack_mounted for Pack B (Open Store -> Mount)");

        ws_stop.store(true, std::memory_order_release);
        buyer_node.stop();
        if (buyer_ws_thread.joinable()) {
            buyer_ws_thread.join();
        }
        seller_b_node.stop();
        seller_a_node.stop();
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

        std::cout << "[PASS] e2e_pass15_clean_db_visibility: clean empty DB Mount->Open & Open->Mount + live WS pack_mounted\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "[FAIL] e2e_pass15_clean_db_visibility: " << ex.what() << '\n';
        drop_clean_test_db(clean_db_name);
        if (!temp_root.empty()) {
            std::error_code ec;
            std::filesystem::remove_all(temp_root, ec);
        }
        return 1;
    }
}
