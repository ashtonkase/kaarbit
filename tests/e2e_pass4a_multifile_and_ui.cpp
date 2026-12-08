#include "desktop/desktop_controller.hpp"
#include "libcore.h"
#include "server/config.hpp"
#include "server/crypto.hpp"
#include "server/http_server.hpp"

#include <boost/asio/io_context.hpp>
#include <boost/asio/post.hpp>
#include <glaze/json.hpp>

#include <algorithm>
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

namespace {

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

void generate_pcm_wav(
    const std::filesystem::path& path,
    std::uint32_t num_frames,
    double freq_hz) {
    constexpr std::uint32_t kSampleRate = 44100U;
    constexpr std::uint16_t kChannels = 2U;
    constexpr std::uint16_t kBitsPerSample = 16U;
    const std::uint32_t data_bytes = num_frames * kChannels * (kBitsPerSample / 8U);

    std::vector<std::uint8_t> buf(44U + data_bytes, 0U);
    std::memcpy(buf.data(), "RIFF", 4);
    write_le32(buf.data() + 4, 36U + data_bytes);
    std::memcpy(buf.data() + 8, "WAVE", 4);
    std::memcpy(buf.data() + 12, "fmt ", 4);
    write_le32(buf.data() + 16, 16U);
    write_le16(buf.data() + 20, 1U);
    write_le16(buf.data() + 22, kChannels);
    write_le32(buf.data() + 24, kSampleRate);
    write_le32(buf.data() + 28, kSampleRate * kChannels * (kBitsPerSample / 8U));
    write_le16(buf.data() + 32, kChannels * (kBitsPerSample / 8U));
    write_le16(buf.data() + 34, kBitsPerSample);
    std::memcpy(buf.data() + 36, "data", 4);
    write_le32(buf.data() + 40, data_bytes);

    constexpr double kPi = 3.14159265358979323846;
    for (std::uint32_t f = 0; f < num_frames; ++f) {
        const double t = static_cast<double>(f) / static_cast<double>(kSampleRate);
        const double s = std::sin(2.0 * kPi * freq_hz * t);
        const auto sample = static_cast<std::int16_t>(s * 14000.0);
        const auto usample = static_cast<std::uint16_t>(sample);
        const std::size_t off = 44U + static_cast<std::size_t>(f) * 4U;
        write_le16(buf.data() + off, usample);
        write_le16(buf.data() + off + 2U, usample);
    }

    std::filesystem::create_directories(path.parent_path());
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    require(static_cast<bool>(ofs), "Failed to create WAV fixture: " + path.string());
    ofs.write(reinterpret_cast<const char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
    ofs.flush();
    require(static_cast<bool>(ofs), "Failed to flush WAV fixture: " + path.string());
}

bool wait_for_store(
    desktop::DesktopController& buyer_ctrl,
    const std::string& seller_id,
    const std::string& pack_id,
    desktop::OnlineStoreEntry& out_store,
    desktop::OnlinePackEntry& out_pack,
    std::string& out_err) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{4};
    while (std::chrono::steady_clock::now() < deadline) {
        if (buyer_ctrl.refresh_online_stores_now(out_err)) {
            for (const auto& st : buyer_ctrl.online_stores()) {
                if (st.seller_id == seller_id) {
                    for (const auto& pk : st.packs) {
                        if (pk.pack_id == pack_id) {
                            out_store = st;
                            out_pack = pk;
                            return true;
                        }
                    }
                }
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds{80});
    }
    return false;
}

} // namespace

int main() {
    std::filesystem::path temp_root;
    try {
        // 1. Boot Control Plane on ephemeral port
        control_plane::ensure_sodium_init();
        const auto kp = control_plane::generate_ed25519_keypair();

        control_plane::ServerConfig cfg{};
        cfg.bind_address = "127.0.0.1";
        cfg.port = 0;
        cfg.pg_conninfo = "host=127.0.0.1 port=5432 dbname=kaarbit user=postgres";
        cfg.paddle_webhook_secret = "pass4a_test_paddle_secret";
        cfg.default_fx_rate_ngn = "1600.0000";
        cfg.ed25519_public_key = kp.public_key;
        cfg.ed25519_secret_key = kp.secret_key;
        cfg.enable_redis = false;

        boost::asio::io_context ioc{1};
        control_plane::ControlPlaneServer server{ioc, cfg};
        server.start();
        const std::uint16_t port = server.bound_port();
        const std::string http_url = "http://127.0.0.1:" + std::to_string(port);
        std::thread server_thread([&ioc]() { ioc.run(); });

        struct ServerGuard {
            control_plane::ControlPlaneServer& srv;
            boost::asio::io_context& ioc;
            std::thread& th;
            ~ServerGuard() {
                boost::asio::post(ioc, [&]() {
                    srv.stop();
                    ioc.stop();
                });
                if (th.joinable()) {
                    th.join();
                }
            }
        } srv_guard{server, ioc, server_thread};

        // 2. Create 6-track multi-file album fixture (testing natural sort order: 1, 2, 3, 4, 5, 10)
        temp_root = std::filesystem::temp_directory_path() /
                    ("kaarbit_pass4a_" + desktop::DesktopController::generate_uuid_v4());
        const auto album_folder = temp_root / "seller_album_fixture";
        const std::vector<std::string> expected_tracks = {
            "1_intro.wav",
            "2_groove.wav",
            "3_bridge.wav",
            "4_drop.wav",
            "5_break.wav",
            "10_outro.wav",
        };
        std::vector<std::uint64_t> expected_sizes;
        for (std::size_t i = 0; i < expected_tracks.size(); ++i) {
            const auto track_path = album_folder / expected_tracks[i];
            generate_pcm_wav(track_path, 44100U * (2U + static_cast<std::uint32_t>(i % 2U)), 220.0 + 40.0 * static_cast<double>(i));
            expected_sizes.push_back(std::filesystem::file_size(track_path));
        }

        const std::string seller_a_id = desktop::DesktopController::generate_uuid_v4();
        const std::string seller_b_id = desktop::DesktopController::generate_uuid_v4();
        const std::string buyer1_id = desktop::DesktopController::generate_uuid_v4();
        const std::string relay_id = desktop::DesktopController::generate_uuid_v4();
        const std::string buyer2_id = desktop::DesktopController::generate_uuid_v4();
        const std::string buyer3_id = desktop::DesktopController::generate_uuid_v4();
        const std::string pack_a_id = desktop::DesktopController::generate_uuid_v4();
        const std::string pack_b_id = desktop::DesktopController::generate_uuid_v4();

        {
            desktop::ControlPlaneClient reg_client(http_url);
            std::string reg_err;
            for (const auto& uid : {seller_a_id, seller_b_id, buyer1_id, relay_id, buyer2_id, buyer3_id}) {
                require(reg_client.register_user(uid, "Pass4A User", "", reg_err),
                        "Register user failed: " + reg_err);
            }
        }

        const auto buyer1_storage = temp_root / "buyer1_storage";
        const auto buyer1_custom_dl = temp_root / "buyer1_custom_downloads";
        const auto buyer1_state_path = temp_root / "buyer1_profile" / "state.json";

        desktop::DesktopController seller_a_ctrl;
        desktop::DesktopController buyer1_ctrl;
        std::string err;

        require(seller_a_ctrl.connect(
            desktop::DesktopConfig{
                .server_http_url = http_url,
                .user_id = seller_a_id,
                .user_handle = "AlbumArtistA",
                .storage_dir = temp_root / "seller_a_storage",
                .profile_name = "seller_a",
                .state_file_path = temp_root / "seller_a_storage" / "state.json",
            },
            err),
            "Seller A connect failed: " + err);

        require(buyer1_ctrl.connect(
            desktop::DesktopConfig{
                .server_http_url = http_url,
                .user_id = buyer1_id,
                .user_handle = "BuyerOne",
                .storage_dir = buyer1_storage,
                .download_dir = buyer1_custom_dl,
                .profile_name = "buyer1",
                .state_file_path = buyer1_state_path,
            },
            err),
            "Buyer 1 connect failed: " + err);

        require(buyer1_ctrl.simulate_topup(cfg.paddle_webhook_secret, 5000, err),
                "Buyer 1 topup failed: " + err);

        // Seller A mounts 6-track album & opens store
        require(seller_a_ctrl.seller_mount_pack(
            pack_a_id,
            album_folder,
            "Neon Anthology (6 Tracks)",
            "AlbumArtistA",
            1000,
            "Pass 4A 6-track album",
            err),
            "Seller A mount failed: " + err);
        require(seller_a_ctrl.seller_set_store_open(true, err),
                "Seller A store open failed: " + err);

        desktop::OnlineStoreEntry found_store{};
        desktop::OnlinePackEntry found_pack{};
        require(wait_for_store(buyer1_ctrl, seller_a_id, pack_a_id, found_store, found_pack, err),
                "Buyer 1 did not see Seller A live pack");
        require(found_pack.file_count == 6U,
                "Expected file_count == 6, got " + std::to_string(found_pack.file_count));
        require(found_pack.track_names == expected_tracks,
                "Storefront track_names must preserve natural order (1..10)");

        // =====================================================================
        // TEST 1: Multi-File Pack P2P Transfer -> Custom download_dir + Library
        // =====================================================================
        require(buyer1_ctrl.start_buy_and_pull(seller_a_id, pack_a_id, 1000, err, found_pack.title),
                "Buyer 1 start_buy_and_pull failed: " + err);
        require(buyer1_ctrl.wait_for_pull_completion(std::chrono::seconds{30}),
                "Buyer 1 pull timed out");
        const auto pull1 = buyer1_ctrl.pull_progress();
        require(pull1.succeeded && !pull1.failed,
                "Buyer 1 multi-file pull failed: " + pull1.status_message);

        const auto b1_pack_dir = buyer1_custom_dl / pack_a_id;
        for (std::size_t i = 0; i < expected_tracks.size(); ++i) {
            const auto track_file = b1_pack_dir / expected_tracks[i];
            require(std::filesystem::exists(track_file),
                    "Missing unpacked track in custom download_dir: " + track_file.string());
            require(std::filesystem::file_size(track_file) == expected_sizes[i],
                    "Unpacked track size mismatch for " + expected_tracks[i]);
            const auto wm = buyer1_ctrl.verify_watermark(track_file);
            require(wm.checked && wm.verified && wm.receipt_id.size() == 36U,
                    "Missing/invalid watermark on direct multi-file track " + expected_tracks[i]);
            desktop::WavAudioInfo info{};
            require(desktop::AudioPlayer::verify_wav_loadable(track_file, info, err),
                    "miniaudio failed on unpacked track " + expected_tracks[i] + ": " + err);
        }
        require(!std::filesystem::exists(buyer1_custom_dl / ".part" / pack_a_id),
                "Temporary .part directory should be cleaned up after completion");

        // Verify AudioPlayer load + play + seek on track #4
        require(buyer1_ctrl.audio_player().load_file(b1_pack_dir / expected_tracks[3], err),
                "AudioPlayer::load_file failed on track 4: " + err);
        require(buyer1_ctrl.audio_player().play(), "AudioPlayer::play failed on track 4");
        require(buyer1_ctrl.audio_player().seek(0.75F), "AudioPlayer::seek failed on track 4");
        buyer1_ctrl.audio_player().stop();

        const auto b1_tracks = buyer1_ctrl.library_tracks();
        require(b1_tracks.size() == 6U,
                "Expected 6 tracks in Buyer 1 library_tracks(), got " + std::to_string(b1_tracks.size()));
        for (std::size_t i = 0; i < expected_tracks.size(); ++i) {
            require(b1_tracks[i].file_name == expected_tracks[i],
                    "Library track order mismatch at index " + std::to_string(i));
            require(b1_tracks[i].pack_title == "Neon Anthology (6 Tracks)",
                    "Library track pack_title mismatch");
        }

        // =====================================================================
        // TEST 2: Multi-File Opt-In Relay Canonical Transfer
        // =====================================================================
        desktop::DesktopController relay_ctrl;
        const auto relay_dl = temp_root / "relay_downloads";
        require(relay_ctrl.connect(
            desktop::DesktopConfig{
                .server_http_url = http_url,
                .user_id = relay_id,
                .user_handle = "RelayNode",
                .storage_dir = temp_root / "relay_storage",
                .download_dir = relay_dl,
                .profile_name = "relay",
            },
            err),
            "Relay connect failed: " + err);
        require(relay_ctrl.configure_relay(true, 0U, 1U, err), "Relay configure failed: " + err);
        require(relay_ctrl.simulate_topup(cfg.paddle_webhook_secret, 3000, err), "Relay topup failed: " + err);

        require(relay_ctrl.start_buy_and_pull(seller_a_id, pack_a_id, 1000, err, found_pack.title),
                "Relay pull start failed: " + err);
        require(relay_ctrl.wait_for_pull_completion(std::chrono::seconds{30}),
                "Relay pull timed out");
        require(relay_ctrl.pull_progress().succeeded,
                "Relay pull failed: " + relay_ctrl.pull_progress().status_message);
        require(relay_ctrl.library_tracks().size() == 6U,
                "Relay personal library must contain all 6 tracks");

        // Close Seller A so Buyer 2 MUST pull the 6-track bundle from Relay!
        require(seller_a_ctrl.seller_set_store_open(false, err), "Seller A close store failed: " + err);
        std::this_thread::sleep_for(std::chrono::milliseconds{150});

        desktop::DesktopController buyer2_ctrl;
        const auto buyer2_dl = temp_root / "buyer2_downloads";
        require(buyer2_ctrl.connect(
            desktop::DesktopConfig{
                .server_http_url = http_url,
                .user_id = buyer2_id,
                .user_handle = "BuyerTwo",
                .storage_dir = temp_root / "buyer2_storage",
                .download_dir = buyer2_dl,
                .profile_name = "buyer2",
            },
            err),
            "Buyer 2 connect failed: " + err);
        require(buyer2_ctrl.simulate_topup(cfg.paddle_webhook_secret, 3000, err), "Buyer 2 topup failed: " + err);
        require(buyer2_ctrl.start_buy_and_pull(seller_a_id, pack_a_id, 1000, err, found_pack.title),
                "Buyer 2 relay pull start failed: " + err);
        require(buyer2_ctrl.wait_for_pull_completion(std::chrono::seconds{30}),
                "Buyer 2 relay pull timed out");
        require(buyer2_ctrl.pull_progress().succeeded,
                "Buyer 2 relay pull failed: " + buyer2_ctrl.pull_progress().status_message);

        const auto b2_tracks = buyer2_ctrl.library_tracks();
        require(b2_tracks.size() == 6U,
                "Buyer 2 must receive all 6 tracks via Relay, got " + std::to_string(b2_tracks.size()));
        for (const auto& tr : b2_tracks) {
            const auto wm = buyer2_ctrl.verify_watermark(tr.full_path);
            require(wm.checked && wm.verified && wm.receipt_id.size() == 36U,
                    "Buyer 2 relay track must be locally watermarked: " + tr.file_name);
        }

        // =====================================================================
        // TEST 3: download_dir Glaze Persistence + Unwritable Path Error Toast
        // =====================================================================
        buyer1_ctrl.disconnect();
        require(std::filesystem::exists(buyer1_state_path), "Buyer 1 state.json missing");

        desktop::PersistedProfileState loaded_state{};
        require(desktop::DesktopController::load_profile_state(buyer1_state_path, loaded_state, err),
                "load_profile_state failed: " + err);
        require(std::filesystem::path(loaded_state.download_dir) == buyer1_custom_dl,
                "Glaze state.json did not persist download_dir");

        desktop::DesktopController buyer1_reloaded;
        require(buyer1_reloaded.connect(
            desktop::DesktopConfig{
                .server_http_url = http_url,
                .user_id = buyer1_id,
                .user_handle = "BuyerOne",
                .storage_dir = buyer1_storage,
                .profile_name = "buyer1",
                .state_file_path = buyer1_state_path,
            },
            err),
            "Buyer 1 reload connect failed: " + err);
        require(buyer1_reloaded.config().download_dir == buyer1_custom_dl,
                "Reloaded DesktopController did not restore download_dir from state.json");
        require(buyer1_reloaded.library_tracks().size() == 6U,
                "Reloaded DesktopController did not restore all 6 library tracks");

        // Unwritable download_dir (path beneath a regular file) must fail & push error toast
        const auto regular_blocker = temp_root / "not_a_dir.txt";
        {
            std::ofstream bfs(regular_blocker, std::ios::trunc);
            bfs << "blocker";
        }
        std::string bad_dl_err;
        require(!buyer1_reloaded.set_download_dir(regular_blocker / "nested", bad_dl_err),
                "set_download_dir must reject unwritable path");
        const auto toasts = buyer1_reloaded.active_toasts();
        bool saw_error_toast = false;
        for (const auto& t : toasts) {
            if (t.event_type == "error") {
                saw_error_toast = true;
                break;
            }
        }
        require(saw_error_toast, "Unwritable download_dir must trigger an error toast");

        // =====================================================================
        // TEST 4: Upgraded Rating Breakdown & /stores/online Sorting/Filtering
        // =====================================================================
        require(seller_a_ctrl.seller_set_store_open(true, err), "Seller A reopen failed: " + err);

        // Rate Seller A from Buyer 1 (5), Relay (5), Buyer 2 (4) -> Trusted, avg ~ 4.67, 3+ sales
        require(buyer1_reloaded.refresh_sales_and_invoices_now(err), "Buyer 1 invoices refresh failed");
        require(relay_ctrl.refresh_sales_and_invoices_now(err), "Relay invoices refresh failed");
        require(buyer2_ctrl.refresh_sales_and_invoices_now(err), "Buyer 2 invoices refresh failed");

        auto find_purchase_receipt = [](const desktop::DesktopController& ctrl, const std::string& pid) -> std::string {
            for (const auto& inv : ctrl.buyer_invoices().invoices) {
                if (inv.pack_id == pid && inv.event_type == "PACK_PURCHASE") {
                    return inv.receipt_id;
                }
            }
            return {};
        };

        const std::string r_b1 = find_purchase_receipt(buyer1_reloaded, pack_a_id);
        const std::string r_rel = find_purchase_receipt(relay_ctrl, pack_a_id);
        const std::string r_b2 = find_purchase_receipt(buyer2_ctrl, pack_a_id);
        require(!r_b1.empty() && !r_rel.empty() && !r_b2.empty(), "Missing purchase receipts for rating");

        require(buyer1_reloaded.submit_rating(r_b1, 5, "Awesome 6-track pack", err), "Rating 1 failed: " + err);
        require(relay_ctrl.submit_rating(r_rel, 5, "Clean audio", err), "Rating 2 failed: " + err);
        require(buyer2_ctrl.submit_rating(r_b2, 4, "Nice", err), "Rating 3 failed: " + err);

        // Mount & open Seller B (1 sale, 0 ratings -> New Seller, newer timestamp)
        const auto b_folder = temp_root / "seller_b_fixture";
        generate_pcm_wav(b_folder / "single.wav", 44100U, 330.0);

        desktop::DesktopController seller_b_ctrl;
        require(seller_b_ctrl.connect(
            desktop::DesktopConfig{
                .server_http_url = http_url,
                .user_id = seller_b_id,
                .user_handle = "ArtistB",
                .storage_dir = temp_root / "seller_b_storage",
                .profile_name = "seller_b",
            },
            err),
            "Seller B connect failed: " + err);
        require(seller_b_ctrl.seller_mount_pack(
            pack_b_id, b_folder, "Fresh Single", "ArtistB", 500, "New seller track", err),
            "Seller B mount failed: " + err);
        std::this_thread::sleep_for(std::chrono::milliseconds{1100});
        require(seller_b_ctrl.seller_set_store_open(true, err), "Seller B store open failed: " + err);

        desktop::DesktopController buyer3_ctrl;
        require(buyer3_ctrl.connect(
            desktop::DesktopConfig{
                .server_http_url = http_url,
                .user_id = buyer3_id,
                .user_handle = "BuyerThree",
                .storage_dir = temp_root / "buyer3_storage",
                .download_dir = temp_root / "buyer3_downloads",
                .profile_name = "buyer3",
            },
            err),
            "Buyer 3 connect failed: " + err);
        require(buyer3_ctrl.simulate_topup(cfg.paddle_webhook_secret, 2000, err), "Buyer 3 topup failed");
        require(buyer3_ctrl.start_buy_and_pull(seller_b_id, pack_b_id, 500, err, "Fresh Single"),
                "Buyer 3 pull failed");
        require(buyer3_ctrl.wait_for_pull_completion(std::chrono::seconds{20}), "Buyer 3 pull timed out");

        desktop::ControlPlaneClient api(http_url);
        std::vector<desktop::OnlineStoreEntry> top_rated;
        require(api.fetch_online_stores(top_rated, err, {}, {}, "top_rated", false),
                "fetch_online_stores(top_rated) failed: " + err);
        require(top_rated.size() >= 2U, "Expected >= 2 online stores");
        require(top_rated[0].seller_id == seller_a_id, "top_rated must rank Seller A first");
        require(top_rated[0].reputation_tag == "Trusted", "Seller A must be Trusted");
        require(top_rated[0].rating_count == 3, "Seller A rating_count must be 3");
        require(top_rated[0].verified_sales_count == 3,
                "Seller A verified_sales_count must be 3, got " + std::to_string(top_rated[0].verified_sales_count));
        require(std::abs(top_rated[0].avg_rating - 4.67) < 0.05, "Seller A avg_rating mismatch");

        std::vector<desktop::OnlineStoreEntry> most_popular;
        require(api.fetch_online_stores(most_popular, err, {}, {}, "most_popular", false),
                "fetch_online_stores(most_popular) failed: " + err);
        require(most_popular[0].seller_id == seller_a_id && most_popular[0].verified_sales_count == 3,
                "most_popular must rank Seller A first");

        std::vector<desktop::OnlineStoreEntry> newest;
        require(api.fetch_online_stores(newest, err, {}, {}, "newest", false),
                "fetch_online_stores(newest) failed: " + err);
        require(newest[0].seller_id == seller_b_id,
                "newest must rank Seller B first");

        std::vector<desktop::OnlineStoreEntry> trusted_only;
        require(api.fetch_online_stores(trusted_only, err, {}, {}, {}, true),
                "fetch_online_stores(trusted_only) failed: " + err);
        require(trusted_only.size() == 1U && trusted_only[0].seller_id == seller_a_id,
                "trusted_only=1 must return only Trusted Seller A");

        buyer3_ctrl.disconnect();
        buyer2_ctrl.disconnect();
        relay_ctrl.disconnect();
        buyer1_reloaded.disconnect();
        seller_b_ctrl.disconnect();
        seller_a_ctrl.disconnect();

        std::error_code cleanup_ec;
        std::filesystem::remove_all(temp_root, cleanup_ec);

        std::cout << "[PASS] Pass 4A Acceptance Gate (e2e_pass4a_multifile_and_ui)\n"
                  << "  6-track multi-file P2P + natural order   = verified\n"
                  << "  Multi-file Opt-In Relay + local watermark = verified\n"
                  << "  download_dir Glaze state.json round-trip  = verified\n"
                  << "  Unwritable download_dir error toast guard = verified\n"
                  << "  /stores/online sort & trusted_only filter = verified\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "[FAIL] e2e_pass4a_multifile_and_ui: " << ex.what() << '\n';
        if (!temp_root.empty()) {
            std::error_code ec;
            std::filesystem::remove_all(temp_root, ec);
        }
        return 1;
    }
}
