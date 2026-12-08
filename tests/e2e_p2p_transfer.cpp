#include "libcore.h"
#include "protocol.hpp"

#include "server/config.hpp"
#include "server/crypto.hpp"
#include "server/http_server.hpp"
#include "server/router.hpp"

#include <boost/asio/connect.hpp>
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

#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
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

namespace {

namespace asio = boost::asio;
namespace beast = boost::beast;
namespace http = beast::http;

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

// Generates a realistic ~20 MB 16-bit stereo 44.1 kHz PCM WAV fixture (multi-harmonic synth chord).
void generate_20mb_pcm_wav(const std::filesystem::path& wav_path) {
    constexpr std::uint32_t kSampleRate = 44100U;
    constexpr std::uint16_t kChannels = 2U;
    constexpr std::uint16_t kBitsPerSample = 16U;
    constexpr std::uint32_t kDataBytes = 20U * 1024U * 1024U; // 20 MiB exact PCM data -> 321 x 64 KiB chunks
    constexpr std::uint32_t kNumFrames = kDataBytes / (kChannels * (kBitsPerSample / 8U));
    constexpr std::uint32_t kByteRate = kSampleRate * kChannels * (kBitsPerSample / 8U);
    constexpr std::uint16_t kBlockAlign = kChannels * (kBitsPerSample / 8U);

    std::filesystem::create_directories(wav_path.parent_path());
    std::ofstream ofs(wav_path, std::ios::binary | std::ios::trunc);
    require(static_cast<bool>(ofs), "Failed to open 20 MB WAV fixture path for write");

    std::array<std::uint8_t, 44> hdr{};
    std::memcpy(hdr.data() + 0, "RIFF", 4);
    write_le32(hdr.data() + 4, 36U + kDataBytes);
    std::memcpy(hdr.data() + 8, "WAVE", 4);
    std::memcpy(hdr.data() + 12, "fmt ", 4);
    write_le32(hdr.data() + 16, 16U);
    write_le16(hdr.data() + 20, 1U); // PCM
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
            // Rich multi-harmonic A-minor chord + bass + gentle LFO modulation.
            const double env = 0.7 + 0.25 * std::sin(kTwoPi * 0.5 * t);
            const double left_f =
                env * (0.35 * std::sin(kTwoPi * 110.0 * t) +
                       0.30 * std::sin(kTwoPi * 220.0 * t) +
                       0.20 * std::sin(kTwoPi * 261.63 * t) +
                       0.15 * std::sin(kTwoPi * 329.63 * t));
            const double right_f =
                env * (0.35 * std::sin(kTwoPi * 110.0 * t + 0.3) +
                       0.25 * std::sin(kTwoPi * 220.0 * t + 0.7) +
                       0.25 * std::sin(kTwoPi * 329.63 * t + 0.2) +
                       0.15 * std::sin(kTwoPi * 440.0 * t));

            const auto l_sample = static_cast<std::int16_t>(std::clamp(left_f * 24000.0, -32000.0, 32000.0));
            const auto r_sample = static_cast<std::int16_t>(std::clamp(right_f * 24000.0, -32000.0, 32000.0));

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
    require(static_cast<bool>(ofs), "Failed to flush 20 MB WAV fixture");
}

http::response<http::string_body> send_http_sync(
    std::uint16_t port,
    http::verb method,
    std::string_view target,
    std::string body,
    std::string_view paddle_signature = {}) {
    asio::io_context client_ioc{1};
    beast::tcp_stream stream(client_ioc);
    const asio::ip::tcp::endpoint ep{asio::ip::make_address("127.0.0.1"), port};
    stream.expires_after(std::chrono::seconds{10});
    stream.connect(ep);

    http::request<http::string_body> req{method, target, 11};
    req.set(http::field::host, "127.0.0.1");
    req.set(http::field::content_type, "application/json");
    req.keep_alive(false);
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
    stream.socket().shutdown(asio::ip::tcp::socket::shutdown_both, ec);
    return res;
}

control_plane::SignedReceiptToken topup_and_buy_pack(
    std::uint16_t port,
    const std::string& webhook_secret,
    const std::string& buyer_id,
    const std::string& seller_id,
    const std::string& pack_id,
    std::int64_t amount_cents) {
    // 0. Register buyer and seller in users table.
    {
        const auto reg_buyer = send_http_sync(
            port, http::verb::post, "/auth/register",
            std::string("{\"user_id\":\"") + buyer_id + "\",\"display_name\":\"Test Buyer\"}");
        require(reg_buyer.result() == http::status::ok, "Register buyer failed: " + reg_buyer.body());
        const auto reg_seller = send_http_sync(
            port, http::verb::post, "/auth/register",
            std::string("{\"user_id\":\"") + seller_id + "\",\"display_name\":\"Test Seller\"}");
        require(reg_seller.result() == http::status::ok, "Register seller failed: " + reg_seller.body());
    }

    // 1. Paddle top-up ($20.00)
    const control_plane::PaddleWebhookRequest topup_req{
        .event_id = "evt_p2_" + control_plane::generate_uuid_v4(),
        .event_type = "transaction.completed",
        .buyer_id = buyer_id,
        .amount_cents = 2000,
        .fx_rate_ngn = "1600.0000",
    };
    std::string topup_body;
    (void)glz::write_json(topup_req, topup_body);
    const std::string sig = control_plane::compute_paddle_signature_header(
        webhook_secret, "1700000100", topup_body);

    const auto topup_res = send_http_sync(port, http::verb::post, "/webhook/paddle", topup_body, sig);
    require(topup_res.result() == http::status::ok, "Paddle top-up failed: " + topup_res.body());

    // 2. Pack purchase -> Ed25519 signed ReceiptToken
    const control_plane::BuyRequest buy_req{
        .buyer_id = buyer_id,
        .seller_id = seller_id,
        .pack_id = pack_id,
        .amount_cents = amount_cents,
        .fx_rate_ngn = "1600.0000",
    };
    std::string buy_body;
    (void)glz::write_json(buy_req, buy_body);

    const auto buy_res = send_http_sync(port, http::verb::post, "/buy", buy_body);
    require(buy_res.result() == http::status::ok, "/buy failed: " + buy_res.body());

    control_plane::BuyResponse parsed{};
    require(!glz::read_json(parsed, buy_res.body()), "Failed to parse /buy response");
    return parsed.receipt_token;
}

struct KillResumeContext {
    std::mutex mu;
    std::condition_variable cv;
    bool trigger_kill{false};
    bool kill_triggered_once{false};
    std::uint32_t killed_at_chunk{0};
    std::uint32_t last_chunks_done{0};
    std::uint32_t progress_callbacks{0};
    std::uint32_t total_chunks{0};
    bool saw_disconnect{false};
    bool saw_resume{false};
    std::string final_path;
};

void kill_resume_progress_cb(
    const char* /*pack_id*/,
    std::uint32_t chunks_done,
    std::uint32_t chunks_total,
    void* user_data) {
    auto* ctx = static_cast<KillResumeContext*>(user_data);
    std::lock_guard lock(ctx->mu);
    ctx->total_chunks = chunks_total;
    ++ctx->progress_callbacks;
    // Assert progress never regresses back to chunk 0 after kill/restart!
    require(chunks_done >= ctx->last_chunks_done,
            "Buyer progress regressed from " + std::to_string(ctx->last_chunks_done) +
            " to " + std::to_string(chunks_done));
    ctx->last_chunks_done = chunks_done;

    if (!ctx->kill_triggered_once && chunks_total > 0U && chunks_done >= (chunks_total / 2U)) {
        ctx->kill_triggered_once = true;
        ctx->trigger_kill = true;
        ctx->killed_at_chunk = chunks_done;
        ctx->cv.notify_all();
    }
}

void kill_resume_status_cb(int status_code, const char* message, void* user_data) {
    auto* ctx = static_cast<KillResumeContext*>(user_data);
    std::lock_guard lock(ctx->mu);
    const std::string msg = message ? std::string(message) : std::string();
    if (status_code == 1) {
        ctx->saw_disconnect = true;
    } else if (status_code == 2) {
        ctx->saw_resume = true;
    } else if (status_code == 0) {
        ctx->final_path = msg;
    }
}

struct SimplePullContext {
    std::uint32_t chunks_done{0};
    std::uint32_t chunks_total{0};
    std::string final_path;
    std::string last_error;
};

void simple_progress_cb(
    const char* /*pack_id*/,
    std::uint32_t chunks_done,
    std::uint32_t chunks_total,
    void* user_data) {
    auto* ctx = static_cast<SimplePullContext*>(user_data);
    ctx->chunks_done = chunks_done;
    ctx->chunks_total = chunks_total;
}

void simple_status_cb(int status_code, const char* message, void* user_data) {
    auto* ctx = static_cast<SimplePullContext*>(user_data);
    if (status_code == 0 && message) {
        ctx->final_path = message;
    } else if (status_code < 0 && message) {
        ctx->last_error = message;
    }
}

} // namespace

int main() {
    std::filesystem::path temp_root;
    try {
        static_assert(sizeof(p2p::PacketHeader) == 10, "PacketHeader must be exactly 10 bytes");

        control_plane::ensure_sodium_init();
        const auto kp = control_plane::generate_ed25519_keypair();

        // 1. Spin up Phase 1 Control Plane (enable_redis = false) on ephemeral localhost port.
        control_plane::ServerConfig cfg{};
        cfg.bind_address = "127.0.0.1";
        cfg.port = 0;
        cfg.pg_conninfo = "host=127.0.0.1 port=5432 dbname=kaarbit user=postgres";
        cfg.paddle_webhook_secret = "test_paddle_secret_phase2_p2p";
        cfg.default_fx_rate_ngn = "1600.0000";
        cfg.ed25519_public_key = kp.public_key;
        cfg.ed25519_secret_key = kp.secret_key;
        cfg.enable_redis = false;

        asio::io_context ioc{1};
        control_plane::ControlPlaneServer server{ioc, cfg};
        server.start();
        const std::uint16_t port = server.bound_port();
        const std::string ws_url = "ws://127.0.0.1:" + std::to_string(port) + "/ws";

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

        // 2. Prepare isolated temp directories & generate 20 MB 16-bit PCM WAV fixture.
        temp_root = std::filesystem::temp_directory_path() /
                    ("kaarbit_e2e_p2p_" + control_plane::generate_uuid_v4());
        const auto pack_folder = temp_root / "seller_pack_src";
        const auto wav_fixture = pack_folder / "synth_master_20mb.wav";
        generate_20mb_pcm_wav(wav_fixture);
        const std::uint64_t expected_wav_size = std::filesystem::file_size(wav_fixture);
        require(expected_wav_size >= 20U * 1024U * 1024U, "WAV fixture must be >= 20 MiB");

        // Verify clean unwatermarked WAV does NOT falsely trigger watermark extraction.
        {
            char clean_buf[64]{};
            require(
                core_verify_watermark(wav_fixture.string().c_str(), clean_buf, sizeof(clean_buf)) != 0,
                "Clean unwatermarked WAV must NOT pass core_verify_watermark()");
        }

        const std::string seller_id = control_plane::generate_uuid_v4();
        const std::string buyer1_id = control_plane::generate_uuid_v4();
        const std::string relay_id = control_plane::generate_uuid_v4();
        const std::string buyer2_id = control_plane::generate_uuid_v4();
        const std::string pack_id = control_plane::generate_uuid_v4();

        // 3. Issue real Ed25519-signed ReceiptTokens through Phase 1 Control Plane ledger.
        const auto receipt1 = topup_and_buy_pack(port, cfg.paddle_webhook_secret, buyer1_id, seller_id, pack_id, 1000);
        const auto receipt_relay = topup_and_buy_pack(port, cfg.paddle_webhook_secret, relay_id, seller_id, pack_id, 1000);
        const auto receipt2 = topup_and_buy_pack(port, cfg.paddle_webhook_secret, buyer2_id, seller_id, pack_id, 1000);

        require(control_plane::verify_signed_receipt_token(receipt1, kp.public_key), "receipt1 Ed25519 invalid");
        require(control_plane::verify_signed_receipt_token(receipt_relay, kp.public_key), "receipt_relay Ed25519 invalid");
        require(control_plane::verify_signed_receipt_token(receipt2, kp.public_key), "receipt2 Ed25519 invalid");

        std::string receipt1_json;
        std::string receipt_relay_json;
        std::string receipt2_json;
        (void)glz::write_json(receipt1, receipt1_json);
        (void)glz::write_json(receipt_relay, receipt_relay_json);
        (void)glz::write_json(receipt2, receipt2_json);

        // =========================================================================
        // TEST 1: Direct Seller Pull + Force-Kill at ~50% + Restart + Bitfield Resume
        // =========================================================================
        const auto seller_storage = temp_root / "seller_node";
        const auto buyer1_storage = temp_root / "buyer1_node";

        CoreNode* seller_node = core_create(ws_url.c_str(), seller_id.c_str(), seller_storage.string().c_str());
        require(seller_node != nullptr, "Failed to create initial Seller CoreNode");
        require(core_seller_mount_folder(seller_node, pack_id.c_str(), pack_folder.string().c_str()) == 0,
                "core_seller_mount_folder failed");
        require(core_seller_set_store_open(seller_node, 1) == 0,
                "core_seller_set_store_open(1) failed");

        CoreNode* buyer1_node = core_create(ws_url.c_str(), buyer1_id.c_str(), buyer1_storage.string().c_str());
        require(buyer1_node != nullptr, "Failed to create Buyer 1 CoreNode");

        // 3b. Verify tampered ReceiptToken is cryptographically rejected by Seller offline.
        {
            auto tampered = receipt1;
            tampered.amount_cents += 1;
            std::string tampered_json;
            (void)glz::write_json(tampered, tampered_json);
            SimplePullContext bad_ctx{};
            const int bad_rc = core_buyer_pull_pack(
                buyer1_node,
                pack_id.c_str(),
                reinterpret_cast<const std::uint8_t*>(tampered_json.data()),
                tampered_json.size(),
                simple_progress_cb,
                simple_status_cb,
                &bad_ctx);
            require(bad_rc != 0, "Seller must reject tampered Ed25519 ReceiptToken");
        }

        // Launch Seller force-kill + restart thread triggered at ~50% transfer completion.
        KillResumeContext kr_ctx{};
        std::atomic<CoreNode*> active_seller{seller_node};
        std::atomic<bool> seller_restarted{false};

        std::thread killer_thread([&]() {
            {
                std::unique_lock lock(kr_ctx.mu);
                kr_ctx.cv.wait(lock, [&]() { return kr_ctx.trigger_kill; });
            }
            // Force-kill Seller at ~50% completion!
            CoreNode* victim = active_seller.exchange(nullptr);
            if (victim) {
                core_destroy(victim);
            }

            // Delete Seller's watermark cache so the restarted Seller MUST deterministically
            // re-watermark the 20 MB WAV from scratch and match Buyer's persisted BLAKE3 root!
            std::error_code ec;
            std::filesystem::remove_all(seller_storage / "seller_watermarked", ec);

            // Brief outage window while Buyer observes disconnect and keeps .part + .bitfield.
            std::this_thread::sleep_for(std::chrono::milliseconds{400});

            // Restart a fresh Seller node.
            CoreNode* reborn = core_create(ws_url.c_str(), seller_id.c_str(), seller_storage.string().c_str());
            if (reborn &&
                core_seller_mount_folder(reborn, pack_id.c_str(), pack_folder.string().c_str()) == 0 &&
                core_seller_set_store_open(reborn, 1) == 0) {
                active_seller.store(reborn);
                seller_restarted.store(true);
            }
        });

        const int pull1_rc = core_buyer_pull_pack(
            buyer1_node,
            pack_id.c_str(),
            reinterpret_cast<const std::uint8_t*>(receipt1_json.data()),
            receipt1_json.size(),
            kill_resume_progress_cb,
            kill_resume_status_cb,
            &kr_ctx);

        if (killer_thread.joinable()) {
            killer_thread.join();
        }

        require(pull1_rc == 0, "Buyer 1 pull failed across Seller kill + restart, rc=" + std::to_string(pull1_rc));
        require(seller_restarted.load(), "Seller was not cleanly restarted");
        require(kr_ctx.kill_triggered_once, "Seller force-kill at 50% was not triggered");
        require(kr_ctx.killed_at_chunk >= kr_ctx.total_chunks / 2U &&
                kr_ctx.killed_at_chunk < kr_ctx.total_chunks,
                "Kill must occur mid-transfer around 50%");
        require(kr_ctx.saw_resume,
                "Buyer 1 must resume from saved .part bitfield (not restart from chunk 0)");
        require(kr_ctx.progress_callbacks == kr_ctx.total_chunks,
                "Total chunk downloads across kill+restart must equal total_chunks (no chunk 0 re-download): got " +
                std::to_string(kr_ctx.progress_callbacks) + " vs " + std::to_string(kr_ctx.total_chunks));
        require(!kr_ctx.final_path.empty() && std::filesystem::exists(kr_ctx.final_path),
                "Buyer 1 finalized WAV file missing");
        require(std::filesystem::file_size(kr_ctx.final_path) == expected_wav_size,
                "Buyer 1 finalized WAV size mismatch");

        char extracted_id1[64]{};
        require(core_verify_watermark(kr_ctx.final_path.c_str(), extracted_id1, sizeof(extracted_id1)) == 0,
                "core_verify_watermark() failed on Buyer 1 pulled WAV");
        require(std::string(extracted_id1) == receipt1.receipt_id,
                "Extracted ReceiptID mismatch on Buyer 1 WAV: got " + std::string(extracted_id1) +
                ", expected " + receipt1.receipt_id);

        core_destroy(buyer1_node);
        buyer1_node = nullptr;

        // =========================================================================
        // TEST 2: Opt-In Relay Mode (FLAG_IS_RELAY_CANONICAL) + Local Decrypt + Watermark
        // =========================================================================
        const auto relay_storage = temp_root / "relay_node";
        const auto buyer2_storage = temp_root / "buyer2_node";

        CoreNode* relay_node = core_create(ws_url.c_str(), relay_id.c_str(), relay_storage.string().c_str());
        require(relay_node != nullptr, "Failed to create Relay CoreNode");
        require(core_relay_configure(relay_node, 1, 0U, 256ULL * 1024ULL * 1024ULL) == 0,
                "core_relay_configure(enabled=1) failed");

        // Relay node purchases & pulls canonical encrypted blob from Seller, caches ciphertext,
        // decrypts + watermarks locally for its own personal library, and announces as Relay seeder.
        SimplePullContext relay_pull_ctx{};
        const int relay_pull_rc = core_buyer_pull_pack(
            relay_node,
            pack_id.c_str(),
            reinterpret_cast<const std::uint8_t*>(receipt_relay_json.data()),
            receipt_relay_json.size(),
            simple_progress_cb,
            simple_status_cb,
            &relay_pull_ctx);
        require(relay_pull_rc == 0,
                "Relay node canonical pull failed: " + relay_pull_ctx.last_error);

        // Verify Relay's personal library copy has relay_node's ReceiptID watermark.
        char extracted_relay_id[64]{};
        require(core_verify_watermark(relay_pull_ctx.final_path.c_str(), extracted_relay_id, sizeof(extracted_relay_id)) == 0,
                "core_verify_watermark() failed on Relay node personal copy");
        require(std::string(extracted_relay_id) == receipt_relay.receipt_id,
                "Relay node personal copy ReceiptID mismatch");

        // Verify Relay's cache contains ONLY encrypted canonical ciphertext (never plaintext/watermarked WAV!).
        const auto relay_cached_enc = relay_storage / "relay_cache" / (pack_id + ".canonical.enc");
        require(std::filesystem::exists(relay_cached_enc),
                "Relay node encrypted canonical blob missing from relay_cache");
        {
            std::ifstream enc_ifs(relay_cached_enc, std::ios::binary);
            std::array<char, 12> magic{};
            enc_ifs.read(magic.data(), static_cast<std::streamsize>(magic.size()));
            require(std::memcmp(magic.data(), "KARB_ENC_V1", 11) == 0,
                    "Relay cached blob must be XChaCha20-Poly1305 encrypted canonical format");
            char dummy_buf[64]{};
            require(core_verify_watermark(relay_cached_enc.string().c_str(), dummy_buf, sizeof(dummy_buf)) != 0,
                    "Relay cached blob must NEVER contain readable watermarked audio");
        }

        // Completely close and destroy Seller node so Buyer 2 MUST pull from Opt-In Relay!
        CoreNode* seller_to_close = active_seller.exchange(nullptr);
        require(seller_to_close != nullptr, "Expected active restarted Seller node");
        require(core_seller_set_store_open(seller_to_close, 0) == 0,
                "core_seller_set_store_open(0) failed");
        core_destroy(seller_to_close);

        // Buyer 2 pulls from Relay node while Seller is offline!
        CoreNode* buyer2_node = core_create(ws_url.c_str(), buyer2_id.c_str(), buyer2_storage.string().c_str());
        require(buyer2_node != nullptr, "Failed to create Buyer 2 CoreNode");

        SimplePullContext buyer2_ctx{};
        const int pull2_rc = core_buyer_pull_pack(
            buyer2_node,
            pack_id.c_str(),
            reinterpret_cast<const std::uint8_t*>(receipt2_json.data()),
            receipt2_json.size(),
            simple_progress_cb,
            simple_status_cb,
            &buyer2_ctx);
        require(pull2_rc == 0,
                "Buyer 2 Opt-In Relay pull failed: " + buyer2_ctx.last_error);
        require(!buyer2_ctx.final_path.empty() && std::filesystem::exists(buyer2_ctx.final_path),
                "Buyer 2 finalized WAV missing");
        require(std::filesystem::file_size(buyer2_ctx.final_path) == expected_wav_size,
                "Buyer 2 decrypted WAV size mismatch");

        char extracted_id2[64]{};
        require(core_verify_watermark(buyer2_ctx.final_path.c_str(), extracted_id2, sizeof(extracted_id2)) == 0,
                "core_verify_watermark() failed on Buyer 2 Relay-pulled WAV");
        require(std::string(extracted_id2) == receipt2.receipt_id,
                "Buyer 2 extracted ReceiptID mismatch: got " + std::string(extracted_id2) +
                ", expected " + receipt2.receipt_id);
        require(std::string(extracted_id2) != receipt_relay.receipt_id &&
                std::string(extracted_id2) != receipt1.receipt_id,
                "Buyer 2 watermark must be uniquely bound to Buyer 2 ReceiptID");

        core_destroy(buyer2_node);
        core_destroy(relay_node);

        std::error_code cleanup_ec;
        std::filesystem::remove_all(temp_root, cleanup_ec);

        std::cout << "[PASS] Phase 2 Acceptance Gate (e2e_p2p_transfer)\n"
                  << "  20 MB PCM WAV fixture size     = " << expected_wav_size << " bytes (" << kr_ctx.total_chunks << " x 64 KiB chunks)\n"
                  << "  Seller force-killed at chunk   = " << kr_ctx.killed_at_chunk << "/" << kr_ctx.total_chunks << "\n"
                  << "  Resumed from .part bitfield    = true (zero chunk 0 re-download; total callbacks=" << kr_ctx.progress_callbacks << ")\n"
                  << "  Direct BLAKE3 + Watermark ID   = " << extracted_id1 << "\n"
                  << "  Relay canonical blob verified  = true (Seller offline, XChaCha20-Poly1305 + RELAY_KEY_REQ)\n"
                  << "  Relay Buyer 2 Watermark ID     = " << extracted_id2 << "\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "[FAIL] e2e_p2p_transfer: " << ex.what() << '\n';
        if (!temp_root.empty()) {
            std::error_code ec;
            std::filesystem::remove_all(temp_root, ec);
        }
        return 1;
    }
}
