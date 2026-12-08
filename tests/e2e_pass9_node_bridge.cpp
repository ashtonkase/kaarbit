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

namespace pass9_test_dto {

struct NodeStatusView {
    bool ok{false};
    bool configured{false};
    std::string peer_id;
    bool store_open{false};
    bool relay_enabled{false};
    std::size_t mounted_packs_count{0};
    desktop::PullProgressState pull_progress{};
};

struct WatermarkView {
    bool checked{false};
    bool verified{false};
    std::string file_path;
    std::string receipt_id;
    std::string detail;
};

struct PullEventView {
    std::string type;
    desktop::PullProgressState pull_progress{};
};

} // namespace pass9_test_dto

namespace {

using namespace pass9_test_dto;

namespace asio = boost::asio;
namespace beast = boost::beast;
namespace http = beast::http;
namespace websocket = beast::websocket;
using tcp = asio::ip::tcp;

constexpr const char* kPgConninfo = "host=127.0.0.1 port=5432 dbname=kaarbit user=postgres";
constexpr const char* kPaddleSecret = "test_paddle_secret_pass9";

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

void generate_pcm16_wav(const std::filesystem::path& wav_path, std::uint32_t num_frames = 44100U) {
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
        const auto s = static_cast<std::int16_t>(16000.0 * std::sin(kTwoPi * 440.0 * t));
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
    std::string_view paddle_signature = {}) {
    asio::io_context client_ioc{1};
    beast::tcp_stream stream(client_ioc);
    const tcp::endpoint ep{asio::ip::make_address("127.0.0.1"), port};
    stream.expires_after(std::chrono::seconds{30});
    stream.connect(ep);

    http::request<http::string_body> req{method, target, 11};
    req.set(http::field::host, "127.0.0.1");
    req.set(http::field::content_type, "application/json");
    req.keep_alive(false);
    if (!bearer_token.empty()) {
        req.set(http::field::authorization, "Bearer " + std::string(bearer_token));
    }
    if (!paddle_signature.empty()) {
        req.set("Paddle-Signature", paddle_signature);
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

void cleanup_test_db_rows(const std::string& pack_id, const std::string& seller_id, const std::string& buyer_id) {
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
    exec_param("DELETE FROM ledger_entries WHERE account_id IN (SELECT id FROM accounts WHERE owner_id = $1);", buyer_id);
    exec_param("DELETE FROM ledger_entries WHERE account_id IN (SELECT id FROM accounts WHERE owner_id = $1);", seller_id);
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

        // 1. Start Control Plane server on ephemeral localhost port.
        control_plane::ServerConfig srv_cfg{};
        srv_cfg.bind_address = "127.0.0.1";
        srv_cfg.port = 0;
        srv_cfg.pg_conninfo = kPgConninfo;
        srv_cfg.paddle_webhook_secret = kPaddleSecret;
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
                std::string("{\"user_id\":\"") + uid + "\",\"display_name\":\"Pass9 User\"}");
            require(reg.result() == http::status::ok, "Register user failed: " + reg.body());
        }

        temp_root = std::filesystem::temp_directory_path() / ("kaarbit_pass9_test_" + pack_id.substr(0, 8));
        const auto seller_storage = temp_root / "seller_storage";
        const auto seller_dl = temp_root / "seller_dl";
        const auto seller_pack_dir = temp_root / "seller_pack";
        const auto buyer_storage = temp_root / "buyer_storage";
        const auto buyer_dl = temp_root / "buyer_dl";

        generate_pcm16_wav(seller_pack_dir / "track01.wav");

        // 2. Start Seller & Buyer NodeBridgeServer instances on 127.0.0.1:0.
        node_bridge::NodeBridgeConfig seller_cfg{};
        seller_cfg.port = 0;
        seller_cfg.initial_config.server_http_url = cp_url;
        seller_cfg.initial_config.user_id = seller_id;
        seller_cfg.initial_config.user_handle = "Pass9Seller";
        seller_cfg.initial_config.storage_dir = seller_storage;
        seller_cfg.initial_config.download_dir = seller_dl;

        node_bridge::NodeBridgeServer seller_node(seller_cfg);
        std::string node_err;
        require(seller_node.start(node_err), "Seller NodeBridgeServer failed: " + node_err);
        const std::uint16_t seller_port = seller_node.bound_port();
        const std::string seller_token = seller_node.auth_token();

        node_bridge::NodeBridgeConfig buyer_cfg{};
        buyer_cfg.port = 0;
        buyer_cfg.initial_config.server_http_url = cp_url;
        buyer_cfg.initial_config.user_id = buyer_id;
        buyer_cfg.initial_config.user_handle = "Pass9Buyer";
        buyer_cfg.initial_config.storage_dir = buyer_storage;
        buyer_cfg.initial_config.download_dir = buyer_dl;

        node_bridge::NodeBridgeServer buyer_node(buyer_cfg);
        require(buyer_node.start(node_err), "Buyer NodeBridgeServer failed: " + node_err);
        const std::uint16_t buyer_port = buyer_node.bound_port();
        const std::string buyer_token = buyer_node.auth_token();

        // 3. Verify auth enforcement on /node/status.
        const auto unauth_res = send_http_sync(seller_port, http::verb::get, "/node/status", {});
        require(unauth_res.result() == http::status::unauthorized, "Expected 401 for unauthenticated request");

        const auto bad_tok_res = send_http_sync(
            seller_port, http::verb::get, "/node/status", {}, "wrong_token_123");
        require(bad_tok_res.result() == http::status::unauthorized, "Expected 401 for wrong token");

        // 4. Seller mounts pack via POST /node/packs/mount.
        const std::string mount_body =
            std::string("{\"pack_id\":\"") + pack_id + "\"," +
            "\"folder_path\":\"" + seller_pack_dir.generic_string() + "\"," +
            "\"title\":\"Pass 9 Loopback Pack\"," +
            "\"artist\":\"Pass9Seller\"," +
            "\"price_cents\":500," +
            "\"media_type\":\"MUSIC\"," +
            "\"tags\":[\"Electronic\"]}";
        const auto mount_res = send_http_sync(
            seller_port, http::verb::post, "/node/packs/mount", mount_body, seller_token);
        require(mount_res.result() == http::status::ok, "Mount failed: " + mount_res.body());

        // 5. Seller opens store via POST /node/store/open.
        const auto open_res = send_http_sync(
            seller_port, http::verb::post, "/node/store/open", "{}", seller_token);
        require(open_res.result() == http::status::ok, "Store open failed: " + open_res.body());

        NodeStatusView seller_status{};
        require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(seller_status, open_res.body()),
                "Failed to parse seller status");
        require(seller_status.store_open, "Seller store_open should be true");
        require(seller_status.mounted_packs_count == 1U, "Expected 1 mounted pack");
        require(!seller_status.peer_id.empty(), "Seller peer_id should be non-empty");

        // Verify Control Plane /stores/online reflects the seller.
        bool online_seen = false;
        for (int attempt = 0; attempt < 20; ++attempt) {
            const auto online_res = send_http_sync(cp_port, http::verb::get, "/stores/online", {});
            if (online_res.result() == http::status::ok &&
                online_res.body().find(pack_id) != std::string::npos) {
                online_seen = true;
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds{100});
        }
        require(online_seen, "Control Plane /stores/online did not list seller pack");

        // 5b. Pass 20 Guard: deleting a currently mounted pack must be rejected cleanly
        // by both the local NodeBridgeServer and Control Plane without touching source files.
        {
            const auto node_del_res = send_http_sync(
                seller_port,
                http::verb::post,
                "/node/library/" + pack_id + "/delete",
                "{\"remove_local_files\":true}",
                seller_token);
            require(
                node_del_res.result() == http::status::conflict,
                "Expected 409 Conflict when deleting mounted pack via local node, got: " +
                    std::to_string(node_del_res.result_int()) + " body=" + node_del_res.body());
            require(
                std::filesystem::exists(seller_pack_dir / "track01.wav"),
                "Mounted source folder file must never be touched by blocked library delete");

            const auto cp_del_res = send_http_sync(
                cp_port,
                http::verb::post,
                "/library/" + pack_id + "/delete",
                std::string("{\"user_id\":\"") + seller_id + "\"}");
            require(
                cp_del_res.result() == http::status::conflict,
                "Expected 409 Conflict when deleting mounted pack on Control Plane, got: " +
                    std::to_string(cp_del_res.result_int()) + " body=" + cp_del_res.body());
        }

        // 6. Top up Buyer wallet via Paddle webhook on Control Plane.
        const control_plane::PaddleWebhookRequest topup_req{
            .event_id = "evt_p9_" + control_plane::generate_uuid_v4(),
            .event_type = "transaction.completed",
            .buyer_id = buyer_id,
            .amount_cents = 2000,
            .fx_rate_ngn = "1600.0000",
        };
        std::string topup_body;
        (void)glz::write_json(topup_req, topup_body);
        const std::string paddle_sig = control_plane::compute_paddle_signature_header(
            kPaddleSecret, "1700000900", topup_body);
        const auto topup_res = send_http_sync(
            cp_port, http::verb::post, "/webhook/paddle", topup_body, {}, paddle_sig);
        require(topup_res.result() == http::status::ok, "Paddle top-up failed: " + topup_res.body());

        // 7. Connect Buyer WebSocket /node/events to verify live stream + trigger P2P buy & pull.
        asio::io_context ws_ioc{1};
        tcp::resolver ws_resolver(ws_ioc);
        websocket::stream<tcp::socket> ws(ws_ioc);
        asio::connect(ws.next_layer(), ws_resolver.resolve("127.0.0.1", std::to_string(buyer_port)));
        ws.handshake("127.0.0.1", "/node/events?token=" + buyer_token);

        const std::string dl_body =
            std::string("{\"pack_id\":\"") + pack_id + "\"," +
            "\"mode\":\"buy\"," +
            "\"seller_id\":\"" + seller_id + "\"," +
            "\"amount_cents\":500," +
            "\"pack_title\":\"Pass 9 Loopback Pack\"}";
        const auto dl_res = send_http_sync(
            buyer_port, http::verb::post, "/node/packs/download", dl_body, buyer_token);
        require(dl_res.result() == http::status::ok, "Download start failed: " + dl_res.body());

        bool ws_saw_success = false;
        desktop::PullProgressState final_pull{};
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{30};
        while (std::chrono::steady_clock::now() < deadline) {
            beast::flat_buffer buf;
            boost::system::error_code ws_ec;
            ws.read(buf, ws_ec);
            if (ws_ec) {
                break;
            }
            const std::string frame = beast::buffers_to_string(buf.data());
            PullEventView ev{};
            if (!glz::read<glz::opts{.error_on_unknown_keys = false}>(ev, frame)) {
                if (ev.pull_progress.succeeded) {
                    ws_saw_success = true;
                    final_pull = ev.pull_progress;
                    break;
                }
                require(!ev.pull_progress.failed,
                        "P2P download failed: " + ev.pull_progress.status_message);
            }
        }
        boost::system::error_code ws_close_ec;
        ws.next_layer().shutdown(tcp::socket::shutdown_both, ws_close_ec);
        ws.next_layer().close(ws_close_ec);

        require(ws_saw_success, "Timed out waiting for P2P pull completion on /node/events");
        require(final_pull.chunks_total > 0U, "Expected chunks_total > 0");
        require(final_pull.chunks_done == final_pull.chunks_total, "Expected chunks_done == chunks_total");

        // 8. Verify downloaded WAV file exists and passes C++ watermark verification via /node/watermark/verify.
        std::filesystem::path downloaded_wav;
        for (const auto& entry : std::filesystem::recursive_directory_iterator(buyer_dl)) {
            if (entry.is_regular_file() && entry.path().extension() == ".wav") {
                downloaded_wav = entry.path();
                break;
            }
        }
        require(!downloaded_wav.empty(), "Downloaded WAV file not found in buyer_dl");

        const std::string wm_body =
            std::string("{\"file_path\":\"") + downloaded_wav.generic_string() + "\"}";
        const auto wm_res = send_http_sync(
            buyer_port, http::verb::post, "/node/watermark/verify", wm_body, buyer_token);
        require(wm_res.result() == http::status::ok, "Watermark verify failed: " + wm_res.body());

        WatermarkView wm_view{};
        require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(wm_view, wm_res.body()),
                "Failed to parse watermark response");
        require(wm_view.checked && wm_view.verified, "Expected watermark verified == true");
        require(wm_view.receipt_id.size() == 36U, "Expected 36-char ReceiptID UUID");

        // 9. Toggle Relay Mode on Buyer node.
        const auto relay_res = send_http_sync(
            buyer_port,
            http::verb::post,
            "/node/relay/toggle",
            "{\"enabled\":true,\"max_upload_kbps\":4000,\"max_cache_gb\":2}",
            buyer_token);
        require(relay_res.result() == http::status::ok, "Relay toggle failed: " + relay_res.body());

        const auto buyer_status_res = send_http_sync(
            buyer_port, http::verb::get, "/node/status", {}, buyer_token);
        require(buyer_status_res.result() == http::status::ok, "Buyer status failed");
        NodeStatusView buyer_status{};
        require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(buyer_status, buyer_status_res.body()),
                "Failed to parse buyer status");
        require(buyer_status.relay_enabled, "Expected relay_enabled == true");

        // 10. Close Seller store.
        const auto close_res = send_http_sync(
            seller_port, http::verb::post, "/node/store/close", "{}", seller_token);
        require(close_res.result() == http::status::ok, "Store close failed");
        NodeStatusView closed_status{};
        require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(closed_status, close_res.body()),
                "Failed to parse closed status");
        require(!closed_status.store_open, "Expected store_open == false");

        buyer_node.stop();
        seller_node.stop();
        server.stop();
        srv_ioc.stop();
        if (srv_thread.joinable()) {
            srv_thread.join();
        }

        cleanup_test_db_rows(pack_id, seller_id, buyer_id);
        if (!temp_root.empty()) {
            std::error_code ec;
            std::filesystem::remove_all(temp_root, ec);
        }

        std::cout << "[PASS] e2e_pass9_node_bridge: loopback HTTP/WS bridge + real P2P transfer + watermark + relay\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "[FAIL] e2e_pass9_node_bridge: " << ex.what() << '\n';
        if (!pack_id.empty()) {
            cleanup_test_db_rows(pack_id, seller_id, buyer_id);
        }
        if (!temp_root.empty()) {
            std::error_code ec;
            std::filesystem::remove_all(temp_root, ec);
        }
        return 1;
    }
}
