#include "desktop/desktop_controller.hpp"
#include "libcore.h"

#include "server/config.hpp"
#include "server/crypto.hpp"
#include "server/http_server.hpp"

#include <boost/asio/io_context.hpp>
#include <boost/asio/post.hpp>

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

namespace asio = boost::asio;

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

// Generates a 2 MiB 16-bit stereo 44.1 kHz PCM WAV fixture for Phase 3 smoke test.
void generate_2mb_pcm_wav(const std::filesystem::path& wav_path) {
    constexpr std::uint32_t kSampleRate = 44100U;
    constexpr std::uint16_t kChannels = 2U;
    constexpr std::uint16_t kBitsPerSample = 16U;
    constexpr std::uint32_t kDataBytes = 2U * 1024U * 1024U;
    constexpr std::uint32_t kNumFrames = kDataBytes / (kChannels * (kBitsPerSample / 8U));
    constexpr std::uint32_t kByteRate = kSampleRate * kChannels * (kBitsPerSample / 8U);
    constexpr std::uint16_t kBlockAlign = kChannels * (kBitsPerSample / 8U);

    std::filesystem::create_directories(wav_path.parent_path());
    std::ofstream ofs(wav_path, std::ios::binary | std::ios::trunc);
    require(static_cast<bool>(ofs), "Failed to open 2 MB WAV fixture path for write");

    std::array<std::uint8_t, 44> hdr{};
    std::memcpy(hdr.data() + 0, "RIFF", 4);
    write_le32(hdr.data() + 4, 36U + kDataBytes);
    std::memcpy(hdr.data() + 8, "WAVE", 4);
    std::memcpy(hdr.data() + 12, "fmt ", 4);
    write_le32(hdr.data() + 16, 16U);
    write_le16(hdr.data() + 20, 1U);
    write_le16(hdr.data() + 22, kChannels);
    write_le32(hdr.data() + 24, kSampleRate);
    write_le32(hdr.data() + 28, kByteRate);
    write_le16(hdr.data() + 32, kBlockAlign);
    write_le16(hdr.data() + 34, kBitsPerSample);
    std::memcpy(hdr.data() + 36, "data", 4);
    write_le32(hdr.data() + 40, kDataBytes);
    ofs.write(reinterpret_cast<const char*>(hdr.data()), static_cast<std::streamsize>(hdr.size()));

    constexpr double kTwoPi = 6.28318530717958647692;
    constexpr std::uint32_t kBatchFrames = 16384U;
    std::vector<std::uint8_t> buf(kBatchFrames * kBlockAlign);

    std::uint32_t frame = 0;
    while (frame < kNumFrames) {
        const std::uint32_t n = std::min(kBatchFrames, kNumFrames - frame);
        for (std::uint32_t i = 0; i < n; ++i) {
            const double t = static_cast<double>(frame + i) / static_cast<double>(kSampleRate);
            const double left_f = 0.4 * std::sin(kTwoPi * 220.0 * t) + 0.3 * std::sin(kTwoPi * 329.63 * t);
            const double right_f = 0.4 * std::sin(kTwoPi * 220.0 * t + 0.4) + 0.3 * std::sin(kTwoPi * 440.0 * t);

            const auto l_sample = static_cast<std::int16_t>(std::clamp(left_f * 22000.0, -32000.0, 32000.0));
            const auto r_sample = static_cast<std::int16_t>(std::clamp(right_f * 22000.0, -32000.0, 32000.0));

            std::uint16_t lu = 0;
            std::uint16_t ru = 0;
            std::memcpy(&lu, &l_sample, sizeof(lu));
            std::memcpy(&ru, &r_sample, sizeof(ru));

            const std::size_t off = static_cast<std::size_t>(i) * 4U;
            write_le16(buf.data() + off + 0U, lu);
            write_le16(buf.data() + off + 2U, ru);
        }
        ofs.write(reinterpret_cast<const char*>(buf.data()), static_cast<std::streamsize>(n * kBlockAlign));
        frame += n;
    }

    ofs.flush();
    require(static_cast<bool>(ofs), "Failed to flush 2 MB WAV fixture");
}

} // namespace

int main() {
    std::filesystem::path temp_root;
    try {
        control_plane::ensure_sodium_init();
        const auto kp = control_plane::generate_ed25519_keypair();

        // 1. Start local Control Plane on ephemeral port (in-memory TTL presence fallback).
        control_plane::ServerConfig cfg{};
        cfg.bind_address = "127.0.0.1";
        cfg.port = 0;
        cfg.pg_conninfo = "host=127.0.0.1 port=5432 dbname=kaarbit user=postgres";
        cfg.paddle_webhook_secret = "test_paddle_secret_phase3_desktop";
        cfg.default_fx_rate_ngn = "1600.0000";
        cfg.ed25519_public_key = kp.public_key;
        cfg.ed25519_secret_key = kp.secret_key;
        cfg.enable_redis = false;

        asio::io_context ioc{1};
        control_plane::ControlPlaneServer server{ioc, cfg};
        server.start();
        const std::uint16_t port = server.bound_port();
        const std::string http_url = "http://127.0.0.1:" + std::to_string(port);

        std::thread server_thread([&ioc]() {
            ioc.run();
        });

        struct ServerGuard {
            control_plane::ControlPlaneServer& srv;
            asio::io_context& io;
            std::thread& thr;
            ~ServerGuard() {
                asio::post(io, [&]() {
                    srv.stop();
                    io.stop();
                });
                if (thr.joinable()) {
                    thr.join();
                }
            }
        } server_guard{server, ioc, server_thread};

        // 2. Prepare temp directories & WAV fixture.
        temp_root = std::filesystem::temp_directory_path() /
                    ("kaarbit_desktop_smoke_" + control_plane::generate_uuid_v4());
        const auto pack_folder = temp_root / "seller_pack";
        const auto wav_fixture = pack_folder / "neon_chord_pack.wav";
        generate_2mb_pcm_wav(wav_fixture);

        const std::string seller_id = desktop::DesktopController::generate_uuid_v4();
        const std::string buyer_id = desktop::DesktopController::generate_uuid_v4();
        const std::string pack_id = desktop::DesktopController::generate_uuid_v4();

        {
            desktop::ControlPlaneClient reg_client(http_url);
            std::string reg_err;
            require(reg_client.register_user(seller_id, "StudioSeller", "", reg_err),
                    "Register seller failed: " + reg_err);
            require(reg_client.register_user(buyer_id, "CrateBuyer", "", reg_err),
                    "Register buyer failed: " + reg_err);
        }

        desktop::DesktopController seller_ctrl;
        desktop::DesktopController buyer_ctrl;
        std::string err;

        require(seller_ctrl.connect(
            desktop::DesktopConfig{
                .server_http_url = http_url,
                .user_id = seller_id,
                .user_handle = "StudioSeller",
                .storage_dir = temp_root / "seller_storage",
            },
            err),
            "Seller DesktopController connect failed: " + err);

        require(buyer_ctrl.connect(
            desktop::DesktopConfig{
                .server_http_url = http_url,
                .user_id = buyer_id,
                .user_handle = "CrateBuyer",
                .storage_dir = temp_root / "buyer_storage",
            },
            err),
            "Buyer DesktopController connect failed: " + err);

        // 3. Top up Buyer wallet ($20.00 = 2000 cents) via Paddle webhook.
        require(buyer_ctrl.simulate_topup(cfg.paddle_webhook_secret, 2000, err),
                "Buyer Paddle top-up failed: " + err);
        require(buyer_ctrl.refresh_wallet_balance_now(err), "Buyer wallet refresh failed: " + err);
        require(buyer_ctrl.wallet_balance().wallet_balance_cents == 2000,
                "Expected Buyer initial balance 2000 cents");

        // 4. Seller mounts pack & opens store -> Buyer sees live store within 2s.
        require(seller_ctrl.seller_mount_pack(
            pack_id,
            pack_folder,
            "Neon Chord Pack",
            "StudioSeller",
            1000,
            "Phase 3 desktop smoke fixture",
            err),
            "seller_mount_pack failed: " + err);
        require(std::filesystem::exists(pack_folder / "pack_manifest.json"),
                "pack_manifest.json was not written");

        require(seller_ctrl.seller_set_store_open(true, err),
                "seller_set_store_open(true) failed: " + err);
        require(seller_ctrl.is_store_open(), "Seller controller must report store_open == true");

        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{2};
        bool saw_live_store = false;
        while (std::chrono::steady_clock::now() < deadline) {
            if (buyer_ctrl.refresh_online_stores_now(err)) {
                const auto stores = buyer_ctrl.online_stores();
                for (const auto& st : stores) {
                    if (st.seller_id == seller_id && !st.packs.empty() && st.packs[0].pack_id == pack_id) {
                        saw_live_store = true;
                        break;
                    }
                }
                if (saw_live_store) {
                    break;
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds{100});
        }
        require(saw_live_store, "Buyer did not see Seller's live OPEN store + pack within 2s");

        // 5. Buyer one-click Buy & Pull -> verify progress, wallet, library, watermark, miniaudio.
        require(buyer_ctrl.start_buy_and_pull(seller_id, pack_id, 1000, err),
                "start_buy_and_pull failed: " + err);
        require(buyer_ctrl.wait_for_pull_completion(std::chrono::seconds{25}),
                "Timed out waiting for Buyer pull completion");

        const auto pull_state = buyer_ctrl.pull_progress();
        require(pull_state.succeeded && !pull_state.failed,
                "Buyer pull failed: " + pull_state.status_message);
        require(pull_state.chunks_total > 0U && pull_state.chunks_done == pull_state.chunks_total,
                "Expected chunks_done == chunks_total > 0");

        const auto tracks = buyer_ctrl.library_tracks();
        require(!tracks.empty(), "Buyer Local Library must contain pulled WAV");
        const auto& pulled_wav = tracks.front().full_path;
        require(std::filesystem::exists(pulled_wav), "Pulled WAV path missing on disk");

        // Check updated wallet balances ($10.00 left for Buyer, $8.50 payable for Seller).
        require(buyer_ctrl.refresh_wallet_balance_now(err), "Buyer balance refresh failed: " + err);
        require(buyer_ctrl.wallet_balance().wallet_balance_cents == 1000,
                "Expected Buyer balance 1000 cents after $10 purchase");
        require(seller_ctrl.refresh_wallet_balance_now(err), "Seller balance refresh failed: " + err);
        require(seller_ctrl.wallet_balance().seller_payable_cents == 850,
                "Expected Seller payable 850 cents (85%)");

        // Verify Watermark Inspector finds embedded ReceiptID.
        const auto wm = buyer_ctrl.verify_watermark(pulled_wav);
        require(wm.checked && wm.verified && wm.receipt_id.size() == 36U,
                "Watermark Inspector failed to verify ReceiptID on pulled WAV");

        // Verify miniaudio decodes and loads the pulled WAV cleanly.
        desktop::WavAudioInfo wav_info{};
        require(desktop::AudioPlayer::verify_wav_loadable(pulled_wav, wav_info, err),
                "miniaudio verify_wav_loadable failed: " + err);
        require(wav_info.sample_rate == 44100U && wav_info.channels == 2U && wav_info.total_frames > 0U,
                "Unexpected WAV audio parameters from miniaudio");

        require(buyer_ctrl.audio_player().load_file(pulled_wav, err),
                "AudioPlayer::load_file failed: " + err);
        require(buyer_ctrl.audio_player().play(), "AudioPlayer::play failed");
        buyer_ctrl.audio_player().pause();
        buyer_ctrl.audio_player().stop();

        // 6. Test Relay Mode configuration & Seller store close.
        require(buyer_ctrl.configure_relay(true, 2500U, 2U, err),
                "configure_relay(true) failed: " + err);
        require(buyer_ctrl.relay_stats().enabled, "Relay stats must show enabled=true");
        require(buyer_ctrl.configure_relay(false, 2500U, 2U, err),
                "configure_relay(false) failed: " + err);

        require(seller_ctrl.seller_set_store_open(false, err),
                "seller_set_store_open(false) failed: " + err);
        require(buyer_ctrl.refresh_online_stores_now(err), "Buyer stores refresh after close failed");
        for (const auto& st : buyer_ctrl.online_stores()) {
            require(st.seller_id != seller_id, "Closed Seller store must disappear from /stores/online");
        }

        buyer_ctrl.disconnect();
        seller_ctrl.disconnect();

        std::error_code cleanup_ec;
        std::filesystem::remove_all(temp_root, cleanup_ec);

        std::cout << "[PASS] Phase 3 Acceptance Gate (e2e_desktop_smoke)\n"
                  << "  Live store discovery (<2s)     = true\n"
                  << "  Pulled chunks verified         = " << pull_state.chunks_done << "/" << pull_state.chunks_total << "\n"
                  << "  Buyer wallet / Seller payable  = $10.00 / $8.50\n"
                  << "  Watermark ReceiptID            = " << wm.receipt_id << "\n"
                  << "  miniaudio WAV load & transport = " << wav_info.sample_rate << " Hz, "
                  << wav_info.channels << " ch, " << wav_info.total_frames << " frames\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "[FAIL] e2e_desktop_smoke: " << ex.what() << '\n';
        if (!temp_root.empty()) {
            std::error_code ec;
            std::filesystem::remove_all(temp_root, ec);
        }
        return 1;
    }
}
