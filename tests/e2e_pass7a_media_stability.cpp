#include "desktop/audio_player.hpp"
#include "desktop/desktop_controller.hpp"
#include "desktop/media_preview.hpp"
#include "desktop/video_player.hpp"

#if defined(_MSC_VER)
#pragma warning(push, 0)
#endif
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/opt.h>
#include <libavutil/samplefmt.h>
}
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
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

void generate_pcm_wav_seconds(
    const std::filesystem::path& out_path,
    double seconds,
    std::uint32_t sample_rate = 22050U,
    std::uint16_t channels = 2U) {
    std::error_code ec;
    if (out_path.has_parent_path()) {
        std::filesystem::create_directories(out_path.parent_path(), ec);
    }
    const auto frames = static_cast<std::uint64_t>(std::max(1.0, std::floor(seconds * sample_rate)));
    const auto data_bytes = static_cast<std::uint32_t>(frames * channels * 2ULL);

    std::uint8_t hdr[44]{};
    std::memcpy(hdr, "RIFF", 4);
    write_le32(hdr + 4, 36U + data_bytes);
    std::memcpy(hdr + 8, "WAVE", 4);
    std::memcpy(hdr + 12, "fmt ", 4);
    write_le32(hdr + 16, 16U);
    write_le16(hdr + 20, 1U);
    write_le16(hdr + 22, channels);
    write_le32(hdr + 24, sample_rate);
    write_le32(hdr + 28, sample_rate * channels * 2U);
    write_le16(hdr + 32, static_cast<std::uint16_t>(channels * 2U));
    write_le16(hdr + 34, 16U);
    std::memcpy(hdr + 36, "data", 4);
    write_le32(hdr + 40, data_bytes);

    std::vector<std::int16_t> pcm(static_cast<std::size_t>(frames) * channels);
    for (std::uint64_t i = 0; i < frames; ++i) {
        const auto s = static_cast<std::int16_t>(
            12000.0 * std::sin(2.0 * 3.14159265358979 * 440.0 * static_cast<double>(i) / sample_rate));
        for (std::uint16_t ch = 0; ch < channels; ++ch) {
            pcm[static_cast<std::size_t>(i) * channels + ch] = s;
        }
    }

    std::ofstream ofs(out_path, std::ios::binary | std::ios::trunc);
    require(ofs.is_open(), "Failed to create test WAV: " + out_path.string());
    ofs.write(reinterpret_cast<const char*>(hdr), sizeof(hdr));
    ofs.write(reinterpret_cast<const char*>(pcm.data()), static_cast<std::streamsize>(data_bytes));
    ofs.flush();
    require(static_cast<bool>(ofs), "Failed to flush test WAV: " + out_path.string());
}

void generate_synthetic_video(
    const std::filesystem::path& out_path,
    int width,
    int height,
    int fps,
    int seconds,
    bool with_audio) {
    std::error_code ec;
    if (out_path.has_parent_path()) {
        std::filesystem::create_directories(out_path.parent_path(), ec);
    }

    const std::u8string u8 = out_path.u8string();
    const std::string utf8_path(reinterpret_cast<const char*>(u8.data()), u8.size());

    AVFormatContext* fmt_ctx = nullptr;
    require(avformat_alloc_output_context2(&fmt_ctx, nullptr, nullptr, utf8_path.c_str()) >= 0 && fmt_ctx != nullptr,
            "avformat_alloc_output_context2 failed for " + utf8_path);

    // Pick a video encoder that supports the requested dimensions (odd dims require PNG/FFV1/RAWVIDEO or MPEG4/H264).
    const AVCodec* v_codec = nullptr;
    AVPixelFormat v_pix_fmt = AV_PIX_FMT_YUV420P;
    if ((width % 2 != 0) || (height % 2 != 0)) {
        v_codec = avcodec_find_encoder(AV_CODEC_ID_PNG);
        if (v_codec != nullptr) {
            v_pix_fmt = AV_PIX_FMT_RGB24;
        }
    }
    if (v_codec == nullptr) {
        v_codec = avcodec_find_encoder(AV_CODEC_ID_MPEG4);
        v_pix_fmt = AV_PIX_FMT_YUV420P;
    }
    require(v_codec != nullptr, "No suitable FFmpeg video encoder found");

    AVStream* v_st = avformat_new_stream(fmt_ctx, nullptr);
    require(v_st != nullptr, "avformat_new_stream(video) failed");
    AVCodecContext* v_enc = avcodec_alloc_context3(v_codec);
    require(v_enc != nullptr, "avcodec_alloc_context3(video) failed");
    v_enc->codec_id = v_codec->id;
    v_enc->width = width;
    v_enc->height = height;
    v_enc->time_base = AVRational{1, fps};
    v_enc->framerate = AVRational{fps, 1};
    v_enc->pix_fmt = v_pix_fmt;
    if (v_codec->id == AV_CODEC_ID_MPEG4) {
        v_enc->bit_rate = 250000;
        v_enc->gop_size = fps;
    }
    if (fmt_ctx->oformat->flags & AVFMT_GLOBALHEADER) {
        v_enc->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
    }
    require(avcodec_open2(v_enc, v_codec, nullptr) >= 0, "avcodec_open2(video) failed");
    require(avcodec_parameters_from_context(v_st->codecpar, v_enc) >= 0, "avcodec_parameters_from_context(video) failed");
    v_st->time_base = v_enc->time_base;

    AVStream* a_st = nullptr;
    AVCodecContext* a_enc = nullptr;
    if (with_audio) {
        const AVCodec* a_codec = avcodec_find_encoder(AV_CODEC_ID_MP2);
        if (a_codec == nullptr) {
            a_codec = avcodec_find_encoder(AV_CODEC_ID_PCM_S16LE);
        }
        require(a_codec != nullptr, "No suitable FFmpeg audio encoder found for video-with-audio test");

        a_st = avformat_new_stream(fmt_ctx, nullptr);
        require(a_st != nullptr, "avformat_new_stream(audio) failed");
        a_enc = avcodec_alloc_context3(a_codec);
        require(a_enc != nullptr, "avcodec_alloc_context3(audio) failed");
        a_enc->sample_rate = 44100;
        av_channel_layout_default(&a_enc->ch_layout, 2);
        a_enc->sample_fmt = (a_codec->id == AV_CODEC_ID_MP2) ? AV_SAMPLE_FMT_S16 : AV_SAMPLE_FMT_S16;
        if (a_codec->id == AV_CODEC_ID_MP2) {
            a_enc->bit_rate = 128000;
        }
        a_enc->time_base = AVRational{1, a_enc->sample_rate};
        if (fmt_ctx->oformat->flags & AVFMT_GLOBALHEADER) {
            a_enc->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
        }
        require(avcodec_open2(a_enc, a_codec, nullptr) >= 0, "avcodec_open2(audio) failed");
        require(avcodec_parameters_from_context(a_st->codecpar, a_enc) >= 0, "avcodec_parameters_from_context(audio) failed");
        a_st->time_base = a_enc->time_base;
    }

    if (!(fmt_ctx->oformat->flags & AVFMT_NOFILE)) {
        require(avio_open(&fmt_ctx->pb, utf8_path.c_str(), AVIO_FLAG_WRITE) >= 0, "avio_open failed");
    }
    require(avformat_write_header(fmt_ctx, nullptr) >= 0, "avformat_write_header failed");

    AVPacket* pkt = av_packet_alloc();
    AVFrame* v_frame = av_frame_alloc();
    require(pkt != nullptr && v_frame != nullptr, "av_packet_alloc / av_frame_alloc failed");
    v_frame->format = v_enc->pix_fmt;
    v_frame->width = width;
    v_frame->height = height;
    require(av_frame_get_buffer(v_frame, 0) >= 0, "av_frame_get_buffer(video) failed");

    auto drain_encoder = [&](AVCodecContext* enc, AVStream* st) {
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

    const int num_frames = fps * seconds;
    for (int i = 0; i < num_frames; ++i) {
        require(av_frame_make_writable(v_frame) >= 0, "av_frame_make_writable(video) failed");
        if (v_pix_fmt == AV_PIX_FMT_RGB24) {
            for (int y = 0; y < height; ++y) {
                std::memset(
                    v_frame->data[0] + static_cast<std::size_t>(y) * v_frame->linesize[0],
                    static_cast<int>((i * 20 + y) & 0xFF),
                    static_cast<std::size_t>(width) * 3U);
            }
        } else {
            std::memset(v_frame->data[0], static_cast<int>((i * 15) & 0xFF), static_cast<std::size_t>(v_frame->linesize[0]) * height);
            std::memset(v_frame->data[1], 128, static_cast<std::size_t>(v_frame->linesize[1]) * (height / 2));
            std::memset(v_frame->data[2], 128, static_cast<std::size_t>(v_frame->linesize[2]) * (height / 2));
        }
        v_frame->pts = i;
        require(avcodec_send_frame(v_enc, v_frame) >= 0, "avcodec_send_frame(video) failed");
        drain_encoder(v_enc, v_st);
    }
    require(avcodec_send_frame(v_enc, nullptr) >= 0, "avcodec_send_frame(video flush) failed");
    drain_encoder(v_enc, v_st);

    if (with_audio && a_enc != nullptr && a_st != nullptr) {
        AVFrame* a_frame = av_frame_alloc();
        require(a_frame != nullptr, "av_frame_alloc(audio) failed");
        const int frame_samples = a_enc->frame_size > 0 ? a_enc->frame_size : 1024;
        a_frame->nb_samples = frame_samples;
        a_frame->format = a_enc->sample_fmt;
        a_frame->sample_rate = a_enc->sample_rate;
        av_channel_layout_copy(&a_frame->ch_layout, &a_enc->ch_layout);
        require(av_frame_get_buffer(a_frame, 0) >= 0, "av_frame_get_buffer(audio) failed");

        const int total_samples = a_enc->sample_rate * seconds;
        int written = 0;
        while (written < total_samples) {
            require(av_frame_make_writable(a_frame) >= 0, "av_frame_make_writable(audio) failed");
            auto* samples = reinterpret_cast<std::int16_t*>(a_frame->data[0]);
            for (int i = 0; i < frame_samples; ++i) {
                const auto s = static_cast<std::int16_t>(
                    8000.0 * std::sin(2.0 * 3.14159265358979 * 330.0 * static_cast<double>(written + i) / a_enc->sample_rate));
                samples[i * 2] = s;
                samples[i * 2 + 1] = s;
            }
            a_frame->pts = written;
            require(avcodec_send_frame(a_enc, a_frame) >= 0, "avcodec_send_frame(audio) failed");
            drain_encoder(a_enc, a_st);
            written += frame_samples;
        }
        require(avcodec_send_frame(a_enc, nullptr) >= 0, "avcodec_send_frame(audio flush) failed");
        drain_encoder(a_enc, a_st);
        av_frame_free(&a_frame);
        avcodec_free_context(&a_enc);
    }

    require(av_write_trailer(fmt_ctx) >= 0, "av_write_trailer failed");
    av_packet_free(&pkt);
    av_frame_free(&v_frame);
    avcodec_free_context(&v_enc);
    if (!(fmt_ctx->oformat->flags & AVFMT_NOFILE)) {
        avio_closep(&fmt_ctx->pb);
    }
    avformat_free_context(fmt_ctx);
}

void test_invalid_and_corrupt_video_inputs(const std::filesystem::path& temp_root) {
    const auto missing_path = temp_root / "does_not_exist.mp4";
    const auto empty_path = temp_root / "empty.mp4";
    const auto corrupt_path = temp_root / "corrupt.mp4";
    const auto wav_as_mp4 = temp_root / "audio_disguised.mp4";
    const auto truncated_path = temp_root / "truncated.mp4";

    {
        std::ofstream ofs(empty_path, std::ios::binary | std::ios::trunc);
        require(static_cast<bool>(ofs), "Failed to create empty.mp4");
    }
    {
        std::ofstream ofs(corrupt_path, std::ios::binary | std::ios::trunc);
        const char junk[256] = "NOT_A_VALID_MP4_HEADER_AND_RANDOM_GARBAGE_BYTES";
        ofs.write(junk, sizeof(junk));
    }
    generate_pcm_wav_seconds(wav_as_mp4, 1.0);
    {
        std::ofstream ofs(truncated_path, std::ios::binary | std::ios::trunc);
        const std::uint8_t ftyp[20] = {0, 0, 0, 20, 'f', 't', 'y', 'p', 'i', 's', 'o', 'm', 0, 0, 0, 1};
        ofs.write(reinterpret_cast<const char*>(ftyp), sizeof(ftyp));
    }

    const std::vector<std::filesystem::path> bad_inputs = {
        missing_path, empty_path, corrupt_path, wav_as_mp4, truncated_path,
    };

    for (const auto& bad : bad_inputs) {
        std::string err;
        desktop::VideoMediaInfo vinfo{};
        require(!desktop::VideoPlayer::verify_video_decodable(bad, vinfo, err) && !err.empty(),
                "verify_video_decodable should reject invalid input: " + bad.string());
        require(err.find('[') != std::string::npos && err.find(']') != std::string::npos,
                "Expected structured [stage] diagnostic in error: " + err);

        bool trimmed = false;
        const auto out_trim = temp_root / ("trim_fail_" + bad.filename().string());
        require(!desktop::trim_movie_trailer_60s(bad, out_trim, trimmed, err) && !err.empty(),
                "trim_movie_trailer_60s should fail cleanly on: " + bad.string());
        require(!std::filesystem::exists(out_trim),
                "Failed trim_movie_trailer_60s must not leave partial output: " + out_trim.string());

        desktop::VideoPlayer vp;
        require(!vp.load_file(bad, err) && !err.empty(),
                "VideoPlayer::load_file should fail cleanly on: " + bad.string());

        vp.load_file_async(bad, 60.0, true);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{5};
        while (vp.is_loading() && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds{10});
        }
        require(!vp.is_loading(), "Async load did not finish in time for: " + bad.string());
        std::string async_err;
        require(vp.consume_last_error(async_err) && !async_err.empty(),
                "Expected consume_last_error() to report error for: " + bad.string());
        require(!vp.status().loaded, "VideoPlayer must not be loaded after invalid async load");
    }
}

void test_edge_case_valid_videos_and_audio_uaf_fix(const std::filesystem::path& temp_root) {
    // 1. Odd resolution video (127x95)
    const auto odd_mkv = temp_root / "odd_127x95.mkv";
    generate_synthetic_video(odd_mkv, 127, 95, 10, 2, false);

    std::string err;
    desktop::VideoMediaInfo odd_info{};
    require(desktop::VideoPlayer::verify_video_decodable(odd_mkv, odd_info, err),
            "Odd resolution 127x95 verify_video_decodable failed: " + err);
    require(odd_info.width == 127 && odd_info.height == 95, "Expected 127x95 dimensions");

    {
        desktop::VideoPlayer vp;
        require(vp.load_file(odd_mkv, err), "VideoPlayer::load_file failed on 127x95: " + err);
        require(vp.play(), "VideoPlayer::play failed on 127x95");
        std::uint64_t serial = 0;
        std::vector<std::uint8_t> rgba;
        int w = 0;
        int h = 0;
        bool got_frame = false;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{4};
        while (std::chrono::steady_clock::now() < deadline) {
            if (vp.fetch_latest_frame_rgba(serial, rgba, w, h)) {
                got_frame = true;
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds{15});
        }
        require(got_frame && w == 127 && h == 95 && rgba.size() == 127U * 95U * 4U,
                "Failed to decode RGBA frame for odd 127x95 video");
        vp.unload();
    }

    // 2. Video WITH audio stream (exercises fixed in-place ma_device / ma_pcm_rb lifecycle)
    const auto av_mkv = temp_root / "video_with_audio.mkv";
    generate_synthetic_video(av_mkv, 128, 96, 10, 2, true);
    for (int iter = 0; iter < 3; ++iter) {
        desktop::VideoPlayer vp;
        require(vp.load_file(av_mkv, err), "VideoPlayer::load_file(with audio) failed: " + err);
        require(vp.play(), "VideoPlayer::play(with audio) failed");
        std::uint64_t serial = 0;
        std::vector<std::uint8_t> rgba;
        int w = 0;
        int h = 0;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{4};
        bool got_frame = false;
        while (std::chrono::steady_clock::now() < deadline) {
            if (vp.fetch_latest_frame_rgba(serial, rgba, w, h)) {
                got_frame = true;
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds{15});
        }
        require(got_frame && w == 128 && h == 96, "Failed to decode frame for video with audio");
        require(vp.seek(0.5), "Seek failed on video with audio");
        vp.pause();
        vp.unload();
    }

    // 3. Async load + immediate cancellation via unload()
    {
        desktop::VideoPlayer vp;
        vp.load_file_async(av_mkv, 60.0, true);
        vp.unload();
        require(!vp.is_loading() && !vp.status().loaded, "Expected clean async cancel via unload()");
    }

    // 4. trim_movie_trailer_60s same-path guard and pre-cancelled token guard
    {
        bool trimmed = false;
        require(!desktop::trim_movie_trailer_60s(av_mkv, av_mkv, trimmed, err),
                "trim_movie_trailer_60s must reject source == output");
        require(std::filesystem::exists(av_mkv) && std::filesystem::file_size(av_mkv) > 0ULL,
                "Source file must remain intact when source == output");

        std::atomic<bool> cancel_now{true};
        const auto cancelled_out = temp_root / "cancelled_trailer.mkv";
        require(!desktop::trim_movie_trailer_60s(
                    av_mkv, cancelled_out, trimmed, err, desktop::kMaxMovieTrailerSeconds, &cancel_now),
                "Pre-cancelled trim_movie_trailer_60s must return false");
        require(!std::filesystem::exists(cancelled_out),
                "Cancelled trim must not leave output file");
    }

    // 5. Video-only stream (no audio track) must succeed cleanly
    {
        const auto video_only_mkv = temp_root / "video_only_160x120.mkv";
        generate_synthetic_video(video_only_mkv, 160, 120, 12, 2, false);

        desktop::VideoMediaInfo vo_info{};
        require(desktop::VideoPlayer::verify_video_decodable(video_only_mkv, vo_info, err),
                "verify_video_decodable failed for video-only stream: " + err);
        require(!vo_info.has_audio && vo_info.width == 160 && vo_info.height == 120,
                "Expected 160x120 video-only metadata");

        desktop::VideoPlayer vp;
        require(vp.load_file(video_only_mkv, err), "VideoPlayer::load_file failed for video-only stream: " + err);
        require(!vp.status().has_audio, "Video-only stream must report has_audio == false");
        require(vp.play(), "VideoPlayer::play failed for video-only stream");

        std::uint64_t serial = 0;
        std::vector<std::uint8_t> rgba;
        int w = 0;
        int h = 0;
        int decoded_frames = 0;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{4};
        while (std::chrono::steady_clock::now() < deadline && decoded_frames < 3) {
            if (vp.fetch_latest_frame_rgba(serial, rgba, w, h)) {
                ++decoded_frames;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds{15});
        }
        require(decoded_frames >= 2 && w == 160 && h == 120,
                "Expected multiple decoded frames for video-only stream");
        require(vp.seek(0.5), "VideoPlayer::seek failed for video-only stream");
        std::string unexpected_err;
        require(!vp.consume_last_error(unexpected_err),
                "Unexpected error on video-only stream: " + unexpected_err);
        vp.unload();
    }

    // 6. Odd & non-multiple-of-16 dimensions: verify both 4-arg packed and 5-arg pitched stride
    {
        struct DimCase {
            int w;
            int h;
            const char* name;
        };
        const DimCase cases[] = {
            {127, 95, "odd_stride_127x95.mkv"},
            {133, 77, "odd_stride_133x77.mkv"},
            {198, 111, "non16_stride_198x111.mkv"},
        };
        for (const auto& dc : cases) {
            const auto p = temp_root / dc.name;
            generate_synthetic_video(p, dc.w, dc.h, 10, 1, false);
            desktop::VideoPlayer vp;
            require(vp.load_file(p, err), std::string("Failed to load ") + dc.name + ": " + err);
            require(vp.play(), std::string("Failed to play ") + dc.name);

            std::uint64_t serial = 0;
            std::vector<std::uint8_t> pitched_rgba;
            int w = 0;
            int h = 0;
            int pitch = 0;
            bool got_pitched = false;
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{4};
            while (std::chrono::steady_clock::now() < deadline) {
                if (vp.fetch_latest_frame_rgba(serial, pitched_rgba, w, h, pitch)) {
                    got_pitched = true;
                    break;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds{15});
            }
            require(got_pitched && w == dc.w && h == dc.h,
                    std::string("Failed pitched fetch for ") + dc.name);
            require(pitch >= dc.w * 4 && (pitch % 32) == 0,
                    std::string("Expected 32-byte aligned pitch for ") + dc.name);
            require(pitched_rgba.size() == static_cast<std::size_t>(pitch) * static_cast<std::size_t>(dc.h),
                    std::string("Unexpected pitched buffer size for ") + dc.name);
            // Verify first and last row alpha channel intact (no stride overwrite/corruption)
            const std::size_t last_row_off = static_cast<std::size_t>(dc.h - 1) * static_cast<std::size_t>(pitch);
            const std::size_t last_px_off = last_row_off + static_cast<std::size_t>(dc.w - 1) * 4U;
            require(pitched_rgba[3] == 255U && pitched_rgba[last_px_off + 3U] == 255U,
                    std::string("Corrupt RGBA alpha in first/last row for ") + dc.name);
            vp.unload();
        }
    }

    // 7. Rapid preview switching between video-only and audio+video clips
    {
        desktop::VideoPlayer vp;
        std::filesystem::path final_path;
        for (int i = 0; i < 6; ++i) {
            final_path = (i % 2 == 0) ? odd_mkv : av_mkv;
            vp.load_file_async(final_path, 60.0, true);
            if (i % 2 == 0) {
                std::this_thread::sleep_for(std::chrono::milliseconds{8});
            }
        }
        const auto load_deadline = std::chrono::steady_clock::now() + std::chrono::seconds{6};
        while (vp.is_loading() && std::chrono::steady_clock::now() < load_deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds{10});
        }
        require(!vp.is_loading(), "Rapid preview switching did not settle in time");
        std::string switch_err;
        require(!vp.consume_last_error(switch_err),
                "Rapid preview switching produced error: " + switch_err);
        const auto st = vp.status();
        require(st.loaded && st.current_path == final_path,
                "Rapid preview switching did not land on final clip");
        require(st.width == 128 && st.height == 96,
                "Final clip after rapid switching should be 128x96");

        std::uint64_t serial = 0;
        std::vector<std::uint8_t> rgba;
        int w = 0;
        int h = 0;
        bool got_final = false;
        const auto frame_deadline = std::chrono::steady_clock::now() + std::chrono::seconds{4};
        while (std::chrono::steady_clock::now() < frame_deadline) {
            if (vp.fetch_latest_frame_rgba(serial, rgba, w, h)) {
                got_final = true;
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds{15});
        }
        require(got_final && w == 128 && h == 96,
                "Final clip after rapid switching did not produce valid frame");
        vp.unload();
    }

    // 8. UTF-8 non-ASCII Windows path support
    {
        const auto utf8_mkv = temp_root / std::filesystem::path(u8"caf\u00e9_preview_\u2014_test.mkv");
        generate_synthetic_video(utf8_mkv, 128, 96, 10, 1, false);
        desktop::VideoMediaInfo u_info{};
        require(desktop::VideoPlayer::verify_video_decodable(utf8_mkv, u_info, err),
                "verify_video_decodable failed on UTF-8 path: " + err);
        desktop::VideoPlayer vp;
        require(vp.load_file(utf8_mkv, err), "VideoPlayer::load_file failed on UTF-8 path: " + err);
        vp.unload();
    }
}

void test_music_preview_30s_capping_and_single_preview(const std::filesystem::path& temp_root) {
    const auto track_a = temp_root / "track_a_45s.wav";
    const auto track_b = temp_root / "track_b_40s.wav";
    const auto preview_a = temp_root / "preview_a_30s.wav";
    generate_pcm_wav_seconds(track_a, 45.0, 22050U, 2U);
    generate_pcm_wav_seconds(track_b, 40.0, 22050U, 2U);

    std::string err;
    require(desktop::generate_music_preview_30s(track_a, preview_a, err),
            "generate_music_preview_30s failed: " + err);
    double dur_a = 0.0;
    require(desktop::probe_media_duration_seconds(preview_a, dur_a, err),
            "probe_media_duration_seconds failed: " + err);
    require(dur_a <= 30.05 && dur_a >= 29.5,
            "Generated music preview must be capped at 30.0s, got: " + std::to_string(dur_a));

    desktop::AudioPlayer ap;
    require(ap.load_file(track_a, err), "AudioPlayer::load_file(track_a) failed: " + err);
    ap.set_preview_cap_seconds(30.0F);
    require(ap.status().length_seconds <= 30.05F,
            "AudioPlayer status().length_seconds must be capped at 30s");
    require(ap.seek(40.0F), "AudioPlayer::seek failed");
    require(ap.status().cursor_seconds <= 30.05F,
            "AudioPlayer seek past 30s cap must clamp cursor to <= 30s");

    // Verify auto-stop at preview cap (using 0.25s cap so test runs quickly).
    require(ap.seek(0.0F), "AudioPlayer::seek(0) failed");
    ap.set_preview_cap_seconds(0.25F);
    require(ap.play(), "AudioPlayer::play failed");

    bool stopped_at_cap = false;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{2};
    while (std::chrono::steady_clock::now() < deadline) {
        if (ap.is_headless()) {
            (void)ap.step_headless_frames(2205ULL);
        } else {
            std::this_thread::sleep_for(std::chrono::milliseconds{40});
        }
        const auto st = ap.status();
        if (!st.playing && st.at_end && st.cursor_seconds <= 0.30F) {
            stopped_at_cap = true;
            break;
        }
    }
    require(stopped_at_cap, "AudioPlayer did not auto-stop cleanly at preview cap");

    // Verify single-preview switching: loading & playing track_b replaces track_a cleanly.
    require(ap.load_file(track_b, err), "AudioPlayer::load_file(track_b) failed: " + err);
    ap.set_preview_cap_seconds(30.0F);
    require(ap.play(), "AudioPlayer::play(track_b) failed");
    const auto st_b = ap.status();
    require(st_b.loaded && st_b.current_path == track_b && st_b.length_seconds <= 30.05F,
            "Single-preview switch to track_b failed");
    ap.stop();
}

void test_offthread_seller_mount_error_toast(const std::filesystem::path& temp_root) {
    desktop::DesktopController ctrl;
    const auto movie_dir = temp_root / "bad_movie_pack";
    std::filesystem::create_directories(movie_dir);
    generate_synthetic_video(movie_dir / "main.mp4", 128, 96, 10, 1, false);
    const auto corrupt_trailer = temp_root / "corrupt_trailer.mp4";
    {
        std::ofstream ofs(corrupt_trailer, std::ios::binary | std::ios::trunc);
        ofs << "corrupt";
    }

    std::string err;
    require(ctrl.start_seller_mount_pack_async(
                desktop::SellerMountPackRequest{
                    .pack_id = desktop::DesktopController::generate_uuid_v4(),
                    .folder_path = movie_dir,
                    .title = "Corrupt Trailer Test",
                    .artist = "Test",
                    .price_cents = 1000,
                    .media_type = "MOVIE",
                    .trailer_file_path = corrupt_trailer,
                    .tags = {"Sci-Fi"},
                },
                err),
            "start_seller_mount_pack_async failed to launch: " + err);
    require(ctrl.wait_for_mount_completion(std::chrono::seconds{5}),
            "Off-thread mount worker did not complete in time");
    const auto mp = ctrl.mount_progress();
    require(!mp.active && mp.failed && !mp.error_message.empty(),
            "Expected off-thread mount to fail cleanly with error_message");
    const auto toasts = ctrl.active_toasts();
    require(!toasts.empty() && toasts.back().event_type == "error",
            "Expected visible error toast when off-thread mount fails");
}

} // namespace

int main() {
    const auto temp_root = std::filesystem::temp_directory_path() /
                           ("kaarbit_pass7a_" + desktop::DesktopController::generate_uuid_v4());
    struct CleanupGuard {
        std::filesystem::path p;
        ~CleanupGuard() {
            std::error_code ec;
            std::filesystem::remove_all(p, ec);
        }
    } cleanup{temp_root};

    try {
        std::filesystem::create_directories(temp_root);
        test_invalid_and_corrupt_video_inputs(temp_root);
        test_edge_case_valid_videos_and_audio_uaf_fix(temp_root);
        test_music_preview_30s_capping_and_single_preview(temp_root);
        test_offthread_seller_mount_error_toast(temp_root);

        std::cout << "[PASS] Pass 7A Media Stability (e2e_pass7a_media_stability)\n"
                  << "  Invalid/corrupt/empty video rejection    = verified\n"
                  << "  Odd-res (127x95) + audio-video UAF fix   = verified\n"
                  << "  30s music preview cap & single-preview   = verified\n"
                  << "  Off-thread mount worker error toast      = verified\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "[FAIL] e2e_pass7a_media_stability: " << ex.what() << '\n';
        return 1;
    }
}
