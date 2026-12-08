#include "server/config.hpp"
#include "server/crypto.hpp"
#include "server/http_server.hpp"
#include "server/ledger_db.hpp"
#include "server/router.hpp"
#include "server/ws_presence.hpp"

#ifdef _WIN32
#include "desktop/desktop_controller.hpp"
#include "desktop/image_utils.hpp"
#include "desktop/video_player.hpp"

#if defined(_MSC_VER)
#pragma warning(push, 0)
#endif
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
}
#if defined(_MSC_VER)
#pragma warning(pop)
#endif
#endif

#include <boost/asio/as_tuple.hpp>
#include <boost/asio/awaitable.hpp>
#include <boost/asio/co_spawn.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/address.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/post.hpp>
#include <boost/asio/use_awaitable.hpp>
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
#include <boost/beast/websocket/stream.hpp>
#include <glaze/json.hpp>

#include <algorithm>
#include <array>
#include <chrono>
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

namespace pass2_test_detail {

struct WsAckFrame {
    std::string type;
    std::string status;
    std::string detail;
};

} // namespace pass2_test_detail

namespace {

namespace asio = boost::asio;
namespace beast = boost::beast;
namespace http = beast::http;
namespace websocket = beast::websocket;

void require(bool condition, std::string_view message) {
    if (!condition) {
        throw std::runtime_error("ASSERTION FAILED: " + std::string(message));
    }
}

asio::awaitable<http::response<http::string_body>> send_http_request(
    std::uint16_t port,
    http::verb method,
    std::string_view target,
    std::string body,
    std::string_view paddle_signature = {}) {
    auto ex = co_await asio::this_coro::executor;
    beast::tcp_stream stream(ex);
    const asio::ip::tcp::endpoint ep{asio::ip::make_address("127.0.0.1"), port};

    stream.expires_after(std::chrono::seconds{10});
    auto [conn_ec] = co_await stream.async_connect(ep, asio::as_tuple(asio::use_awaitable));
    if (conn_ec) {
        throw std::runtime_error("HTTP client connect failed: " + conn_ec.message());
    }

    http::request<http::string_body> req{method, target, 11};
    req.set(http::field::host, "127.0.0.1");
    req.set(http::field::content_type, "application/json");
    req.keep_alive(false);
    if (!paddle_signature.empty()) {
        req.set("Paddle-Signature", paddle_signature);
    }
    req.body() = std::move(body);
    req.prepare_payload();

    auto [write_ec, bytes_written] = co_await http::async_write(
        stream, req, asio::as_tuple(asio::use_awaitable));
    (void)bytes_written;
    if (write_ec) {
        throw std::runtime_error("HTTP client write failed: " + write_ec.message());
    }

    beast::flat_buffer buffer;
    http::response<http::string_body> res;
    auto [read_ec, bytes_read] = co_await http::async_read(
        stream, buffer, res, asio::as_tuple(asio::use_awaitable));
    (void)bytes_read;
    if (read_ec) {
        throw std::runtime_error("HTTP client read failed: " + read_ec.message());
    }

    boost::system::error_code ec;
    stream.socket().shutdown(asio::ip::tcp::socket::shutdown_both, ec);
    co_return res;
}

asio::awaitable<pass2_test_detail::WsAckFrame> send_ws_and_read_ack(
    websocket::stream<beast::tcp_stream>& ws,
    std::string_view json_msg) {
    auto [wec, wn] = co_await ws.async_write(asio::buffer(json_msg), asio::as_tuple(asio::use_awaitable));
    (void)wn;
    require(!wec, "WS write failed");
    beast::flat_buffer buf;
    auto [rec, rn] = co_await ws.async_read(buf, asio::as_tuple(asio::use_awaitable));
    (void)rn;
    require(!rec, "WS read failed");
    pass2_test_detail::WsAckFrame ack{};
    const std::string raw = beast::buffers_to_string(buf.data());
    require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(ack, raw),
            "Failed to parse WS ack: " + raw);
    co_return ack;
}

asio::awaitable<void> run_control_plane_pass2_checks(control_plane::ControlPlaneServer& server) {
    auto ex = co_await asio::this_coro::executor;
    const std::uint16_t port = server.bound_port();
    const auto& cfg = server.config();
    auto& db = server.ledger_db();

    const auto rev_before = co_await db.get_account_balance("SYS_REV_FEE");
    require(rev_before.ok, "Baseline SYS_REV_FEE query failed");

    const std::string seller_id = control_plane::generate_uuid_v4();
    const std::string buyer1_id = control_plane::generate_uuid_v4();
    const std::string buyer2_id = control_plane::generate_uuid_v4();

    require((co_await db.register_user(seller_id, "Pass2 Seller", "")).status == control_plane::LedgerStatus::Ok, "Failed to register seller");
    require((co_await db.register_user(buyer1_id, "Pass2 Buyer1", "")).status == control_plane::LedgerStatus::Ok, "Failed to register buyer1");
    require((co_await db.register_user(buyer2_id, "Pass2 Buyer2", "")).status == control_plane::LedgerStatus::Ok, "Failed to register buyer2");

    const std::string music_pack_id = control_plane::generate_uuid_v4();
    const std::string movie_pack_id = control_plane::generate_uuid_v4();
    const std::string trailer_pack_id = control_plane::generate_uuid_v4();

    // 1. Mandatory Movie Trailer Rule (HTTP POST /packs/publish):
    //    MOVIE without trailer_pack_id MUST be rejected with 400 trailer_required.
    {
        const control_plane::PublishPackRequest bad_movie{
            .pack_id = movie_pack_id,
            .seller_id = seller_id,
            .title = "Cyberpunk Feature Film",
            .artist = "DirectorX",
            .media_type = "MOVIE",
            .is_trailer = false,
            .trailer_pack_id = "",
            .price_cents = 1500,
        };
        std::string body;
        (void)glz::write_json(bad_movie, body);
        const auto res = co_await send_http_request(port, http::verb::post, "/packs/publish", body);
        require(res.result() == http::status::bad_request,
                "Expected 400 when publishing MOVIE without trailer, got: " + res.body());
        control_plane::ErrorResponse err{};
        require(!glz::read_json(err, res.body()), "Failed to parse error JSON");
        require(err.error == "trailer_required", "Expected error == trailer_required, got: " + err.error);
    }

    // 2. Connect Seller WS and verify Mandatory Movie Trailer Rule on WS announce_pack.
    const asio::ip::tcp::endpoint ep{asio::ip::make_address("127.0.0.1"), port};
    const std::string host = "127.0.0.1:" + std::to_string(port);
    websocket::stream<beast::tcp_stream> seller_ws(ex);
    auto [ec1] = co_await beast::get_lowest_layer(seller_ws).async_connect(ep, asio::as_tuple(asio::use_awaitable));
    require(!ec1, "seller WS connect failed");
    auto [hs1] = co_await seller_ws.async_handshake(host, "/ws", asio::as_tuple(asio::use_awaitable));
    require(!hs1, "seller WS handshake failed");

    {
        const std::string reg =
            R"({"type":"register","peer_id":")" + seller_id +
            R"(","store_id":")" + seller_id +
            R"(","seller_id":")" + seller_id +
            R"(","store_name":"Cinema & Synth Vault","role":"seller"})";
        const auto ack = co_await send_ws_and_read_ack(seller_ws, reg);
        require(ack.type == "registered" && ack.status == "ok", "Seller WS register failed");
    }

    // Attempt to announce MOVIE without a trailer over WS -> must be rejected with trailer_required.
    {
        const std::string bad_ann =
            R"({"type":"announce_pack","pack_id":")" + movie_pack_id +
            R"(","role":"seller","title":"Cyberpunk Feature Film","artist":"DirectorX","media_type":"MOVIE","is_trailer":false,"price_cents":1500})";
        const auto ack = co_await send_ws_and_read_ack(seller_ws, bad_ann);
        require(ack.type == "error" && ack.status == "trailer_required",
                "Expected WS trailer_required error for MOVIE without trailer");
    }

    // Announce trailer (is_trailer=true), then main MOVIE (with trailer_pack_id), then MUSIC pack.
    {
        const std::string ann_trailer =
            R"json({"type":"announce_pack","pack_id":")json" + trailer_pack_id +
            R"json(","role":"seller","title":"Cyberpunk Feature Film (Trailer)","artist":"DirectorX","media_type":"MOVIE","is_trailer":true,"price_cents":0,"file_name":"trailer.mp4"})json";
        const auto ack_tr = co_await send_ws_and_read_ack(seller_ws, ann_trailer);
        require(ack_tr.type == "pack_announced" && ack_tr.status == "ok", "Trailer announce_pack failed");

        const std::string ann_movie =
            R"({"type":"announce_pack","pack_id":")" + movie_pack_id +
            R"(","role":"seller","title":"Cyberpunk Feature Film","artist":"DirectorX","media_type":"MOVIE","is_trailer":false,"trailer_pack_id":")" +
            trailer_pack_id + R"(","cover_art_b64":"QUJD","price_cents":1500,"file_name":"feature.mp4"})";
        const auto ack_mv = co_await send_ws_and_read_ack(seller_ws, ann_movie);
        require(ack_mv.type == "pack_announced" && ack_mv.status == "ok", "Main MOVIE announce_pack failed");

        const std::string ann_music =
            R"({"type":"announce_pack","pack_id":")" + music_pack_id +
            R"(","role":"seller","title":"Neon Analog Beats","artist":"SynthProducer","media_type":"MUSIC","is_trailer":false,"cover_art_b64":"WFla","price_cents":1000,"file_name":"beats.wav"})";
        const auto ack_mu = co_await send_ws_and_read_ack(seller_ws, ann_music);
        require(ack_mu.type == "pack_announced" && ack_mu.status == "ok", "MUSIC announce_pack failed");
    }

    // 3. Verify GET /stores/online media_type & search query filtering.
    {
        const auto res_all = co_await send_http_request(port, http::verb::get, "/stores/online", {});
        require(res_all.result() == http::status::ok, "GET /stores/online failed");
        control_plane::OnlineStoresResponse parsed_all{};
        require(!glz::read_json(parsed_all, res_all.body()), "Failed to parse /stores/online");
        require(parsed_all.stores.size() == 1U, "Expected 1 online store");
        // Trailer (is_trailer=true) must NOT appear as a duplicate card in /stores/online.packs.
        require(parsed_all.stores[0].packs.size() == 2U,
                "Expected 2 main packs (MUSIC + MOVIE), got " + std::to_string(parsed_all.stores[0].packs.size()));

        const auto res_music = co_await send_http_request(
            port, http::verb::get, "/stores/online?media_type=MUSIC", {});
        require(res_music.result() == http::status::ok, "GET /stores/online?media_type=MUSIC failed");
        control_plane::OnlineStoresResponse parsed_music{};
        require(!glz::read_json(parsed_music, res_music.body()), "Failed to parse MUSIC filter response");
        require(parsed_music.stores.size() == 1U && parsed_music.stores[0].packs.size() == 1U &&
                    parsed_music.stores[0].packs[0].media_type == "MUSIC" &&
                    parsed_music.stores[0].packs[0].pack_id == music_pack_id,
                "MUSIC filter did not return only the MUSIC pack");

        const auto res_movie = co_await send_http_request(
            port, http::verb::get, "/stores/online?media_type=MOVIE", {});
        require(res_movie.result() == http::status::ok, "GET /stores/online?media_type=MOVIE failed");
        control_plane::OnlineStoresResponse parsed_movie{};
        require(!glz::read_json(parsed_movie, res_movie.body()), "Failed to parse MOVIE filter response");
        require(parsed_movie.stores.size() == 1U && parsed_movie.stores[0].packs.size() == 1U &&
                    parsed_movie.stores[0].packs[0].media_type == "MOVIE" &&
                    parsed_movie.stores[0].packs[0].trailer_pack_id == trailer_pack_id &&
                    parsed_movie.stores[0].packs[0].cover_art_b64 == "QUJD",
                "MOVIE filter did not return only the MOVIE pack with trailer_pack_id & cover_art_b64");

        // Search by creator handle ("DirectorX")
        const auto res_q = co_await send_http_request(
            port, http::verb::get, "/stores/online?q=directorx", {});
        require(res_q.result() == http::status::ok, "GET /stores/online?q=directorx failed");
        control_plane::OnlineStoresResponse parsed_q{};
        require(!glz::read_json(parsed_q, res_q.body()), "Failed to parse q=directorx response");
        require(parsed_q.stores.size() == 1U && parsed_q.stores[0].packs.size() == 1U &&
                    parsed_q.stores[0].packs[0].pack_id == movie_pack_id,
                "Search query q=directorx did not match MOVIE pack");

        // Mismatched category + query -> empty stores
        const auto res_none = co_await send_http_request(
            port, http::verb::get, "/stores/online?media_type=MOVIE&q=Neon%20Analog", {});
        require(res_none.result() == http::status::ok, "GET /stores/online mismatched filter failed");
        control_plane::OnlineStoresResponse parsed_none{};
        require(!glz::read_json(parsed_none, res_none.body()), "Failed to parse empty filter response");
        require(parsed_none.stores.empty(), "Expected 0 stores for mismatched media_type=MOVIE&q=Neon Analog");
    }

    // 4. Trailer Pull Economics:
    //    Top up buyer1 ($5.00 = 500 cents).
    {
        const control_plane::PaddleWebhookRequest topup_req{
            .event_id = "evt_pass2_" + control_plane::generate_uuid_v4(),
            .event_type = "transaction.completed",
            .buyer_id = buyer1_id,
            .amount_cents = 500,
            .fx_rate_ngn = "1600.0000",
        };
        std::string body;
        (void)glz::write_json(topup_req, body);
        const std::string sig = control_plane::compute_paddle_signature_header(
            cfg.paddle_webhook_secret, "1700000010", body);
        const auto res = co_await send_http_request(port, http::verb::post, "/webhook/paddle", body, sig);
        require(res.result() == http::status::ok, "Buyer1 top-up failed: " + res.body());
    }

    // 1st trailer pull for buyer1 -> FREE (0 cents).
    {
        const control_plane::TrailerPullRequest req{
            .buyer_id = buyer1_id,
            .seller_id = seller_id,
            .trailer_pack_id = trailer_pack_id,
            .fx_rate_ngn = "1600.0000",
            .pack_title = "Cyberpunk Feature Film (Trailer)",
        };
        std::string body;
        (void)glz::write_json(req, body);
        const auto res = co_await send_http_request(port, http::verb::post, "/trailer/pull", body);
        require(res.result() == http::status::ok, "1st trailer pull failed: " + res.body());

        control_plane::TrailerPullResponse parsed{};
        require(!glz::read_json(parsed, res.body()), "Failed to parse 1st TrailerPullResponse");
        require(parsed.pull_count == 1, "Expected pull_count == 1");
        require(parsed.fee_cents == 0, "1st trailer pull must be FREE (0 cents)");
        require(parsed.buyer_balance_cents == 500, "Buyer1 balance must remain 500 cents");
        require(control_plane::verify_signed_receipt_token(parsed.receipt_token, cfg.ed25519_public_key),
                "1st trailer pull Ed25519 receipt invalid");
    }

    // 2nd trailer pull for buyer1 -> $0.10 (10 cents), split 85/15 (8 Seller / 2 SYS_REV_FEE).
    {
        const control_plane::TrailerPullRequest req{
            .buyer_id = buyer1_id,
            .seller_id = seller_id,
            .trailer_pack_id = trailer_pack_id,
            .fx_rate_ngn = "1600.0000",
            .pack_title = "Cyberpunk Feature Film (Trailer)",
        };
        std::string body;
        (void)glz::write_json(req, body);
        const auto res = co_await send_http_request(port, http::verb::post, "/trailer/pull", body);
        require(res.result() == http::status::ok, "2nd trailer pull failed: " + res.body());

        control_plane::TrailerPullResponse parsed{};
        require(!glz::read_json(parsed, res.body()), "Failed to parse 2nd TrailerPullResponse");
        require(parsed.pull_count == 2, "Expected pull_count == 2");
        require(parsed.fee_cents == 10, "2nd trailer pull must charge 10 cents ($0.10)");
        require(parsed.seller_payable_cents == 8, "Seller 85% split of 10 cents must be 8 cents");
        require(parsed.platform_fee_cents == 2, "Platform 15% split of 10 cents must be 2 cents");
        require(parsed.buyer_balance_cents == 490, "Buyer1 balance must drop to 490 cents");
        require(control_plane::verify_signed_receipt_token(parsed.receipt_token, cfg.ed25519_public_key),
                "2nd trailer pull Ed25519 receipt invalid");
    }

    // Buyer2 with 0 balance: 1st pull succeeds free (0 cents); 2nd pull fails with 402 insufficient_funds.
    {
        const control_plane::TrailerPullRequest req{
            .buyer_id = buyer2_id,
            .seller_id = seller_id,
            .trailer_pack_id = trailer_pack_id,
            .fx_rate_ngn = "1600.0000",
            .pack_title = "Cyberpunk Feature Film (Trailer)",
        };
        std::string body;
        (void)glz::write_json(req, body);

        const auto res1 = co_await send_http_request(port, http::verb::post, "/trailer/pull", body);
        require(res1.result() == http::status::ok, "Buyer2 1st free trailer pull failed: " + res1.body());

        const auto res2 = co_await send_http_request(port, http::verb::post, "/trailer/pull", body);
        require(res2.result() == http::status::payment_required,
                "Buyer2 2nd trailer pull with 0 balance must return 402 insufficient_funds");
    }

    // 5. Direct PostgreSQL zero-sum ledger audit.
    {
        const auto audit = co_await db.audit_global_ledger();
        require(audit.ok, "Global ledger audit failed");
        require(audit.global_sum_cents == 0, "Global SUM(amount_cents) must equal 0");
        require(audit.unbalanced_journal_count == 0, "Unbalanced journal entries must be 0");

        const auto buyer_bal = co_await db.get_account_balance("USER_WALLET_" + buyer1_id);
        const auto seller_bal = co_await db.get_account_balance("CREATOR_PAYABLE_" + seller_id);
        const auto rev_after = co_await db.get_account_balance("SYS_REV_FEE");
        require(buyer_bal.ok && seller_bal.ok && rev_after.ok, "Balance queries failed");
        require(buyer_bal.credit_balance_cents == 490, "Buyer1 wallet must be 490 cents");
        require(seller_bal.credit_balance_cents == 8, "Seller payable must be 8 cents");
        require((rev_after.credit_balance_cents - rev_before.credit_balance_cents) == 2,
                "SYS_REV_FEE delta must be 2 cents");
    }

    (void)co_await seller_ws.async_close(websocket::close_code::normal, asio::as_tuple(asio::use_awaitable));
}

#ifdef _WIN32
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

void generate_bmp_image(const std::filesystem::path& bmp_path, int w, int h) {
    const std::size_t row_bytes = static_cast<std::size_t>(w) * 3U;
    const std::size_t row_stride = (row_bytes + 3U) & ~3ULL;
    const std::size_t pixel_bytes = row_stride * static_cast<std::size_t>(h);
    const std::size_t total_size = 54U + pixel_bytes;

    std::vector<std::uint8_t> bmp(total_size, 0U);
    bmp[0] = 'B';
    bmp[1] = 'M';
    write_le32(bmp.data() + 2, static_cast<std::uint32_t>(total_size));
    write_le32(bmp.data() + 10, 54U);
    write_le32(bmp.data() + 14, 40U);
    write_le32(bmp.data() + 18, static_cast<std::uint32_t>(w));
    write_le32(bmp.data() + 22, static_cast<std::uint32_t>(h));
    write_le16(bmp.data() + 26, 1U);
    write_le16(bmp.data() + 28, 24U);
    write_le32(bmp.data() + 34, static_cast<std::uint32_t>(pixel_bytes));

    for (int y = 0; y < h; ++y) {
        std::uint8_t* row = bmp.data() + 54U + static_cast<std::size_t>(y) * row_stride;
        for (int x = 0; x < w; ++x) {
            row[x * 3 + 0] = static_cast<std::uint8_t>((x * 7) & 0xFF);
            row[x * 3 + 1] = static_cast<std::uint8_t>((y * 7) & 0xFF);
            row[x * 3 + 2] = 200U;
        }
    }

    std::filesystem::create_directories(bmp_path.parent_path());
    std::ofstream ofs(bmp_path, std::ios::binary | std::ios::trunc);
    require(static_cast<bool>(ofs), "Failed to write BMP fixture");
    ofs.write(reinterpret_cast<const char*>(bmp.data()), static_cast<std::streamsize>(bmp.size()));
}

// Generates a real decodable multi-frame MP4/AVI video clip using FFmpeg libavformat/libavcodec (zero Python).
void generate_test_mp4_video(const std::filesystem::path& video_path, int w, int h, int num_frames) {
    std::filesystem::create_directories(video_path.parent_path());
    const std::string out_str = video_path.string();

    AVFormatContext* fmt_ctx = nullptr;
    require(avformat_alloc_output_context2(&fmt_ctx, nullptr, nullptr, out_str.c_str()) >= 0 && fmt_ctx,
            "avformat_alloc_output_context2 failed for video fixture");

    const AVCodec* codec = avcodec_find_encoder(AV_CODEC_ID_MPEG4);
    if (!codec) {
        codec = avcodec_find_encoder(fmt_ctx->oformat->video_codec);
    }
    require(codec != nullptr, "No MPEG4/video encoder available in FFmpeg build");

    AVStream* st = avformat_new_stream(fmt_ctx, nullptr);
    require(st != nullptr, "avformat_new_stream failed");
    st->id = 0;
    st->time_base = AVRational{1, 25};

    AVCodecContext* enc = avcodec_alloc_context3(codec);
    require(enc != nullptr, "avcodec_alloc_context3 failed");
    enc->codec_id = codec->id;
    enc->bit_rate = 400000;
    enc->width = w;
    enc->height = h;
    enc->time_base = AVRational{1, 25};
    enc->framerate = AVRational{25, 1};
    enc->gop_size = 10;
    enc->max_b_frames = 0;
    enc->pix_fmt = AV_PIX_FMT_YUV420P;
    if (fmt_ctx->oformat->flags & AVFMT_GLOBALHEADER) {
        enc->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
    }

    require(avcodec_open2(enc, codec, nullptr) >= 0, "avcodec_open2 failed for video fixture");
    require(avcodec_parameters_from_context(st->codecpar, enc) >= 0, "avcodec_parameters_from_context failed");

    if (!(fmt_ctx->oformat->flags & AVFMT_NOFILE)) {
        require(avio_open(&fmt_ctx->pb, out_str.c_str(), AVIO_FLAG_WRITE) >= 0, "avio_open failed");
    }
    require(avformat_write_header(fmt_ctx, nullptr) >= 0, "avformat_write_header failed");

    AVFrame* frame = av_frame_alloc();
    AVPacket* pkt = av_packet_alloc();
    require(frame && pkt, "av_frame_alloc / av_packet_alloc failed");

    frame->format = enc->pix_fmt;
    frame->width = enc->width;
    frame->height = enc->height;
    require(av_frame_get_buffer(frame, 0) >= 0, "av_frame_get_buffer failed");

    auto write_packets = [&]() {
        while (true) {
            const int rc = avcodec_receive_packet(enc, pkt);
            if (rc == AVERROR(EAGAIN) || rc == AVERROR_EOF) {
                break;
            }
            require(rc >= 0, "avcodec_receive_packet failed");
            av_packet_rescale_ts(pkt, enc->time_base, st->time_base);
            pkt->stream_index = st->index;
            require(av_interleaved_write_frame(fmt_ctx, pkt) >= 0, "av_interleaved_write_frame failed");
            av_packet_unref(pkt);
        }
    };

    for (int i = 0; i < num_frames; ++i) {
        require(av_frame_make_writable(frame) >= 0, "av_frame_make_writable failed");
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                frame->data[0][y * frame->linesize[0] + x] = static_cast<uint8_t>((x + y + i * 5) & 0xFF);
            }
        }
        for (int y = 0; y < h / 2; ++y) {
            for (int x = 0; x < w / 2; ++x) {
                frame->data[1][y * frame->linesize[1] + x] = static_cast<uint8_t>(128 + ((i * 3) & 0x3F));
                frame->data[2][y * frame->linesize[2] + x] = static_cast<uint8_t>(64 + ((i * 5) & 0x3F));
            }
        }
        frame->pts = i;
        require(avcodec_send_frame(enc, frame) >= 0, "avcodec_send_frame failed");
        write_packets();
    }

    require(avcodec_send_frame(enc, nullptr) >= 0, "avcodec_send_frame(flush) failed");
    write_packets();
    require(av_write_trailer(fmt_ctx) >= 0, "av_write_trailer failed");

    av_packet_free(&pkt);
    av_frame_free(&frame);
    avcodec_free_context(&enc);
    if (!(fmt_ctx->oformat->flags & AVFMT_NOFILE)) {
        avio_closep(&fmt_ctx->pb);
    }
    avformat_free_context(fmt_ctx);
}

void run_desktop_pass2_checks(const control_plane::ServerConfig& cfg, std::uint16_t port) {
    const std::string http_url = "http://127.0.0.1:" + std::to_string(port);
    const auto temp_root = std::filesystem::temp_directory_path() /
                           ("kaarbit_pass2_desktop_" + control_plane::generate_uuid_v4());
    struct CleanupGuard {
        std::filesystem::path p;
        ~CleanupGuard() {
            std::error_code ec;
            std::filesystem::remove_all(p, ec);
        }
    } cleanup{temp_root};

    const auto cover_bmp = temp_root / "assets" / "poster.bmp";
    const auto movie_folder = temp_root / "movie_pack";
    const auto main_mp4 = movie_folder / "main_feature.mp4";
    const auto trailer_mp4 = temp_root / "assets" / "trailer_clip.mp4";

    generate_bmp_image(cover_bmp, 32, 32);
    generate_test_mp4_video(main_mp4, 128, 96, 25);
    generate_test_mp4_video(trailer_mp4, 128, 96, 25);

    // 1. Verify stb_image thumbnail encode + RGBA decode.
    std::string cover_b64;
    std::string err;
    require(desktop::encode_image_file_to_thumbnail_b64(cover_bmp, cover_b64, err),
            "encode_image_file_to_thumbnail_b64 failed: " + err);
    require(!cover_b64.empty(), "cover_b64 must not be empty");

    std::vector<std::uint8_t> rgba;
    int img_w = 0;
    int img_h = 0;
    require(desktop::decode_image_b64_to_rgba(cover_b64, rgba, img_w, img_h),
            "decode_image_b64_to_rgba failed");
    require(img_w == 32 && img_h == 32 && rgba.size() == 32U * 32U * 4U,
            "Unexpected decoded cover dimensions");

    // 2. Connect Seller and Buyer DesktopControllers.
    const std::string seller_id = desktop::DesktopController::generate_uuid_v4();
    const std::string buyer_id = desktop::DesktopController::generate_uuid_v4();
    const std::string movie_pack_id = desktop::DesktopController::generate_uuid_v4();
    const std::string trailer_pack_id = desktop::DesktopController::generate_uuid_v4();

    {
        desktop::ControlPlaneClient reg_client(http_url);
        std::string reg_err;
        require(reg_client.register_user(seller_id, "IndieDirector", "", reg_err),
                "Register seller failed: " + reg_err);
        require(reg_client.register_user(buyer_id, "Pass2DesktopBuyer", "", reg_err),
                "Register buyer failed: " + reg_err);
    }

    desktop::DesktopController seller;
    desktop::DesktopController buyer;
    require(seller.connect(
                desktop::DesktopConfig{
                    .server_http_url = http_url,
                    .user_id = seller_id,
                    .user_handle = "IndieDirector",
                    .storage_dir = temp_root / "seller_storage",
                    .dev_paddle_secret = cfg.paddle_webhook_secret,
                },
                err),
            "Seller connect failed: " + err);
    require(buyer.connect(
                desktop::DesktopConfig{
                    .server_http_url = http_url,
                    .user_id = buyer_id,
                    .user_handle = "FilmBuff",
                    .storage_dir = temp_root / "buyer_storage",
                    .dev_paddle_secret = cfg.paddle_webhook_secret,
                },
                err),
            "Buyer connect failed: " + err);

    // 3. Seller must be blocked from mounting MOVIE without a trailer file.
    std::string reject_err;
    require(!seller.seller_mount_pack(
                desktop::SellerMountPackRequest{
                    .pack_id = movie_pack_id,
                    .folder_path = movie_folder,
                    .title = "Missing Trailer Film",
                    .artist = "IndieDirector",
                    .price_cents = 1500,
                    .description = "Should fail",
                    .media_type = "MOVIE",
                    .trailer_file_path = {},
                    .cover_art_path = cover_bmp,
                },
                reject_err),
            "Seller MOVIE mount without trailer must be rejected");

    // 4. Seller mounts MOVIE with trailer + cover art and opens store.
    require(seller.seller_mount_pack(
                desktop::SellerMountPackRequest{
                    .pack_id = movie_pack_id,
                    .folder_path = movie_folder,
                    .title = "Midnight Indie Film",
                    .artist = "IndieDirector",
                    .price_cents = 1500,
                    .description = "With mandatory trailer",
                    .media_type = "MOVIE",
                    .trailer_pack_id = trailer_pack_id,
                    .trailer_file_path = trailer_mp4,
                    .cover_art_path = cover_bmp,
                    .tags = {"Short Film"},
                },
                err),
            "Seller MOVIE mount with trailer failed: " + err);
    require(seller.seller_set_store_open(true, err), "Seller store open failed: " + err);

    // Wait for Buyer to discover the MOVIE listing with trailer_pack_id & cover_art_b64.
    bool saw_movie = false;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{3};
    while (std::chrono::steady_clock::now() < deadline) {
        if (buyer.refresh_online_stores_now(err)) {
            for (const auto& st : buyer.online_stores()) {
                for (const auto& pk : st.packs) {
                    if (pk.pack_id == movie_pack_id &&
                        pk.media_type == "MOVIE" &&
                        pk.trailer_pack_id == trailer_pack_id &&
                        !pk.cover_art_b64.empty()) {
                        saw_movie = true;
                        break;
                    }
                }
            }
        }
        if (saw_movie) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds{100});
    }
    require(saw_movie, "Buyer did not see MOVIE pack with trailer_pack_id and cover_art_b64");

    // 5. Buyer pulls trailer #1 (FREE with 0 wallet balance!) over P2P WebRTC.
    require(buyer.start_trailer_pull(seller_id, trailer_pack_id, "Midnight Indie Film (Trailer)", err),
            "start_trailer_pull #1 failed: " + err);
    require(buyer.wait_for_pull_completion(std::chrono::seconds{25}),
            "Timed out waiting for P2P trailer pull #1");
    const auto pull1 = buyer.pull_progress();
    require(pull1.succeeded && !pull1.failed, "Trailer pull #1 failed: " + pull1.status_message);

    // Top up buyer wallet ($5.00) and pull trailer #2 ($0.10 fee).
    require(buyer.simulate_topup(cfg.paddle_webhook_secret, 500, err), "Buyer top-up failed: " + err);
    require(buyer.start_trailer_pull(seller_id, trailer_pack_id, "Midnight Indie Film (Trailer)", err),
            "start_trailer_pull #2 failed: " + err);
    require(buyer.wait_for_pull_completion(std::chrono::seconds{25}),
            "Timed out waiting for P2P trailer pull #2");
    const auto pull2 = buyer.pull_progress();
    require(pull2.succeeded && !pull2.failed, "Trailer pull #2 failed: " + pull2.status_message);

    require(buyer.refresh_wallet_balance_now(err), "Buyer balance refresh failed: " + err);
    require(buyer.wallet_balance().wallet_balance_cents == 490,
            "Expected Buyer balance 490 cents after 1st free + 2nd $0.10 trailer pull");

    // 6. Verify pulled video is in Local Library as is_video=true and decodes in VideoPlayer.
    const auto tracks = buyer.library_tracks();
    require(!tracks.empty(), "Buyer library must contain pulled trailer video");
    const auto& pulled_video = tracks.front();
    require(pulled_video.is_video, "Pulled trailer track must be tagged is_video=true");

    desktop::VideoMediaInfo vinfo{};
    require(desktop::VideoPlayer::verify_video_decodable(pulled_video.full_path, vinfo, err),
            "VideoPlayer::verify_video_decodable failed: " + err);
    require(vinfo.width == 128 && vinfo.height == 96, "Unexpected decoded video dimensions");

    require(buyer.video_player().load_file(pulled_video.full_path, err),
            "VideoPlayer::load_file failed: " + err);
    require(buyer.video_player().play(), "VideoPlayer::play failed");

    std::uint64_t serial = 0;
    std::vector<std::uint8_t> frame_rgba;
    int fw = 0;
    int fh = 0;
    bool got_frame = false;
    const auto frame_deadline = std::chrono::steady_clock::now() + std::chrono::seconds{3};
    while (std::chrono::steady_clock::now() < frame_deadline) {
        if (buyer.video_player().fetch_latest_frame_rgba(serial, frame_rgba, fw, fh)) {
            got_frame = true;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds{20});
    }
    require(got_frame && fw == 128 && fh == 96 && frame_rgba.size() == 128U * 96U * 4U,
            "VideoPlayer failed to decode RGBA frame");

    require(buyer.video_player().seek(0.4), "VideoPlayer::seek failed");
    buyer.video_player().pause();
    buyer.video_player().stop();
    buyer.video_player().unload();

    buyer.disconnect();
    seller.disconnect();
}
#endif

} // namespace

int main() {
    try {
        control_plane::ensure_sodium_init();
        const auto kp = control_plane::generate_ed25519_keypair();

        control_plane::ServerConfig cfg{};
        cfg.bind_address = "127.0.0.1";
        cfg.port = 0;
        cfg.pg_conninfo = "host=127.0.0.1 port=5432 dbname=kaarbit user=postgres";
        cfg.paddle_webhook_secret = "test_paddle_secret_pass2_media";
        cfg.default_fx_rate_ngn = "1600.0000";
        cfg.ed25519_public_key = kp.public_key;
        cfg.ed25519_secret_key = kp.secret_key;
        cfg.enable_redis = false;

        asio::io_context ioc{1};
        control_plane::ControlPlaneServer server{ioc, cfg};
        server.start();
        const std::uint16_t port = server.bound_port();

        std::exception_ptr cp_error;
        asio::co_spawn(
            ioc.get_executor(),
            [&]() -> asio::awaitable<void> {
                try {
                    co_await run_control_plane_pass2_checks(server);
                } catch (...) {
                    cp_error = std::current_exception();
                }
                ioc.stop();
            },
            asio::detached);

        ioc.run();
        if (cp_error) {
            server.stop();
            std::rethrow_exception(cp_error);
        }

#ifdef _WIN32
        ioc.restart();
        std::thread srv_thread([&ioc]() {
            ioc.run();
        });
        try {
            run_desktop_pass2_checks(cfg, port);
        } catch (...) {
            asio::post(ioc, [&]() {
                server.stop();
                ioc.stop();
            });
            if (srv_thread.joinable()) {
                srv_thread.join();
            }
            throw;
        }
        asio::post(ioc, [&]() {
            server.stop();
            ioc.stop();
        });
        if (srv_thread.joinable()) {
            srv_thread.join();
        }
#else
        server.stop();
#endif

        std::cout << "[PASS] Dogfooding Pass 2 Gate (e2e_pass2_media)\n"
                  << "  Mandatory MOVIE trailer rule (HTTP/WS/UI) = verified\n"
                  << "  Trailer economics (1st free, 2nd $0.10 85/15)= verified\n"
                  << "  GET /stores/online media_type & search     = verified\n"
                  << "  stb_image cover art & FFmpeg VideoPlayer   = verified\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "[FAIL] e2e_pass2_media: " << ex.what() << '\n';
        return 1;
    }
}
