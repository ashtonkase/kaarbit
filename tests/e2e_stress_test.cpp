#include "libcore.h"
#include "protocol.hpp"

#include "server/config.hpp"
#include "server/crypto.hpp"
#include "server/http_server.hpp"
#include "server/ledger_db.hpp"
#include "server/router.hpp"

#include <blake3.h>
#include <boost/asio/as_tuple.hpp>
#include <boost/asio/co_spawn.hpp>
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

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <future>
#include <iostream>
#include <latch>
#include <mutex>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <unordered_set>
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

// Generates a 512 KiB 16-bit stereo 44.1 kHz PCM WAV fixture (524,288 PCM bytes + 44B header = 9 x 64 KiB chunks).
void generate_512kib_pcm_wav(const std::filesystem::path& wav_path) {
    constexpr std::uint32_t kSampleRate = 44100U;
    constexpr std::uint16_t kChannels = 2U;
    constexpr std::uint16_t kBitsPerSample = 16U;
    constexpr std::uint32_t kDataBytes = 512U * 1024U;
    constexpr std::uint32_t kNumFrames = kDataBytes / (kChannels * (kBitsPerSample / 8U));
    constexpr std::uint32_t kByteRate = kSampleRate * kChannels * (kBitsPerSample / 8U);
    constexpr std::uint16_t kBlockAlign = kChannels * (kBitsPerSample / 8U);

    std::filesystem::create_directories(wav_path.parent_path());
    std::ofstream ofs(wav_path, std::ios::binary | std::ios::trunc);
    require(static_cast<bool>(ofs), "Failed to open 512 KiB WAV fixture path for write");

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
    std::vector<std::uint8_t> buf(kDataBytes);
    for (std::uint32_t i = 0; i < kNumFrames; ++i) {
        const double t = static_cast<double>(i) / static_cast<double>(kSampleRate);
        const double left_f =
            0.40 * std::sin(kTwoPi * 220.0 * t) +
            0.35 * std::sin(kTwoPi * 261.63 * t) +
            0.25 * std::sin(kTwoPi * 329.63 * t);
        const double right_f =
            0.40 * std::sin(kTwoPi * 220.0 * t + 0.3) +
            0.35 * std::sin(kTwoPi * 329.63 * t + 0.2) +
            0.25 * std::sin(kTwoPi * 440.0 * t);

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

    ofs.write(reinterpret_cast<const char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
    ofs.flush();
    require(static_cast<bool>(ofs), "Failed to flush 512 KiB WAV fixture");
}

std::array<std::uint8_t, 32> compute_file_blake3(const std::filesystem::path& path) {
    std::ifstream ifs(path, std::ios::binary);
    require(static_cast<bool>(ifs), "Failed to open file for BLAKE3 verification: " + path.string());

    blake3_hasher hasher{};
    blake3_hasher_init(&hasher);
    std::array<char, 65536> buf{};
    while (ifs.read(buf.data(), static_cast<std::streamsize>(buf.size())) || ifs.gcount() > 0) {
        blake3_hasher_update(&hasher, buf.data(), static_cast<std::size_t>(ifs.gcount()));
        if (ifs.eof()) {
            break;
        }
    }

    std::array<std::uint8_t, 32> out{};
    blake3_hasher_finalize(&hasher, out.data(), out.size());
    return out;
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
    stream.expires_after(std::chrono::seconds{20});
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
    {
        const auto reg_buyer = send_http_sync(
            port, http::verb::post, "/auth/register",
            std::string("{\"user_id\":\"") + buyer_id + "\",\"display_name\":\"Stress Buyer\"}");
        require(reg_buyer.result() == http::status::ok, "Register buyer failed: " + reg_buyer.body());
        const auto reg_seller = send_http_sync(
            port, http::verb::post, "/auth/register",
            std::string("{\"user_id\":\"") + seller_id + "\",\"display_name\":\"Stress Seller\"}");
        require(reg_seller.result() == http::status::ok, "Register seller failed: " + reg_seller.body());
    }
    const control_plane::PaddleWebhookRequest topup_req{
        .event_id = "evt_p5_" + control_plane::generate_uuid_v4(),
        .event_type = "transaction.completed",
        .buyer_id = buyer_id,
        .amount_cents = 2000,
        .fx_rate_ngn = "1600.0000",
    };
    std::string topup_body;
    (void)glz::write_json(topup_req, topup_body);
    const std::string sig = control_plane::compute_paddle_signature_header(
        webhook_secret, "1700000500", topup_body);

    const auto topup_res = send_http_sync(port, http::verb::post, "/webhook/paddle", topup_body, sig);
    require(topup_res.result() == http::status::ok, "Paddle top-up failed: " + topup_res.body());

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

struct PullContext {
    std::uint32_t chunks_done{0};
    std::uint32_t chunks_total{0};
    std::string final_path;
    std::string last_error;
};

void pull_progress_cb(
    const char* /*pack_id*/,
    std::uint32_t chunks_done,
    std::uint32_t chunks_total,
    void* user_data) {
    auto* ctx = static_cast<PullContext*>(user_data);
    ctx->chunks_done = chunks_done;
    ctx->chunks_total = chunks_total;
}

void pull_status_cb(int status_code, const char* message, void* user_data) {
    auto* ctx = static_cast<PullContext*>(user_data);
    if (status_code == 0 && message) {
        ctx->final_path = message;
    } else if (status_code < 0 && message) {
        ctx->last_error = message;
    }
}

template <class Fn>
auto run_on_ioc(asio::io_context& ioc, Fn&& fn) {
    using ResultT = decltype(fn());
    using ValueT = typename ResultT::value_type;
    std::promise<ValueT> prom;
    auto fut = prom.get_future();
    asio::co_spawn(
        ioc.get_executor(),
        [fn = std::forward<Fn>(fn), p = std::move(prom)]() mutable -> asio::awaitable<void> {
            try {
                if constexpr (std::is_void_v<ValueT>) {
                    co_await fn();
                    p.set_value();
                } else {
                    p.set_value(co_await fn());
                }
            } catch (...) {
                p.set_exception(std::current_exception());
            }
        },
        asio::detached);
    return fut.get();
}

} // namespace

int main() {
    std::filesystem::path temp_root;
    try {
        static_assert(sizeof(p2p::PacketHeader) == 10, "PacketHeader must be exactly 10 bytes");

        control_plane::ensure_sodium_init();
        const auto kp = control_plane::generate_ed25519_keypair();

        control_plane::ServerConfig cfg{};
        cfg.bind_address = "127.0.0.1";
        cfg.port = 0;
        cfg.pg_conninfo = "host=127.0.0.1 port=5432 dbname=kaarbit user=postgres";
        cfg.paddle_webhook_secret = "test_paddle_secret_phase5_stress";
        cfg.default_fx_rate_ngn = "1600.0000";
        cfg.ed25519_public_key = kp.public_key;
        cfg.ed25519_secret_key = kp.secret_key;
        cfg.enable_redis = false;

        asio::io_context ioc{4};
        control_plane::ControlPlaneServer server{ioc, cfg};
        server.start();
        const std::uint16_t port = server.bound_port();
        const std::string ws_url = "ws://127.0.0.1:" + std::to_string(port) + "/ws";

        std::vector<std::thread> server_threads;
        server_threads.reserve(4);
        for (int t = 0; t < 4; ++t) {
            server_threads.emplace_back([&ioc]() {
                ioc.run();
            });
        }

        struct ServerGuard {
            control_plane::ControlPlaneServer& srv;
            asio::io_context& io;
            std::vector<std::thread>& threads;
            ~ServerGuard() {
                asio::post(io, [&]() {
                    srv.stop();
                    io.stop();
                });
                for (auto& thr : threads) {
                    if (thr.joinable()) {
                        thr.join();
                    }
                }
            }
        } server_guard{server, ioc, server_threads};

        // Record baseline system account balances before stress test.
        const auto rev_before = run_on_ioc(ioc, [&]() {
            return server.ledger_db().get_account_balance("SYS_REV_FEE");
        });
        const auto cash_before = run_on_ioc(ioc, [&]() {
            return server.ledger_db().get_account_balance("SYS_PADDLE_CASH");
        });
        require(rev_before.ok && cash_before.ok, "Failed to query baseline system balances");

        // Prepare temp directory and 512 KiB PCM WAV fixture.
        temp_root = std::filesystem::temp_directory_path() /
                    ("kaarbit_e2e_stress_" + control_plane::generate_uuid_v4());
        const auto pack_folder_d1 = temp_root / "pack_d1";
        const auto pack_folder_d2 = temp_root / "pack_d2";
        const auto pack_folder_r1 = temp_root / "pack_r1";
        const auto pack_folder_r2 = temp_root / "pack_r2";

        generate_512kib_pcm_wav(pack_folder_d1 / "stress_d1.wav");
        generate_512kib_pcm_wav(pack_folder_d2 / "stress_d2.wav");
        generate_512kib_pcm_wav(pack_folder_r1 / "stress_r1.wav");
        generate_512kib_pcm_wav(pack_folder_r2 / "stress_r2.wav");
        const std::uint64_t expected_wav_size = std::filesystem::file_size(pack_folder_d1 / "stress_d1.wav");
        require(expected_wav_size == (512ULL * 1024ULL) + 44ULL, "Unexpected WAV fixture size");

        const std::string seller_direct_1 = control_plane::generate_uuid_v4();
        const std::string seller_direct_2 = control_plane::generate_uuid_v4();
        const std::string seller_relay_origin = control_plane::generate_uuid_v4();
        const std::string relay_1 = control_plane::generate_uuid_v4();
        const std::string relay_2 = control_plane::generate_uuid_v4();

        const std::string pack_direct_1 = control_plane::generate_uuid_v4();
        const std::string pack_direct_2 = control_plane::generate_uuid_v4();
        const std::string pack_relay_1 = control_plane::generate_uuid_v4();
        const std::string pack_relay_2 = control_plane::generate_uuid_v4();

        for (const auto& uid : {seller_direct_1, seller_direct_2, seller_relay_origin, relay_1, relay_2}) {
            const auto reg = send_http_sync(
                port, http::verb::post, "/auth/register",
                std::string("{\"user_id\":\"") + uid + "\",\"display_name\":\"Stress Node\"}");
            require(reg.result() == http::status::ok, "Register stress node failed: " + reg.body());
        }

        // Start 2 Direct Seller nodes.
        CoreNode* seller_d1_node = core_create(
            ws_url.c_str(), seller_direct_1.c_str(), (temp_root / "seller_d1").string().c_str());
        CoreNode* seller_d2_node = core_create(
            ws_url.c_str(), seller_direct_2.c_str(), (temp_root / "seller_d2").string().c_str());
        require(seller_d1_node && seller_d2_node, "Failed to create direct seller nodes");
        require(core_seller_mount_folder(seller_d1_node, pack_direct_1.c_str(), pack_folder_d1.string().c_str()) == 0,
                "Mount pack_direct_1 failed");
        require(core_seller_set_store_open(seller_d1_node, 1) == 0, "Open seller_d1 failed");
        require(core_seller_mount_folder(seller_d2_node, pack_direct_2.c_str(), pack_folder_d2.string().c_str()) == 0,
                "Mount pack_direct_2 failed");
        require(core_seller_set_store_open(seller_d2_node, 1) == 0, "Open seller_d2 failed");

        // Start origin Seller for relay packs, seed Relay 1 & Relay 2 with encrypted canonical blobs, then close origin Seller.
        CoreNode* origin_node = core_create(
            ws_url.c_str(), seller_relay_origin.c_str(), (temp_root / "seller_origin").string().c_str());
        require(origin_node != nullptr, "Failed to create origin seller node");
        require(core_seller_mount_folder(origin_node, pack_relay_1.c_str(), pack_folder_r1.string().c_str()) == 0,
                "Mount pack_relay_1 failed");
        require(core_seller_mount_folder(origin_node, pack_relay_2.c_str(), pack_folder_r2.string().c_str()) == 0,
                "Mount pack_relay_2 failed");
        require(core_seller_set_store_open(origin_node, 1) == 0, "Open origin seller failed");

        const auto relay1_storage = temp_root / "relay_1";
        const auto relay2_storage = temp_root / "relay_2";
        CoreNode* relay_node_1 = core_create(ws_url.c_str(), relay_1.c_str(), relay1_storage.string().c_str());
        CoreNode* relay_node_2 = core_create(ws_url.c_str(), relay_2.c_str(), relay2_storage.string().c_str());
        require(relay_node_1 && relay_node_2, "Failed to create relay nodes");
        require(core_relay_configure(relay_node_1, 1, 0U, 256ULL * 1024ULL * 1024ULL) == 0, "Configure relay 1 failed");
        require(core_relay_configure(relay_node_2, 1, 0U, 256ULL * 1024ULL * 1024ULL) == 0, "Configure relay 2 failed");

        {
            const auto r1_tok = topup_and_buy_pack(
                port, cfg.paddle_webhook_secret, relay_1, seller_relay_origin, pack_relay_1, 1000);
            std::string r1_json;
            (void)glz::write_json(r1_tok, r1_json);
            PullContext ctx{};
            require(core_buyer_pull_pack(
                        relay_node_1,
                        pack_relay_1.c_str(),
                        reinterpret_cast<const std::uint8_t*>(r1_json.data()),
                        r1_json.size(),
                        pull_progress_cb,
                        pull_status_cb,
                        &ctx) == 0,
                    "Relay 1 canonical pull failed: " + ctx.last_error);

            const auto r2_tok = topup_and_buy_pack(
                port, cfg.paddle_webhook_secret, relay_2, seller_relay_origin, pack_relay_2, 1000);
            std::string r2_json;
            (void)glz::write_json(r2_tok, r2_json);
            PullContext ctx2{};
            require(core_buyer_pull_pack(
                        relay_node_2,
                        pack_relay_2.c_str(),
                        reinterpret_cast<const std::uint8_t*>(r2_json.data()),
                        r2_json.size(),
                        pull_progress_cb,
                        pull_status_cb,
                        &ctx2) == 0,
                    "Relay 2 canonical pull failed: " + ctx2.last_error);
        }

        // Verify both relay caches hold XChaCha20-Poly1305 encrypted canonical blobs (not watermarked WAVs).
        for (const auto& enc_p : {
                 relay1_storage / "relay_cache" / (pack_relay_1 + ".canonical.enc"),
                 relay2_storage / "relay_cache" / (pack_relay_2 + ".canonical.enc")}) {
            require(std::filesystem::exists(enc_p), "Relay cache canonical blob missing");
            std::ifstream ifs(enc_p, std::ios::binary);
            std::array<char, 12> magic{};
            ifs.read(magic.data(), static_cast<std::streamsize>(magic.size()));
            require(std::memcmp(magic.data(), "KARB_ENC_V1", 11) == 0, "Invalid relay canonical magic");
            char dummy_buf[64]{};
            require(core_verify_watermark(enc_p.string().c_str(), dummy_buf, sizeof(dummy_buf)) != 0,
                    "Relay canonical cache must not be watermarked audio");
        }

        // Close & destroy origin Seller so the 25 relay pulls MUST go through Opt-In Relays.
        require(core_seller_set_store_open(origin_node, 0) == 0, "Close origin seller failed");
        core_destroy(origin_node);
        origin_node = nullptr;
        std::this_thread::sleep_for(std::chrono::milliseconds{200});

        // 50 concurrent simulated P2P pulls:
        //   0..12  (13): Direct Seller 1 (pack_direct_1)
        //   13..24 (12): Direct Seller 2 (pack_direct_2)
        //   25..37 (13): Opt-In Relay 1  (pack_relay_1)
        //   38..49 (12): Opt-In Relay 2  (pack_relay_2)
        constexpr int kTotalPulls = 50;
        struct WorkerResult {
            bool ok{false};
            std::string error;
            std::string buyer_id;
            std::string receipt_id;
            bool is_relay{false};
        };

        std::vector<WorkerResult> results(kTotalPulls);
        std::latch start_latch(kTotalPulls);
        std::vector<std::thread> workers;
        workers.reserve(kTotalPulls);

        const auto wave_start = std::chrono::steady_clock::now();

        for (int idx = 0; idx < kTotalPulls; ++idx) {
            workers.emplace_back([&, idx]() {
                WorkerResult wr{};
                const bool is_relay = (idx >= 25);
                wr.is_relay = is_relay;
                wr.buyer_id = control_plane::generate_uuid_v4();

                std::string target_pack;
                std::string target_seller;
                std::string target_relay;
                if (idx < 13) {
                    target_pack = pack_direct_1;
                    target_seller = seller_direct_1;
                } else if (idx < 25) {
                    target_pack = pack_direct_2;
                    target_seller = seller_direct_2;
                } else if (idx < 38) {
                    target_pack = pack_relay_1;
                    target_seller = seller_relay_origin;
                    target_relay = relay_1;
                } else {
                    target_pack = pack_relay_2;
                    target_seller = seller_relay_origin;
                    target_relay = relay_2;
                }

                CoreNode* buyer_node = nullptr;
                try {
                    start_latch.arrive_and_wait();

                    const auto receipt = topup_and_buy_pack(
                        port, cfg.paddle_webhook_secret, wr.buyer_id, target_seller, target_pack, 1000);
                    require(control_plane::verify_signed_receipt_token(receipt, kp.public_key),
                            "Ed25519 receipt verification failed");
                    wr.receipt_id = receipt.receipt_id;

                    std::string receipt_json;
                    (void)glz::write_json(receipt, receipt_json);

                    const auto buyer_dir = temp_root / ("buyer_" + std::to_string(idx));
                    buyer_node = core_create(ws_url.c_str(), wr.buyer_id.c_str(), buyer_dir.string().c_str());
                    require(buyer_node != nullptr, "core_create failed for buyer " + std::to_string(idx));

                    PullContext pctx{};
                    const int pull_rc = core_buyer_pull_pack(
                        buyer_node,
                        target_pack.c_str(),
                        reinterpret_cast<const std::uint8_t*>(receipt_json.data()),
                        receipt_json.size(),
                        pull_progress_cb,
                        pull_status_cb,
                        &pctx);
                    require(pull_rc == 0,
                            "core_buyer_pull_pack failed (rc=" + std::to_string(pull_rc) + "): " + pctx.last_error);
                    require(pctx.chunks_total > 0U && pctx.chunks_done == pctx.chunks_total,
                            "Incomplete chunk count");
                    require(!pctx.final_path.empty() && std::filesystem::exists(pctx.final_path),
                            "Final WAV missing");
                    require(std::filesystem::file_size(pctx.final_path) == expected_wav_size,
                            "Final WAV size mismatch");

                    const auto file_b3 = compute_file_blake3(pctx.final_path);
                    const bool all_zero = std::all_of(file_b3.begin(), file_b3.end(), [](std::uint8_t b) {
                        return b == 0U;
                    });
                    require(!all_zero, "Computed BLAKE3 digest is all zeros");

                    char extracted_id[64]{};
                    require(core_verify_watermark(pctx.final_path.c_str(), extracted_id, sizeof(extracted_id)) == 0,
                            "core_verify_watermark() failed");
                    require(std::string(extracted_id) == receipt.receipt_id,
                            "Watermark ReceiptID mismatch: got " + std::string(extracted_id) +
                            ", expected " + receipt.receipt_id);

                    if (is_relay) {
                        const control_plane::RelayClaimRequest claim_req{
                            .receipt_id = receipt.receipt_id,
                            .relay_user_id = target_relay,
                            .fx_rate_ngn = "1600.0000",
                        };
                        std::string claim_body;
                        (void)glz::write_json(claim_req, claim_body);
                        const auto claim_res = send_http_sync(port, http::verb::post, "/relay/claim", claim_body);
                        require(claim_res.result() == http::status::ok,
                                "Relay claim failed: " + claim_res.body());
                        control_plane::RelayClaimResponse claim_parsed{};
                        require(!glz::read_json(claim_parsed, claim_res.body()),
                                "Failed to parse /relay/claim JSON");
                        require(claim_parsed.reward_cents == 30, "Relay reward must be 30 cents");
                    }

                    core_destroy(buyer_node);
                    buyer_node = nullptr;
                    wr.ok = true;
                } catch (const std::exception& ex) {
                    if (buyer_node) {
                        core_destroy(buyer_node);
                    }
                    wr.ok = false;
                    wr.error = ex.what();
                } catch (...) {
                    if (buyer_node) {
                        core_destroy(buyer_node);
                    }
                    wr.ok = false;
                    wr.error = "Unknown exception";
                }
                results[static_cast<std::size_t>(idx)] = std::move(wr);
            });
        }

        for (auto& w : workers) {
            if (w.joinable()) {
                w.join();
            }
        }

        const auto wave_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                 std::chrono::steady_clock::now() - wave_start)
                                 .count();

        core_destroy(seller_d1_node);
        core_destroy(seller_d2_node);
        core_destroy(relay_node_1);
        core_destroy(relay_node_2);

        int failed_count = 0;
        std::unordered_set<std::string> unique_receipts;
        for (int idx = 0; idx < kTotalPulls; ++idx) {
            const auto& r = results[static_cast<std::size_t>(idx)];
            if (!r.ok) {
                ++failed_count;
                std::cerr << "  [Worker " << idx << " FAILED] " << r.error << '\n';
            } else {
                unique_receipts.insert(r.receipt_id);
            }
        }
        require(failed_count == 0, std::to_string(failed_count) + " of 50 concurrent pulls failed");
        require(unique_receipts.size() == kTotalPulls, "Expected 50 unique ReceiptIDs");

        // Final PostgreSQL Double-Entry Audit.
        const auto audit = run_on_ioc(ioc, [&]() {
            return server.ledger_db().audit_global_ledger();
        });
        require(audit.ok, "Global ledger audit failed: " + audit.error_message);
        require(audit.global_sum_cents == 0, "Global SUM(amount_cents) must be 0");
        require(audit.unbalanced_journal_count == 0, "Unbalanced journal count must be 0");

        for (int idx = 0; idx < kTotalPulls; ++idx) {
            const auto bal = run_on_ioc(ioc, [&]() {
                return server.ledger_db().get_account_balance(
                    "USER_WALLET_" + results[static_cast<std::size_t>(idx)].buyer_id);
            });
            require(bal.ok && bal.credit_balance_cents == 1000,
                    "Buyer " + std::to_string(idx) + " balance must be 1000 cents");
        }

        const auto s_d1_bal = run_on_ioc(ioc, [&]() {
            return server.ledger_db().get_account_balance("CREATOR_PAYABLE_" + seller_direct_1);
        });
        const auto s_d2_bal = run_on_ioc(ioc, [&]() {
            return server.ledger_db().get_account_balance("CREATOR_PAYABLE_" + seller_direct_2);
        });
        const auto s_ro_bal = run_on_ioc(ioc, [&]() {
            return server.ledger_db().get_account_balance("CREATOR_PAYABLE_" + seller_relay_origin);
        });
        const auto r1_wallet = run_on_ioc(ioc, [&]() {
            return server.ledger_db().get_account_balance("USER_WALLET_" + relay_1);
        });
        const auto r2_wallet = run_on_ioc(ioc, [&]() {
            return server.ledger_db().get_account_balance("USER_WALLET_" + relay_2);
        });
        const auto r1_earn = run_on_ioc(ioc, [&]() {
            return server.ledger_db().get_relay_earnings(relay_1);
        });
        const auto r2_earn = run_on_ioc(ioc, [&]() {
            return server.ledger_db().get_relay_earnings(relay_2);
        });
        const auto rev_after = run_on_ioc(ioc, [&]() {
            return server.ledger_db().get_account_balance("SYS_REV_FEE");
        });
        const auto cash_after = run_on_ioc(ioc, [&]() {
            return server.ledger_db().get_account_balance("SYS_PADDLE_CASH");
        });

        require(s_d1_bal.ok && s_d1_bal.credit_balance_cents == 13 * 850,
                "seller_direct_1 payable mismatch");
        require(s_d2_bal.ok && s_d2_bal.credit_balance_cents == 12 * 850,
                "seller_direct_2 payable mismatch");
        require(s_ro_bal.ok && s_ro_bal.credit_balance_cents == 27 * 850,
                "seller_relay_origin payable mismatch");
        require(r1_wallet.ok && r1_wallet.credit_balance_cents == 1000 + 13 * 30,
                "relay_1 wallet balance mismatch");
        require(r2_wallet.ok && r2_wallet.credit_balance_cents == 1000 + 12 * 30,
                "relay_2 wallet balance mismatch");
        require(r1_earn.ok && r1_earn.credit_balance_cents == 13 * 30,
                "relay_1 relay earnings mismatch");
        require(r2_earn.ok && r2_earn.credit_balance_cents == 12 * 30,
                "relay_2 relay earnings mismatch");

        const std::int64_t cash_delta = cash_after.debit_balance_cents - cash_before.debit_balance_cents;
        const std::int64_t rev_delta = rev_after.credit_balance_cents - rev_before.credit_balance_cents;
        require(cash_delta == 52 * 2000, "SYS_PADDLE_CASH delta mismatch: " + std::to_string(cash_delta));
        require(rev_delta == (52 * 150) - (25 * 30), "SYS_REV_FEE delta mismatch: " + std::to_string(rev_delta));

        std::error_code cleanup_ec;
        std::filesystem::remove_all(temp_root, cleanup_ec);

        std::cout << "[PASS] Phase 5 Stress Test (e2e_stress_test)\n"
                  << "  Concurrent P2P pulls           = 50/50 succeeded (25 Direct Seller + 25 Opt-In Relay)\n"
                  << "  Elapsed 50-pull wave time      = " << wave_ms << " ms\n"
                  << "  Unique watermarked ReceiptIDs  = " << unique_receipts.size() << "\n"
                  << "  SERIALIZABLE retries handled   = " << server.ledger_db().serializable_retry_count() << "\n"
                  << "  SUM(ledger_lines.amount_cents) = " << audit.global_sum_cents << "\n"
                  << "  Unbalanced journal entries     = " << audit.unbalanced_journal_count << "\n"
                  << "  Paddle cash inflow (delta)     = " << cash_delta << " cents\n"
                  << "  Platform net revenue (delta)   = " << rev_delta << " cents\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "[FAIL] e2e_stress_test: " << ex.what() << '\n';
        if (!temp_root.empty()) {
            std::error_code ec;
            std::filesystem::remove_all(temp_root, ec);
        }
        return 1;
    }
}
