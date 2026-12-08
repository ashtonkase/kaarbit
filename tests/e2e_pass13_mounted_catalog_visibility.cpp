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

namespace pass13_test_dto {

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

} // namespace pass13_test_dto

namespace {

using namespace pass13_test_dto;

namespace asio = boost::asio;
namespace beast = boost::beast;
namespace http = beast::http;
using tcp = asio::ip::tcp;

constexpr const char* kPgConninfo = "host=127.0.0.1 port=5432 dbname=kaarbit user=postgres";
constexpr const char* kAdminKey = "pass13_test_admin_key";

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

void cleanup_test_db_rows(
    const std::string& pack_a,
    const std::string& pack_b,
    const std::string& seller_id) {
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
    exec_param("DELETE FROM user_library_state WHERE pack_id = $1;", pack_a);
    exec_param("DELETE FROM user_library_state WHERE pack_id = $1;", pack_b);
    exec_param("DELETE FROM pack_catalog WHERE pack_id = $1;", pack_a);
    exec_param("DELETE FROM pack_catalog WHERE pack_id = $1;", pack_b);
    exec_param("DELETE FROM pack_catalog WHERE seller_id = $1;", seller_id);
    PQfinish(conn);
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
    std::string pack_a;
    std::string pack_b;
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

        const std::string cp_url = "http://127.0.0.1:" + std::to_string(cp_port);
        seller_id = control_plane::generate_uuid_v4();
        buyer_id = control_plane::generate_uuid_v4();
        pack_a = control_plane::generate_uuid_v4();
        pack_b = control_plane::generate_uuid_v4();

        for (const auto& uid : {seller_id, buyer_id}) {
            const auto reg = send_http_sync(
                cp_port, http::verb::post, "/auth/register",
                std::string("{\"user_id\":\"") + uid + "\",\"display_name\":\"Pass13 User\"}");
            require(reg.result() == http::status::ok, "Register user failed: " + reg.body());
        }

        temp_root = std::filesystem::temp_directory_path() / ("kaarbit_pass13_test_" + pack_a.substr(0, 8));
        const auto seller_storage = temp_root / "seller_storage";
        const auto seller_dl = temp_root / "seller_dl";
        const auto pack_a_dir = temp_root / "pack_a";
        const auto pack_b_dir = temp_root / "pack_b";
        const auto buyer_storage = temp_root / "buyer_storage";
        const auto buyer_dl = temp_root / "buyer_dl";

        generate_pcm16_wav(pack_a_dir / "01_intro.wav");
        generate_pcm16_wav(pack_a_dir / "02_chorus.wav");
        generate_pcm16_wav(pack_b_dir / "01_bonus.wav");

        node_bridge::NodeBridgeConfig seller_cfg{};
        seller_cfg.port = 0;
        seller_cfg.allow_ephemeral_fallback = true;
        seller_cfg.initial_config.server_http_url = cp_url;
        seller_cfg.initial_config.user_id = seller_id;
        seller_cfg.initial_config.user_handle = "StudioP13";
        seller_cfg.initial_config.storage_dir = seller_storage;
        seller_cfg.initial_config.download_dir = seller_dl;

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
        buyer_cfg.initial_config.user_handle = "BuyerP13";
        buyer_cfg.initial_config.storage_dir = buyer_storage;
        buyer_cfg.initial_config.download_dir = buyer_dl;

        node_bridge::NodeBridgeServer buyer_node(buyer_cfg);
        require(buyer_node.start(node_err), "Buyer NodeBridgeServer failed: " + node_err);

        // Scenario A: Seller mounts Album A BEFORE opening store, then opens store.
        const std::string mount_a_body =
            std::string("{\"pack_id\":\"") + pack_a + "\"," +
            "\"folder_path\":\"" + pack_a_dir.generic_string() + "\"," +
            "\"title\":\"Oldest Young Man\"," +
            "\"artist\":\"2Baba\"," +
            "\"price_cents\":1800," +
            "\"media_type\":\"MUSIC\"," +
            "\"tags\":[\"Afrobeats\"]}";
        const auto mount_a_res = send_http_sync(
            seller_port, http::verb::post, "/node/packs/mount", mount_a_body, seller_token);
        require(mount_a_res.result() == http::status::ok, "Mount A failed: " + mount_a_res.body());

        const auto open_res = send_http_sync(
            seller_port, http::verb::post, "/node/store/open", "{}", seller_token);
        require(open_res.result() == http::status::ok, "Open store failed: " + open_res.body());

        // Poll until Discover + Live Stores + Storefront Packs all reflect Pack A.
        bool scenario_a_ok = false;
        for (int i = 0; i < 30; ++i) {
            const auto cat_res = send_http_sync(
                cp_port, http::verb::get, "/catalog?buyer_id=" + buyer_id, {});
            const auto live_res = send_http_sync(
                cp_port, http::verb::get, "/stores/live?buyer_id=" + buyer_id, {});
            const auto sf_res = send_http_sync(
                cp_port, http::verb::get, "/stores/" + seller_id + "/packs?buyer_id=" + buyer_id, {});
            const auto cat_seller_res = send_http_sync(
                cp_port, http::verb::get, "/catalog?seller_id=" + seller_id + "&buyer_id=" + buyer_id, {});

            if (cat_res.result() == http::status::ok &&
                live_res.result() == http::status::ok &&
                sf_res.result() == http::status::ok &&
                cat_seller_res.result() == http::status::ok) {
                DiscoveryRespView cat_v{};
                LiveStoresRespView live_v{};
                StoreDetailRespView sf_v{};
                DiscoveryRespView cat_seller_v{};
                if (!glz::read<glz::opts{.error_on_unknown_keys = false}>(cat_v, cat_res.body()) &&
                    !glz::read<glz::opts{.error_on_unknown_keys = false}>(live_v, live_res.body()) &&
                    !glz::read<glz::opts{.error_on_unknown_keys = false}>(sf_v, sf_res.body()) &&
                    !glz::read<glz::opts{.error_on_unknown_keys = false}>(cat_seller_v, cat_seller_res.body()) &&
                    contains_discovery_pack(cat_v.items, pack_a) &&
                    contains_discovery_pack(cat_seller_v.items, pack_a) &&
                    live_v.stores.size() == 1U &&
                    live_v.stores[0].online_pack_count == 1U &&
                    contains_pack(live_v.stores[0].packs, pack_a) &&
                    sf_v.online &&
                    sf_v.online_pack_count == 1U &&
                    contains_pack(sf_v.packs, pack_a)) {
                    require(sf_v.packs[0].title == "Oldest Young Man", "Pack A title mismatch");
                    require(sf_v.packs[0].artist == "2Baba", "Pack A artist mismatch");
                    require(sf_v.packs[0].price_cents == 1800, "Pack A price mismatch");
                    require(sf_v.packs[0].file_count == 2U, "Pack A file_count expected 2");
                    scenario_a_ok = true;
                    break;
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds{100});
        }
        require(scenario_a_ok, "Scenario A failed: mounted pack before OPEN STORE missing in Discover or Storefront");

        // Scenario B: Seller mounts Pack B while store is ALREADY open -> both A and B visible.
        const std::string mount_b_body =
            std::string("{\"pack_id\":\"") + pack_b + "\"," +
            "\"folder_path\":\"" + pack_b_dir.generic_string() + "\"," +
            "\"title\":\"Afrobeats Volume 1\"," +
            "\"artist\":\"StudioP13\"," +
            "\"price_cents\":1200," +
            "\"media_type\":\"MUSIC\"," +
            "\"tags\":[\"Afrobeats\"]}";
        const auto mount_b_res = send_http_sync(
            seller_port, http::verb::post, "/node/packs/mount", mount_b_body, seller_token);
        require(mount_b_res.result() == http::status::ok, "Mount B failed: " + mount_b_res.body());

        bool scenario_b_ok = false;
        for (int i = 0; i < 30; ++i) {
            const auto cat_res = send_http_sync(
                cp_port, http::verb::get, "/catalog?buyer_id=" + buyer_id, {});
            const auto sf_res = send_http_sync(
                cp_port, http::verb::get, "/stores/" + seller_id + "/packs?buyer_id=" + buyer_id, {});
            if (cat_res.result() == http::status::ok && sf_res.result() == http::status::ok) {
                DiscoveryRespView cat_v{};
                StoreDetailRespView sf_v{};
                if (!glz::read<glz::opts{.error_on_unknown_keys = false}>(cat_v, cat_res.body()) &&
                    !glz::read<glz::opts{.error_on_unknown_keys = false}>(sf_v, sf_res.body()) &&
                    contains_discovery_pack(cat_v.items, pack_a) &&
                    contains_discovery_pack(cat_v.items, pack_b) &&
                    sf_v.online_pack_count == 2U &&
                    contains_pack(sf_v.packs, pack_a) &&
                    contains_pack(sf_v.packs, pack_b)) {
                    scenario_b_ok = true;
                    break;
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds{100});
        }
        require(scenario_b_ok, "Scenario B failed: Pack B missing in Discover or Storefront");

        // Scenario C: Unmount Pack A -> disappears from Discover & Storefront while Pack B remains.
        const auto unm_a = send_http_sync(
            seller_port, http::verb::post, "/node/packs/unmount",
            std::string("{\"pack_id\":\"") + pack_a + "\"}", seller_token);
        require(unm_a.result() == http::status::ok, "Unmount A failed: " + unm_a.body());

        bool scenario_c1_ok = false;
        for (int i = 0; i < 30; ++i) {
            const auto cat_res = send_http_sync(
                cp_port, http::verb::get, "/catalog?buyer_id=" + buyer_id, {});
            const auto sf_res = send_http_sync(
                cp_port, http::verb::get, "/stores/" + seller_id + "/packs?buyer_id=" + buyer_id, {});
            if (cat_res.result() == http::status::ok && sf_res.result() == http::status::ok) {
                DiscoveryRespView cat_v{};
                StoreDetailRespView sf_v{};
                if (!glz::read<glz::opts{.error_on_unknown_keys = false}>(cat_v, cat_res.body()) &&
                    !glz::read<glz::opts{.error_on_unknown_keys = false}>(sf_v, sf_res.body()) &&
                    !contains_discovery_pack(cat_v.items, pack_a) &&
                    contains_discovery_pack(cat_v.items, pack_b) &&
                    sf_v.online &&
                    sf_v.online_pack_count == 1U &&
                    !contains_pack(sf_v.packs, pack_a) &&
                    contains_pack(sf_v.packs, pack_b)) {
                    scenario_c1_ok = true;
                    break;
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds{100});
        }
        require(scenario_c1_ok, "Scenario C1 failed: Pack A still visible or Pack B missing after unmount A");

        // Unmount Pack B -> both gone, store remains online with 0 packs.
        const auto unm_b = send_http_sync(
            seller_port, http::verb::post, "/node/packs/unmount",
            std::string("{\"pack_id\":\"") + pack_b + "\"}", seller_token);
        require(unm_b.result() == http::status::ok, "Unmount B failed: " + unm_b.body());

        bool scenario_c2_ok = false;
        for (int i = 0; i < 30; ++i) {
            const auto cat_res = send_http_sync(
                cp_port, http::verb::get, "/catalog?buyer_id=" + buyer_id, {});
            const auto live_res = send_http_sync(cp_port, http::verb::get, "/stores/live", {});
            const auto sf_res = send_http_sync(
                cp_port, http::verb::get, "/stores/" + seller_id + "/packs", {});
            if (cat_res.result() == http::status::ok &&
                live_res.result() == http::status::ok &&
                sf_res.result() == http::status::ok) {
                DiscoveryRespView cat_v{};
                LiveStoresRespView live_v{};
                StoreDetailRespView sf_v{};
                if (!glz::read<glz::opts{.error_on_unknown_keys = false}>(cat_v, cat_res.body()) &&
                    !glz::read<glz::opts{.error_on_unknown_keys = false}>(live_v, live_res.body()) &&
                    !glz::read<glz::opts{.error_on_unknown_keys = false}>(sf_v, sf_res.body()) &&
                    cat_v.items.empty() &&
                    live_v.stores.size() == 1U &&
                    live_v.stores[0].online_pack_count == 0U &&
                    sf_v.online &&
                    sf_v.online_pack_count == 0U &&
                    sf_v.packs.empty()) {
                    scenario_c2_ok = true;
                    break;
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds{100});
        }
        require(scenario_c2_ok, "Scenario C2 failed: Storefront/Discover not cleared or store closed after unmount B");

        buyer_node.stop();
        seller_node.stop();
        server.stop();
        srv_ioc.stop();
        if (srv_thread.joinable()) {
            srv_thread.join();
        }

        cleanup_test_db_rows(pack_a, pack_b, seller_id);
        if (!temp_root.empty()) {
            std::error_code ec;
            std::filesystem::remove_all(temp_root, ec);
        }

        std::cout << "[PASS] e2e_pass13_mounted_catalog_visibility: Discover + Storefront + /stores/:id/packs + unmount\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "[FAIL] e2e_pass13_mounted_catalog_visibility: " << ex.what() << '\n';
        cleanup_test_db_rows(pack_a, pack_b, seller_id);
        if (!temp_root.empty()) {
            std::error_code ec;
            std::filesystem::remove_all(temp_root, ec);
        }
        return 1;
    }
}
