#include "node/node_bridge_server.hpp"

#include "server/config.hpp"
#include "server/crypto.hpp"
#include "server/http_server.hpp"

#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/address.hpp>
#include <boost/asio/ip/tcp.hpp>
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

namespace pass14_test_dto {

struct PackMetaView {
    std::string pack_id;
    std::string seller_id;
    std::string title;
    std::string artist;
    std::string media_type;
    std::string description;
    std::string preview_track_rel_path;
    std::string trailer_pack_id;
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
    std::vector<PackMetaView> packs;
};

struct LiveStoresRespView {
    std::vector<LiveStoreItemView> stores;
};

struct PullProgressView {
    bool active{false};
    bool succeeded{false};
    bool failed{false};
    std::uint64_t job_id{0};
    std::string pack_id;
    std::string status_message;
};

struct NodeStatusView {
    PullProgressView pull_progress;
};

struct PullTrailerRespView {
    glz::raw_json receipt_token;
};

} // namespace pass14_test_dto

namespace {

using namespace pass14_test_dto;

namespace asio = boost::asio;
namespace beast = boost::beast;
namespace http = beast::http;
using tcp = asio::ip::tcp;

constexpr const char* kPgConninfo = "host=127.0.0.1 port=5432 dbname=kaarbit user=postgres";
constexpr const char* kAdminKey = "pass14_test_admin_key";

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

void generate_pcm16_wav(
    const std::filesystem::path& wav_path,
    double freq_hz,
    std::uint32_t num_frames = 22050U) {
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
        const auto s = static_cast<std::int16_t>(14000.0 * std::sin(kTwoPi * freq_hz * t));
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

void cleanup_test_db_rows(const std::string& pack_id, const std::string& seller_id) {
    PGconn* conn = PQconnectdb(kPgConninfo);
    if (!conn || PQstatus(conn) != CONNECTION_OK) {
        if (conn) {
            PQfinish(conn);
        }
        return;
    }
    auto exec_param = [&](const char* sql, const std::string& param) {
        if (param.empty()) {
            return;
        }
        const char* values[1] = {param.c_str()};
        PGresult* res = PQexecParams(conn, sql, 1, nullptr, values, nullptr, nullptr, 0);
        if (res) {
            PQclear(res);
        }
    };
    exec_param("DELETE FROM user_library_state WHERE pack_id = $1;", pack_id);
    exec_param("DELETE FROM pack_catalog WHERE pack_id = $1;", pack_id);
    exec_param("DELETE FROM pack_catalog WHERE seller_id = $1;", seller_id);
    PQfinish(conn);
}

std::uint64_t pull_preview_and_verify(
    std::uint16_t cp_port,
    std::uint16_t buyer_port,
    const std::string& buyer_token,
    const std::string& seller_id,
    const std::string& buyer_id,
    const std::string& trailer_pack_id,
    const std::filesystem::path& buyer_dl_dir) {
    const std::string pull_body =
        std::string("{\"buyer_id\":\"") + buyer_id +
        "\",\"seller_id\":\"" + seller_id +
        "\",\"trailer_pack_id\":\"" + trailer_pack_id + "\"}";
    const auto pull_res = send_http_sync(
        cp_port, http::verb::post, "/trailer/pull", pull_body);
    require(pull_res.result() == http::status::ok, "POST /trailer/pull failed: " + pull_res.body());

    PullTrailerRespView pull_v{};
    require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(pull_v, pull_res.body()),
            "Failed to parse /trailers/pull response");
    require(!pull_v.receipt_token.str.empty(), "Missing receipt_token in /trailers/pull");

    const std::string start_body =
        std::string("{\"pack_id\":\"") + trailer_pack_id +
        "\",\"mode\":\"receipt\",\"receipt_token\":" + pull_v.receipt_token.str + "}";
    const auto start_res = send_http_sync(
        buyer_port, http::verb::post, "/node/packs/download", start_body, buyer_token);
    require(start_res.result() == http::status::ok, "POST /node/packs/download failed: " + start_res.body());

    std::uint64_t job_id = 0;
    bool finished = false;
    for (int i = 0; i < 60; ++i) {
        const auto st_res = send_http_sync(
            buyer_port, http::verb::get, "/node/status", {}, buyer_token);
        if (st_res.result() == http::status::ok) {
            NodeStatusView st_v{};
            if (!glz::read<glz::opts{.error_on_unknown_keys = false}>(st_v, st_res.body())) {
                require(!st_v.pull_progress.failed,
                        "Preview P2P pull failed: " + st_v.pull_progress.status_message);
                if (st_v.pull_progress.succeeded &&
                    !st_v.pull_progress.active &&
                    st_v.pull_progress.pack_id == trailer_pack_id) {
                    job_id = st_v.pull_progress.job_id;
                    finished = true;
                    break;
                }
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds{100});
    }
    require(finished, "Timed out waiting for preview P2P pull to finish");

    const auto dl_pack_dir = buyer_dl_dir / trailer_pack_id;
    require(std::filesystem::exists(dl_pack_dir), "Preview download directory missing");
    bool has_file = false;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(dl_pack_dir)) {
        if (entry.is_regular_file() && entry.file_size() > 44U) {
            has_file = true;
            break;
        }
    }
    require(has_file, "Downloaded preview directory has no non-empty media file");
    return job_id;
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
        struct ServerStopGuard {
            control_plane::ControlPlaneServer& srv;
            asio::io_context& ioc;
            std::thread& th;
            ~ServerStopGuard() {
                srv.stop();
                ioc.stop();
                if (th.joinable()) {
                    th.join();
                }
            }
        } srv_guard{server, srv_ioc, srv_thread};

        const std::string cp_url = "http://127.0.0.1:" + std::to_string(cp_port);
        seller_id = control_plane::generate_uuid_v4();
        buyer_id = control_plane::generate_uuid_v4();
        pack_id = control_plane::generate_uuid_v4();

        for (const auto& uid : {seller_id, buyer_id}) {
            const auto reg = send_http_sync(
                cp_port, http::verb::post, "/auth/register",
                std::string("{\"user_id\":\"") + uid + "\",\"display_name\":\"Pass14 User\"}");
            require(reg.result() == http::status::ok, "Register user failed: " + reg.body());
        }

        temp_root = std::filesystem::temp_directory_path() / ("kaarbit_pass14_test_" + pack_id.substr(0, 8));
        const auto pack_dir = temp_root / "pack";
        const auto buyer_dl = temp_root / "buyer_dl";

        generate_pcm16_wav(pack_dir / "01_first.wav", 440.0);
        generate_pcm16_wav(pack_dir / "02_second.wav", 880.0);

        node_bridge::NodeBridgeConfig seller_cfg{};
        seller_cfg.port = 0;
        seller_cfg.allow_ephemeral_fallback = true;
        seller_cfg.initial_config.server_http_url = cp_url;
        seller_cfg.initial_config.user_id = seller_id;
        seller_cfg.initial_config.user_handle = "StudioP14";
        seller_cfg.initial_config.storage_dir = temp_root / "seller_storage";
        seller_cfg.initial_config.download_dir = temp_root / "seller_dl";

        node_bridge::NodeBridgeServer seller_node(seller_cfg);
        std::string node_err;
        require(seller_node.start(node_err), "Seller NodeBridgeServer failed: " + node_err);
        const std::uint16_t seller_port = seller_node.bound_port();
        const std::string seller_token = seller_node.auth_token();

        node_bridge::NodeBridgeConfig buyer_cfg{};
        buyer_cfg.port = 0;
        buyer_cfg.allow_ephemeral_fallback = true;
        buyer_cfg.initial_config.server_http_url = cp_url;
        buyer_cfg.initial_config.user_id = buyer_id;
        buyer_cfg.initial_config.user_handle = "BuyerP14";
        buyer_cfg.initial_config.storage_dir = temp_root / "buyer_storage";
        buyer_cfg.initial_config.download_dir = buyer_dl;

        node_bridge::NodeBridgeServer buyer_node(buyer_cfg);
        require(buyer_node.start(node_err), "Buyer NodeBridgeServer failed: " + node_err);
        const std::uint16_t buyer_port = buyer_node.bound_port();
        const std::string buyer_token = buyer_node.auth_token();

        // 1) Mount pack with Track 2 ("02_second.wav") selected as preview_track_rel_path
        const std::string mount_body =
            std::string("{\"pack_id\":\"") + pack_id + "\"," +
            "\"folder_path\":\"" + pack_dir.generic_string() + "\"," +
            "\"title\":\"Original Release\"," +
            "\"artist\":\"KaarbitArtist\"," +
            "\"price_cents\":1500," +
            "\"media_type\":\"MUSIC\"," +
            "\"description\":\"Initial notes\"," +
            "\"preview_track_rel_path\":\"02_second.wav\"," +
            "\"tags\":[\"Afrobeats\"]}";
        const auto mount_res = send_http_sync(
            seller_port, http::verb::post, "/node/packs/mount", mount_body, seller_token);
        require(mount_res.result() == http::status::ok, "Mount failed: " + mount_res.body());

        const auto open_res = send_http_sync(
            seller_port, http::verb::post, "/node/store/open", "{}", seller_token);
        require(open_res.result() == http::status::ok, "Open store failed: " + open_res.body());

        // 2) Verify /catalog reflects preview_track_rel_path == "02_second.wav" & trailer_pack_id
        std::string first_trailer_id;
        for (int i = 0; i < 30; ++i) {
            const auto cat_res = send_http_sync(
                cp_port, http::verb::get, "/catalog?buyer_id=" + buyer_id, {});
            if (cat_res.result() == http::status::ok) {
                DiscoveryRespView cat_v{};
                if (!glz::read<glz::opts{.error_on_unknown_keys = false}>(cat_v, cat_res.body())) {
                    for (const auto& it : cat_v.items) {
                        if (it.pack.pack_id == pack_id && !it.pack.trailer_pack_id.empty()) {
                            require(it.pack.preview_track_rel_path == "02_second.wav",
                                    "Expected initial preview_track_rel_path == 02_second.wav");
                            require(it.pack.description == "Initial notes",
                                    "Expected initial description");
                            first_trailer_id = it.pack.trailer_pack_id;
                            break;
                        }
                    }
                }
            }
            if (!first_trailer_id.empty()) {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds{100});
        }
        require(!first_trailer_id.empty(), "Initial pack never appeared in /catalog with trailer_pack_id");

        // 3) Buyer pulls preview trailer via P2P, then dismisses download banner via /node/downloads/:id/dismiss
        const std::uint64_t first_job_id = pull_preview_and_verify(
            cp_port, buyer_port, buyer_token, seller_id, buyer_id, first_trailer_id, buyer_dl);
        require(first_job_id > 0U, "Expected non-zero job_id after preview pull");

        const auto dismiss_res = send_http_sync(
            buyer_port,
            http::verb::post,
            "/node/downloads/" + std::to_string(first_job_id) + "/dismiss",
            "{}",
            buyer_token);
        require(dismiss_res.result() == http::status::ok, "Dismiss download failed: " + dismiss_res.body());

        const auto after_dismiss_res = send_http_sync(
            buyer_port, http::verb::get, "/node/status", {}, buyer_token);
        require(after_dismiss_res.result() == http::status::ok, "Status after dismiss failed");
        NodeStatusView after_dismiss_v{};
        require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(after_dismiss_v, after_dismiss_res.body()),
                "Parse status after dismiss failed");
        require(after_dismiss_v.pull_progress.pack_id.empty() && !after_dismiss_v.pull_progress.succeeded,
                "Dismissed download state reappeared in /node/status");

        // 4) Seller updates mounted pack in-place (PUT /node/packs/:id) WITHOUT unmounting or closing store
        const std::string update_body =
            std::string("{\"pack_id\":\"") + pack_id + "\"," +
            "\"title\":\"Updated Release\"," +
            "\"artist\":\"KaarbitArtist\"," +
            "\"price_cents\":2500," +
            "\"description\":\"Updated creator notes\"," +
            "\"preview_track_rel_path\":\"01_first.wav\"," +
            "\"tags\":[\"Synthwave\"]}";
        const auto upd_res = send_http_sync(
            seller_port, http::verb::put, "/node/packs/" + pack_id, update_body, seller_token);
        require(upd_res.result() == http::status::ok, "PUT /node/packs/:id failed: " + upd_res.body());

        // 5) Poll /catalog & /stores/live for updated metadata + new trailer_pack_id
        std::string second_trailer_id;
        for (int i = 0; i < 30; ++i) {
            const auto cat_res = send_http_sync(
                cp_port, http::verb::get, "/catalog?buyer_id=" + buyer_id, {});
            if (cat_res.result() == http::status::ok) {
                DiscoveryRespView cat_v{};
                if (!glz::read<glz::opts{.error_on_unknown_keys = false}>(cat_v, cat_res.body())) {
                    for (const auto& it : cat_v.items) {
                        if (it.pack.pack_id == pack_id &&
                            it.pack.title == "Updated Release" &&
                            it.pack.price_cents == 2500 &&
                            it.pack.preview_track_rel_path == "01_first.wav" &&
                            it.pack.description == "Updated creator notes" &&
                            !it.pack.trailer_pack_id.empty() &&
                            it.pack.trailer_pack_id != first_trailer_id) {
                            second_trailer_id = it.pack.trailer_pack_id;
                            break;
                        }
                    }
                }
            }
            if (!second_trailer_id.empty()) {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds{100});
        }
        require(!second_trailer_id.empty(),
                "Updated pack metadata / rotated trailer_pack_id did not propagate live to /catalog");

        // 6) Buyer pulls the NEW preview trailer via P2P
        (void)pull_preview_and_verify(
            cp_port, buyer_port, buyer_token, seller_id, buyer_id, second_trailer_id, buyer_dl);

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

        std::cout << "[PASS] e2e_pass14_inplace_update_and_preview: preview_track_rel_path + P2P preview pull + dismiss + in-place update\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "[FAIL] e2e_pass14_inplace_update_and_preview: " << ex.what() << '\n';
        cleanup_test_db_rows(pack_id, seller_id);
        if (!temp_root.empty()) {
            std::error_code ec;
            std::filesystem::remove_all(temp_root, ec);
        }
        return 1;
    }
}
