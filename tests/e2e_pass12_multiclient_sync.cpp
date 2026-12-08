#include "node/node_bridge_server.hpp"

#include "server/config.hpp"
#include "server/crypto.hpp"
#include "server/http_server.hpp"

#include <boost/asio/connect.hpp>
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
#include <system_error>
#include <thread>
#include <vector>

namespace pass12_test_dto {

struct TelemetryView {
    std::string status;
    std::uint64_t active_ws_connections{0};
    std::uint64_t active_nodes{0};
    std::uint64_t active_sellers{0};
    std::uint64_t active_buyers{0};
    std::uint64_t online_stores_count{0};
};

struct LiveStorePackView {
    std::string pack_id;
    std::string title;
};

struct LiveStoreItemView {
    std::string store_id;
    std::string seller_id;
    std::string store_name;
    std::size_t online_pack_count{0};
    std::string peer_status;
    std::vector<LiveStorePackView> packs;
};

struct LiveStoresView {
    std::vector<LiveStoreItemView> stores;
};

struct UnmountNodeRespView {
    bool ok{false};
    std::string pack_id;
    bool store_open{false};
    std::size_t mounted_packs_count{0};
};

struct WsEventTypeView {
    std::string type;
    std::string action;
    std::string pack_id;
};

} // namespace pass12_test_dto

namespace {

using namespace pass12_test_dto;

namespace asio = boost::asio;
namespace beast = boost::beast;
namespace http = beast::http;
namespace websocket = beast::websocket;
using tcp = asio::ip::tcp;

constexpr const char* kPgConninfo = "host=127.0.0.1 port=5432 dbname=kaarbit user=postgres";
constexpr const char* kAdminKey = "pass12_test_admin_key";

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

http::response<http::string_body> send_http_sync(
    std::uint16_t port,
    http::verb method,
    std::string_view target,
    std::string body,
    std::string_view bearer_token = {},
    std::string_view admin_key = {}) {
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
    if (!admin_key.empty()) {
        req.set("X-Admin-Key", admin_key);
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

void cleanup_test_db_rows(const std::string& pack_id, const std::string& seller_id) {
    PGconn* conn = PQconnectdb(kPgConninfo);
    if (!conn || PQstatus(conn) != CONNECTION_OK) {
        if (conn) {
            PQfinish(conn);
        }
        return;
    }
    auto exec_param = [&](const char* sql, const std::string& param) {
        const char* values[1] = {param.c_str()};
        PGresult* res = PQexecParams(conn, sql, 1, nullptr, values, nullptr, nullptr, 0);
        if (res) {
            PQclear(res);
        }
    };
    exec_param("DELETE FROM user_library_state WHERE pack_id = $1;", pack_id);
    exec_param("DELETE FROM pack_catalog WHERE pack_id = $1 OR seller_id = $1;", pack_id);
    exec_param("DELETE FROM pack_catalog WHERE seller_id = $1;", seller_id);
    PQfinish(conn);
}

} // namespace

int main() {
    std::filesystem::path temp_root;
    std::string pack_id;
    std::string seller_id;
    std::string buyer_id;

    try {
        control_plane::ensure_sodium_init();
        const auto kp = control_plane::generate_ed25519_keypair();

        // 1. Start Control Plane server with Redis DISABLED (in-memory presence fallback).
        control_plane::ServerConfig srv_cfg{};
        srv_cfg.bind_address = "127.0.0.1";
        srv_cfg.port = 0;
        srv_cfg.pg_conninfo = kPgConninfo;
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
        seller_id = control_plane::generate_uuid_v4();
        buyer_id = control_plane::generate_uuid_v4();
        pack_id = control_plane::generate_uuid_v4();

        for (const auto& uid : {seller_id, buyer_id}) {
            const auto reg = send_http_sync(
                cp_port, http::verb::post, "/auth/register",
                std::string("{\"user_id\":\"") + uid + "\",\"display_name\":\"Pass12 User\"}");
            require(reg.result() == http::status::ok, "Register user failed: " + reg.body());
        }

        temp_root = std::filesystem::temp_directory_path() / ("kaarbit_pass12_test_" + pack_id.substr(0, 8));
        const auto seller_storage = temp_root / "seller_storage";
        const auto seller_dl = temp_root / "seller_dl";
        const auto seller_pack_dir = temp_root / "seller_pack";
        const auto buyer_storage = temp_root / "buyer_storage";
        const auto buyer_dl = temp_root / "buyer_dl";

        generate_pcm16_wav(seller_pack_dir / "track01.wav");

        // 2. Start Seller node on ephemeral port, then attempt Buyer node on the EXACT SAME port
        //    with allow_ephemeral_fallback=true to verify SO_EXCLUSIVEADDRUSE port isolation.
        node_bridge::NodeBridgeConfig seller_cfg{};
        seller_cfg.port = 0;
        seller_cfg.allow_ephemeral_fallback = true;
        seller_cfg.initial_config.server_http_url = cp_url;
        seller_cfg.initial_config.user_id = seller_id;
        seller_cfg.initial_config.user_handle = "StudioA";
        seller_cfg.initial_config.storage_dir = seller_storage;
        seller_cfg.initial_config.download_dir = seller_dl;

        node_bridge::NodeBridgeServer seller_node(seller_cfg);
        std::string node_err;
        require(seller_node.start(node_err), "Seller NodeBridgeServer failed: " + node_err);
        const std::uint16_t seller_port = seller_node.bound_port();
        const std::string seller_token = seller_node.auth_token();
        require(seller_port != 0, "Seller bound_port is 0");

        node_bridge::NodeBridgeConfig buyer_cfg{};
        buyer_cfg.port = seller_port; // Intentionally request occupied port!
        buyer_cfg.allow_ephemeral_fallback = true;
        buyer_cfg.initial_config.server_http_url = cp_url;
        buyer_cfg.initial_config.user_id = buyer_id;
        buyer_cfg.initial_config.user_handle = "ListenerB";
        buyer_cfg.initial_config.storage_dir = buyer_storage;
        buyer_cfg.initial_config.download_dir = buyer_dl;

        node_bridge::NodeBridgeServer buyer_node(buyer_cfg);
        require(buyer_node.start(node_err), "Buyer NodeBridgeServer failed: " + node_err);
        const std::uint16_t buyer_port = buyer_node.bound_port();
        const std::string buyer_token = buyer_node.auth_token();
        require(buyer_port != 0 && buyer_port != seller_port,
                "Buyer node must fall back to a distinct ephemeral port when preferred port is occupied");

        // 3. Verify /admin/telemetry shows 2 distinct active nodes (2 buyers initially).
        auto wait_telemetry = [&](auto predicate, std::string_view desc) -> TelemetryView {
            TelemetryView tv{};
            for (int i = 0; i < 30; ++i) {
                const auto res = send_http_sync(cp_port, http::verb::get, "/admin/telemetry", {}, {}, kAdminKey);
                if (res.result() == http::status::ok &&
                    !glz::read<glz::opts{.error_on_unknown_keys = false}>(tv, res.body()) &&
                    predicate(tv)) {
                    return tv;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds{100});
            }
            throw std::runtime_error(
                "Timed out waiting for telemetry (" + std::string(desc) +
                "): nodes=" + std::to_string(tv.active_nodes) +
                " sellers=" + std::to_string(tv.active_sellers) +
                " buyers=" + std::to_string(tv.active_buyers) +
                " online_stores=" + std::to_string(tv.online_stores_count));
        };

        (void)wait_telemetry(
            [](const TelemetryView& tv) {
                return tv.active_nodes == 2U && tv.active_buyers == 2U && tv.active_sellers == 0U;
            },
            "2 initial buyer nodes");

        // 4. Seller clicks OPEN STORE -> verify role flips to Sellers: 1 | Buyers: 1 | Online Stores: 1!
        const auto open_res = send_http_sync(
            seller_port, http::verb::post, "/node/store/open", "{}", seller_token);
        require(open_res.result() == http::status::ok, "Seller OPEN STORE failed: " + open_res.body());

        (void)wait_telemetry(
            [](const TelemetryView& tv) {
                return tv.active_nodes == 2U && tv.active_sellers == 1U &&
                       tv.active_buyers == 1U && tv.online_stores_count == 1U;
            },
            "1 seller + 1 buyer after OPEN STORE");

        // 5. Connect Buyer's /node/events WebSocket to verify real-time pack_mounted / pack_unmounted push.
        asio::io_context ws_ioc{1};
        tcp::resolver ws_resolver(ws_ioc);
        websocket::stream<tcp::socket> buyer_ws(ws_ioc);
        asio::connect(buyer_ws.next_layer(), ws_resolver.resolve("127.0.0.1", std::to_string(buyer_port)));
        buyer_ws.handshake("127.0.0.1", "/node/events?token=" + buyer_token);

        // 6. Seller mounts a pack while store is ALREADY open.
        const std::string mount_body =
            std::string("{\"pack_id\":\"") + pack_id + "\"," +
            "\"folder_path\":\"" + seller_pack_dir.generic_string() + "\"," +
            "\"title\":\"Pass 12 Live Sync Pack\"," +
            "\"artist\":\"StudioA\"," +
            "\"price_cents\":1200," +
            "\"media_type\":\"MUSIC\"," +
            "\"tags\":[\"Afrobeats\"]}";
        const auto mount_res = send_http_sync(
            seller_port, http::verb::post, "/node/packs/mount", mount_body, seller_token);
        require(mount_res.result() == http::status::ok, "Seller mount failed: " + mount_res.body());

        // 7. Verify Buyer immediately sees Seller's pack in GET /catalog and GET /stores/live!
        bool catalog_saw_pack = false;
        for (int i = 0; i < 20; ++i) {
            const auto cat_res = send_http_sync(
                cp_port, http::verb::get, "/catalog?buyer_id=" + buyer_id, {});
            if (cat_res.result() == http::status::ok &&
                cat_res.body().find(pack_id) != std::string::npos) {
                catalog_saw_pack = true;
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds{100});
        }
        require(catalog_saw_pack, "Buyer GET /catalog did not see Seller's mounted pack");

        const auto live_res_before = send_http_sync(cp_port, http::verb::get, "/stores/live", {});
        require(live_res_before.result() == http::status::ok, "GET /stores/live failed: " + live_res_before.body());
        LiveStoresView live_before{};
        require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(live_before, live_res_before.body()),
                "Failed to parse GET /stores/live");
        require(live_before.stores.size() == 1U, "Expected 1 live store");
        require(live_before.stores[0].seller_id == seller_id, "Live store seller_id mismatch");
        require(live_before.stores[0].online_pack_count == 1U, "Expected online_pack_count == 1");
        require(live_before.stores[0].peer_status == "online", "Expected peer_status == online");

        // Verify Buyer's /node/events received pack_mounted or store_updated broadcast.
        bool saw_mount_event = false;
        for (int i = 0; i < 15; ++i) {
            beast::flat_buffer buf;
            boost::system::error_code ws_ec;
            buyer_ws.read(buf, ws_ec);
            if (ws_ec) {
                break;
            }
            const std::string frame = beast::buffers_to_string(buf.data());
            WsEventTypeView ev{};
            if (!glz::read<glz::opts{.error_on_unknown_keys = false}>(ev, frame)) {
                if ((ev.type == "pack_mounted" || ev.type == "store_updated") && ev.pack_id == pack_id) {
                    saw_mount_event = true;
                    break;
                }
            }
        }
        require(saw_mount_event, "Buyer WS did not receive live pack_mounted/store_updated event");

        // 8. Seller unmounts the pack WITHOUT closing the store.
        const std::string unmount_body = std::string("{\"pack_id\":\"") + pack_id + "\"}";
        const auto unmount_res = send_http_sync(
            seller_port, http::verb::post, "/node/packs/unmount", unmount_body, seller_token);
        require(unmount_res.result() == http::status::ok, "Seller unmount failed: " + unmount_res.body());

        UnmountNodeRespView unmount_view{};
        require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(unmount_view, unmount_res.body()),
                "Failed to parse unmount response");
        require(unmount_view.ok && unmount_view.store_open, "Store must remain OPEN after pack unmount");
        require(unmount_view.mounted_packs_count == 0U, "Expected mounted_packs_count == 0 after unmount");

        // 9. Verify Buyer immediately STOPS seeing the pack in /catalog and /stores/live,
        //    while Seller's store remains OPEN and role remains Seller!
        bool catalog_cleared = false;
        for (int i = 0; i < 20; ++i) {
            const auto cat_res = send_http_sync(
                cp_port, http::verb::get, "/catalog?buyer_id=" + buyer_id, {});
            if (cat_res.result() == http::status::ok &&
                cat_res.body().find(pack_id) == std::string::npos) {
                catalog_cleared = true;
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds{100});
        }
        require(catalog_cleared, "Buyer GET /catalog still listed pack after Seller unmount");

        const auto live_res_after = send_http_sync(cp_port, http::verb::get, "/stores/live", {});
        require(live_res_after.result() == http::status::ok, "GET /stores/live after unmount failed");
        LiveStoresView live_after{};
        require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(live_after, live_res_after.body()),
                "Failed to parse GET /stores/live after unmount");
        require(live_after.stores.size() == 1U, "Seller store must stay listed in /stores/live after unmount");
        require(live_after.stores[0].online_pack_count == 0U, "Expected online_pack_count == 0 after unmount");

        (void)wait_telemetry(
            [](const TelemetryView& tv) {
                return tv.active_nodes == 2U && tv.active_sellers == 1U &&
                       tv.active_buyers == 1U && tv.online_stores_count == 1U;
            },
            "Seller still online with 1 seller + 1 buyer after pack unmount");

        boost::system::error_code ws_close_ec;
        buyer_ws.next_layer().shutdown(tcp::socket::shutdown_both, ws_close_ec);
        buyer_ws.next_layer().close(ws_close_ec);

        buyer_node.stop();
        seller_node.stop();
        server.stop();
        srv_ioc.stop();
        if (srv_thread.joinable()) {
            srv_thread.join();
        }

        cleanup_test_db_rows(pack_id, seller_id);
        if (!temp_root.empty()) {
            std::error_code ec;
            std::filesystem::remove_all(temp_root, ec);
        }

        std::cout << "[PASS] e2e_pass12_multiclient_sync: exclusive port fallback, Seller/Buyer role flip, Redis-off live sync, /stores/live & pack unmount\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "[FAIL] e2e_pass12_multiclient_sync: " << ex.what() << '\n';
        if (!pack_id.empty()) {
            cleanup_test_db_rows(pack_id, seller_id);
        }
        if (!temp_root.empty()) {
            std::error_code ec;
            std::filesystem::remove_all(temp_root, ec);
        }
        return 1;
    }
}
