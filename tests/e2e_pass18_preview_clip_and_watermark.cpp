#include "desktop/desktop_controller.hpp"
#include "desktop/media_preview.hpp"
#include "desktop/video_player.hpp"
#include "libcore.h"

#if defined(_MSC_VER)
#pragma warning(push, 0)
#endif
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libavutil/dict.h>
}
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

void require(bool cond, const std::string& msg) {
    if (!cond) {
        throw std::runtime_error(msg);
    }
}

void write_le16(std::uint8_t* p, std::uint16_t v) noexcept {
    p[0] = static_cast<std::uint8_t>(v & 0xFFU);
    p[1] = static_cast<std::uint8_t>((v >> 8U) & 0xFFU);
}

void write_le32(std::uint8_t* p, std::uint32_t v) noexcept {
    p[0] = static_cast<std::uint8_t>(v & 0xFFU);
    p[1] = static_cast<std::uint8_t>((v >> 8U) & 0xFFU);
    p[2] = static_cast<std::uint8_t>((v >> 16U) & 0xFFU);
    p[3] = static_cast<std::uint8_t>((v >> 24U) & 0xFFU);
}

void generate_pcm_wav_seconds(
    const std::filesystem::path& path,
    std::uint32_t seconds,
    std::uint32_t sample_rate = 22050U) {
    constexpr std::uint16_t kChannels = 2U;
    const std::uint32_t num_frames = seconds * sample_rate;
    const std::uint32_t data_bytes = num_frames * kChannels * 2U;

    std::vector<std::uint8_t> buf(44U + data_bytes, 0U);
    std::memcpy(buf.data(), "RIFF", 4);
    write_le32(buf.data() + 4, 36U + data_bytes);
    std::memcpy(buf.data() + 8, "WAVE", 4);
    std::memcpy(buf.data() + 12, "fmt ", 4);
    write_le32(buf.data() + 16, 16U);
    write_le16(buf.data() + 20, 1U);
    write_le16(buf.data() + 22, kChannels);
    write_le32(buf.data() + 24, sample_rate);
    write_le32(buf.data() + 28, sample_rate * kChannels * 2U);
    write_le16(buf.data() + 32, static_cast<std::uint16_t>(kChannels * 2U));
    write_le16(buf.data() + 34, 16U);
    std::memcpy(buf.data() + 36, "data", 4);
    write_le32(buf.data() + 40, data_bytes);

    constexpr double kPi = 3.14159265358979323846;
    for (std::uint32_t f = 0; f < num_frames; ++f) {
        const double t = static_cast<double>(f) / static_cast<double>(sample_rate);
        const auto s = static_cast<std::int16_t>(std::sin(2.0 * kPi * 440.0 * t) * 10000.0);
        const auto us = static_cast<std::uint16_t>(s);
        const std::size_t off = 44U + static_cast<std::size_t>(f) * 4U;
        write_le16(buf.data() + off, us);
        write_le16(buf.data() + off + 2U, us);
    }

    std::filesystem::create_directories(path.parent_path());
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    require(static_cast<bool>(ofs), "Failed to create WAV fixture");
    ofs.write(reinterpret_cast<const char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
    ofs.flush();
}

void generate_video_seconds(
    const std::filesystem::path& video_path,
    int w,
    int h,
    int fps,
    int seconds,
    const std::string& metadata_comment = {}) {
    std::filesystem::create_directories(video_path.parent_path());
    const std::string out_str = video_path.string();
    const int num_frames = fps * seconds;

    AVFormatContext* fmt_ctx = nullptr;
    require(avformat_alloc_output_context2(&fmt_ctx, nullptr, nullptr, out_str.c_str()) >= 0 && fmt_ctx,
            "avformat_alloc_output_context2 failed for " + out_str);
    const AVCodec* codec = avcodec_find_encoder(AV_CODEC_ID_MPEG4);
    if (!codec) {
        codec = avcodec_find_encoder(fmt_ctx->oformat->video_codec);
    }
    require(codec != nullptr, "No video encoder available");

    AVStream* st = avformat_new_stream(fmt_ctx, nullptr);
    require(st != nullptr, "avformat_new_stream failed");
    st->id = 0;
    st->time_base = AVRational{1, fps};

    AVCodecContext* enc = avcodec_alloc_context3(codec);
    require(enc != nullptr, "avcodec_alloc_context3 failed");
    enc->codec_id = codec->id;
    enc->bit_rate = 100000;
    enc->width = w;
    enc->height = h;
    enc->time_base = AVRational{1, fps};
    enc->framerate = AVRational{fps, 1};
    enc->gop_size = fps;
    enc->max_b_frames = 0;
    enc->pix_fmt = AV_PIX_FMT_YUV420P;
    if (fmt_ctx->oformat->flags & AVFMT_GLOBALHEADER) {
        enc->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
    }

    require(avcodec_open2(enc, codec, nullptr) >= 0, "avcodec_open2 failed");
    require(avcodec_parameters_from_context(st->codecpar, enc) >= 0, "avcodec_parameters_from_context failed");
    if (!metadata_comment.empty()) {
        (void)av_dict_set(&fmt_ctx->metadata, "comment", metadata_comment.c_str(), 0);
    }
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

    auto flush_pkts = [&]() {
        while (true) {
            const int rc = avcodec_receive_packet(enc, pkt);
            if (rc == AVERROR(EAGAIN) || rc == AVERROR_EOF) break;
            require(rc >= 0, "avcodec_receive_packet failed");
            av_packet_rescale_ts(pkt, enc->time_base, st->time_base);
            pkt->stream_index = st->index;
            require(av_interleaved_write_frame(fmt_ctx, pkt) >= 0, "av_interleaved_write_frame failed");
            av_packet_unref(pkt);
        }
    };

    for (int i = 0; i < num_frames; ++i) {
        require(av_frame_make_writable(frame) >= 0, "av_frame_make_writable failed");
        std::memset(frame->data[0], static_cast<int>(i & 0xFF), static_cast<std::size_t>(frame->linesize[0]) * h);
        std::memset(frame->data[1], 128, static_cast<std::size_t>(frame->linesize[1]) * (h / 2));
        std::memset(frame->data[2], 128, static_cast<std::size_t>(frame->linesize[2]) * (h / 2));
        frame->pts = i;
        require(avcodec_send_frame(enc, frame) >= 0, "avcodec_send_frame failed");
        flush_pkts();
    }
    require(avcodec_send_frame(enc, nullptr) >= 0, "avcodec_send_frame(flush) failed");
    flush_pkts();
    require(av_write_trailer(fmt_ctx) >= 0, "av_write_trailer failed");

    av_packet_free(&pkt);
    av_frame_free(&frame);
    avcodec_free_context(&enc);
    if (!(fmt_ctx->oformat->flags & AVFMT_NOFILE)) {
        avio_closep(&fmt_ctx->pb);
    }
    avformat_free_context(fmt_ctx);
}

void write_dummy_bytes(const std::filesystem::path& path, const std::vector<std::uint8_t>& bytes) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    require(static_cast<bool>(ofs), "Failed to open fixture for write: " + path.string());
    ofs.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    ofs.flush();
}

} // namespace

int main() {
    try {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        const auto temp_root = std::filesystem::temp_directory_path() / ("kaarbit_pass18_" + std::to_string(stamp));
        std::filesystem::create_directories(temp_root);

        struct Cleanup {
            std::filesystem::path root;
            ~Cleanup() {
                std::error_code ec;
                std::filesystem::remove_all(root, ec);
            }
        } cleanup{temp_root};

        std::string err;

        // ------------------------------------------------------------------
        // 1. Hard-Cap Video Previews to <= 120 seconds (MP4 & MKV)
        // ------------------------------------------------------------------
        const auto long_mp4 = temp_root / "episode_150s.mp4";
        const auto long_mkv = temp_root / "episode_150s.mkv";
        const auto short_mp4 = temp_root / "clip_18s.mp4";
        generate_video_seconds(long_mp4, 128, 96, 5, 150);
        generate_video_seconds(long_mkv, 128, 96, 5, 150);
        generate_video_seconds(short_mp4, 128, 96, 5, 18);

        double src_mp4_dur = 0.0;
        require(desktop::probe_media_duration_seconds(long_mp4, src_mp4_dur, err),
                "Failed probing 150s MP4: " + err);
        require(src_mp4_dur >= 145.0, "Expected >= 145s source MP4, got " + std::to_string(src_mp4_dur));

        const auto clipped_mp4 = temp_root / "preview_mp4_capped.mp4";
        bool mp4_trimmed = false;
        require(desktop::clip_video_preview_120s(long_mp4, clipped_mp4, mp4_trimmed, err),
                "clip_video_preview_120s(MP4) failed: " + err);
        require(mp4_trimmed, "150s MP4 MUST be trimmed");

        double capped_mp4_dur = 0.0;
        require(desktop::probe_media_duration_seconds(clipped_mp4, capped_mp4_dur, err),
                "Failed probing clipped MP4: " + err);
        require(capped_mp4_dur <= 120.2 && capped_mp4_dur >= 117.0,
                "Clipped MP4 preview must be <= 120s (got " + std::to_string(capped_mp4_dur) + "s)");
        desktop::VideoMediaInfo mp4_vinfo{};
        require(desktop::VideoPlayer::verify_video_decodable(clipped_mp4, mp4_vinfo, err),
                "Clipped 120s MP4 must remain decodable: " + err);

        const auto clipped_mkv = temp_root / "preview_mkv_capped.mkv";
        bool mkv_trimmed = false;
        require(desktop::clip_video_preview_120s(long_mkv, clipped_mkv, mkv_trimmed, err),
                "clip_video_preview_120s(MKV) failed: " + err);
        require(mkv_trimmed, "150s MKV MUST be trimmed");

        double capped_mkv_dur = 0.0;
        require(desktop::probe_media_duration_seconds(clipped_mkv, capped_mkv_dur, err),
                "Failed probing clipped MKV: " + err);
        require(capped_mkv_dur <= 120.2 && capped_mkv_dur >= 117.0,
                "Clipped MKV preview must be <= 120s (got " + std::to_string(capped_mkv_dur) + "s)");
        desktop::VideoMediaInfo mkv_vinfo{};
        require(desktop::VideoPlayer::verify_video_decodable(clipped_mkv, mkv_vinfo, err),
                "Clipped 120s MKV must remain decodable: " + err);

        // Short video (< 120s) is served up to its actual length without clipping.
        const auto clipped_short = temp_root / "preview_short.mp4";
        bool short_trimmed = true;
        require(desktop::clip_video_preview_120s(short_mp4, clipped_short, short_trimmed, err),
                "clip_video_preview_120s(short) failed: " + err);
        require(!short_trimmed, "18s video should not require trimming");
        double short_dur = 0.0;
        require(desktop::probe_media_duration_seconds(clipped_short, short_dur, err),
                "Failed probing short preview: " + err);
        require(short_dur >= 17.0 && short_dur <= 19.5,
                "Short preview duration mismatch: " + std::to_string(short_dur));

        // ------------------------------------------------------------------
        // 2. Multi-Format Watermark / Fingerprint Verification (Video & Audio)
        // ------------------------------------------------------------------
        desktop::DesktopController controller;
        const std::string receipt_uuid = "11223344-5566-4778-899a-aabbccddeeff";

        // 2a. Clean unwatermarked MP4 / MKV / WAV MUST fail verification.
        const auto clean_wav = temp_root / "clean_track.wav";
        generate_pcm_wav_seconds(clean_wav, 3U, 22050U);

        require(!controller.verify_watermark(short_mp4).verified,
                "Clean unwatermarked MP4 must NOT verify");
        require(!controller.verify_watermark(clipped_mkv).verified,
                "Clean unwatermarked MKV must NOT verify");
        require(!controller.verify_watermark(clean_wav).verified,
                "Clean unwatermarked WAV must NOT verify");

        // 2b. Watermarked MP4 & MKV verify cleanly AND remain 100% FFmpeg-decodable!
        const auto wm_mp4 = temp_root / "watermarked_clip.mp4";
        require(core_embed_media_watermark(short_mp4.string().c_str(), wm_mp4.string().c_str(), receipt_uuid.c_str()) == 0,
                "core_embed_media_watermark(MP4) failed");
        const auto mp4_wm_res = controller.verify_watermark(wm_mp4);
        require(mp4_wm_res.checked && mp4_wm_res.verified && mp4_wm_res.receipt_id == receipt_uuid,
                "Watermarked MP4 verification failed: " + mp4_wm_res.detail);
        require(desktop::VideoPlayer::verify_video_decodable(wm_mp4, mp4_vinfo, err),
                "Watermarked MP4 must remain decodable by FFmpeg: " + err);

        const auto wm_mkv = temp_root / "watermarked_clip.mkv";
        require(core_embed_media_watermark(clipped_mkv.string().c_str(), wm_mkv.string().c_str(), receipt_uuid.c_str()) == 0,
                "core_embed_media_watermark(MKV) failed");
        const auto mkv_wm_res = controller.verify_watermark(wm_mkv);
        require(mkv_wm_res.checked && mkv_wm_res.verified && mkv_wm_res.receipt_id == receipt_uuid,
                "Watermarked MKV verification failed: " + mkv_wm_res.detail);
        require(desktop::VideoPlayer::verify_video_decodable(wm_mkv, mkv_vinfo, err),
                "Watermarked MKV must remain decodable by FFmpeg: " + err);

        // 2c. Watermarked 16-bit PCM WAV (spread-spectrum DSP) verifies cleanly.
        const auto wm_wav = temp_root / "watermarked_track.wav";
        require(core_embed_media_watermark(clean_wav.string().c_str(), wm_wav.string().c_str(), receipt_uuid.c_str()) == 0,
                "core_embed_media_watermark(WAV) failed");
        const auto wav_wm_res = controller.verify_watermark(wm_wav);
        require(wav_wm_res.checked && wav_wm_res.verified && wav_wm_res.receipt_id == receipt_uuid,
                "Watermarked WAV verification failed: " + wav_wm_res.detail);

        // 2d. All other supported video & audio extensions (.webm, .mov, .avi, .m4v, .mp3, .flac, .aac, .ogg, .m4a, .opus)
        const std::vector<std::string> extra_exts = {
            ".webm", ".mov", ".avi", ".m4v", ".mp3", ".flac", ".aac", ".ogg", ".m4a", ".opus",
        };
        for (const auto& ext : extra_exts) {
            const auto src_f = temp_root / ("sample_clean" + ext);
            const auto wm_f = temp_root / ("sample_wm" + ext);
            std::vector<std::uint8_t> payload(256U, 0x5AU);
            if (ext == ".avi") {
                std::memcpy(payload.data(), "RIFF", 4);
                write_le32(payload.data() + 4, static_cast<std::uint32_t>(payload.size() - 8U));
                std::memcpy(payload.data() + 8, "AVI ", 4);
            }
            write_dummy_bytes(src_f, payload);
            require(!controller.verify_watermark(src_f).verified,
                    "Clean " + ext + " must not falsely verify");
            require(core_embed_media_watermark(src_f.string().c_str(), wm_f.string().c_str(), receipt_uuid.c_str()) == 0,
                    "core_embed_media_watermark failed for " + ext);
            const auto res = controller.verify_watermark(wm_f);
            require(res.checked && res.verified && res.receipt_id == receipt_uuid,
                    "Watermark verify failed for " + ext + ": " + res.detail);
        }

        // 2e. Tampered MAC/CRC in watermarked MP4 MUST fail verification.
        {
            std::fstream tamper(wm_mp4, std::ios::binary | std::ios::in | std::ios::out);
            require(static_cast<bool>(tamper), "Failed to open wm_mp4 for tamper test");
            tamper.seekg(-1, std::ios::end);
            char last_byte = 0;
            tamper.read(&last_byte, 1);
            last_byte ^= 0xFF;
            tamper.seekp(-1, std::ios::end);
            tamper.write(&last_byte, 1);
            tamper.flush();
        }
        require(!controller.verify_watermark(wm_mp4).verified,
                "Tampered watermarked MP4 must FAIL verification");

        std::cout << "[PASS] e2e_pass18_preview_clip_and_watermark: 120s video preview cap (MP4/MKV) + multi-format video/audio watermark verification\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "[FAIL] e2e_pass18_preview_clip_and_watermark: " << ex.what() << "\n";
        return 1;
    }
}
