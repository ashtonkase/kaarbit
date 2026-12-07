#include "desktop/media_preview.hpp"
#include "desktop/video_player.hpp"

#if defined(_MSC_VER)
#pragma warning(push, 0)
#endif
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libavutil/dict.h>
#include <libavutil/mathematics.h>
}
#include <miniaudio.h>
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iostream>
#include <string_view>
#include <system_error>
#include <vector>

namespace desktop {

namespace {

constexpr int kMaxVideoDimension = 16384;

bool is_cancelled(const std::atomic<bool>* cancel_flag) noexcept {
    return cancel_flag != nullptr && cancel_flag->load(std::memory_order_acquire);
}

std::string path_to_utf8(const std::filesystem::path& p) {
    const std::u8string u8 = p.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

std::string format_preview_error(std::string_view stage, const std::string& detail) {
    std::string msg = "[" + std::string(stage) + "] " + detail;
    std::cerr << "[MediaPreview] " << msg << '\n';
    return msg;
}

int ffmpeg_interrupt_cb(void* opaque) noexcept {
    const auto* cancel_flag = static_cast<const std::atomic<bool>*>(opaque);
    return is_cancelled(cancel_flag) ? 1 : 0;
}

std::string av_err_str(int errnum) {
    char buf[AV_ERROR_MAX_STRING_SIZE]{};
    av_strerror(errnum, buf, sizeof(buf));
    return std::string(buf);
}

std::string lowercase_ext(const std::filesystem::path& p) {
    std::string ext = p.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return ext;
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

bool write_pcm16_wav(
    const std::filesystem::path& out_path,
    std::uint32_t sample_rate,
    std::uint16_t channels,
    const std::int16_t* samples,
    std::uint64_t frame_count,
    std::string& out_error) {
    std::error_code ec;
    if (out_path.has_parent_path()) {
        std::filesystem::create_directories(out_path.parent_path(), ec);
        if (ec) {
            out_error = "Failed to create preview output directory: " + ec.message();
            return false;
        }
    }

    const std::uint64_t data_bytes64 = frame_count * static_cast<std::uint64_t>(channels) * 2ULL;
    if (data_bytes64 > 0x7FFFFFF0ULL) {
        out_error = "Preview WAV exceeds 2 GiB RIFF limit";
        return false;
    }
    const auto data_bytes = static_cast<std::uint32_t>(data_bytes64);

    std::uint8_t hdr[44]{};
    std::memcpy(hdr, "RIFF", 4);
    write_le32(hdr + 4, 36U + data_bytes);
    std::memcpy(hdr + 8, "WAVE", 4);
    std::memcpy(hdr + 12, "fmt ", 4);
    write_le32(hdr + 16, 16U);
    write_le16(hdr + 20, 1U);
    write_le16(hdr + 22, channels);
    write_le32(hdr + 24, sample_rate);
    write_le32(hdr + 28, sample_rate * static_cast<std::uint32_t>(channels) * 2U);
    write_le16(hdr + 32, static_cast<std::uint16_t>(channels * 2U));
    write_le16(hdr + 34, 16U);
    std::memcpy(hdr + 36, "data", 4);
    write_le32(hdr + 40, data_bytes);

    std::ofstream ofs(out_path, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        out_error = "Failed to open preview WAV for write: " + out_path.string();
        return false;
    }
    ofs.write(reinterpret_cast<const char*>(hdr), sizeof(hdr));
    if (data_bytes > 0U && samples != nullptr) {
        ofs.write(reinterpret_cast<const char*>(samples), static_cast<std::streamsize>(data_bytes));
    }
    ofs.flush();
    if (!ofs) {
        out_error = "Failed to flush preview WAV: " + out_path.string();
        return false;
    }
    return true;
}

bool slice_pcm_wav_with_miniaudio(
    const std::filesystem::path& source_audio_path,
    const std::filesystem::path& output_wav_path,
    double max_seconds,
    std::string& out_error,
    const std::atomic<bool>* cancel_flag = nullptr) {
    if (is_cancelled(cancel_flag)) {
        out_error = "Audio preview generation cancelled";
        return false;
    }

    ma_decoder decoder{};
    ma_decoder_config dec_cfg = ma_decoder_config_init(ma_format_s16, 0, 0);
    const std::wstring wpath = source_audio_path.wstring();
    ma_result res = ma_decoder_init_file_w(wpath.c_str(), &dec_cfg, &decoder);
    if (res != MA_SUCCESS) {
        out_error = "miniaudio failed to open audio for 30s preview: " + source_audio_path.string();
        return false;
    }

    const ma_uint32 sample_rate = decoder.outputSampleRate;
    const ma_uint32 channels = decoder.outputChannels;
    if (sample_rate < 1000U || sample_rate > 384000U || channels == 0U || channels > 16U) {
        ma_decoder_uninit(&decoder);
        out_error = "Unsupported audio format parameters in " + source_audio_path.string();
        return false;
    }

    const auto max_frames = static_cast<ma_uint64>(
        std::max(1.0, std::floor(max_seconds * static_cast<double>(sample_rate))));

    std::vector<std::int16_t> pcm;
    ma_uint64 known_total_frames = 0;
    ma_uint64 target_frames = max_frames;
    if (ma_decoder_get_length_in_pcm_frames(&decoder, &known_total_frames) == MA_SUCCESS &&
        known_total_frames > 0ULL) {
        target_frames = std::min(known_total_frames, max_frames);
    }

    constexpr ma_uint64 kChunkFrames = 16384ULL;
    std::vector<std::int16_t> chunk(static_cast<std::size_t>(kChunkFrames) * channels);
    ma_uint64 total_frames = 0;
    bool cancelled = false;
    while (total_frames < target_frames) {
        if (is_cancelled(cancel_flag)) {
            cancelled = true;
            break;
        }
        const ma_uint64 to_read = std::min<ma_uint64>(kChunkFrames, target_frames - total_frames);
        ma_uint64 frames_read = 0;
        const ma_result rrc = ma_decoder_read_pcm_frames(&decoder, chunk.data(), to_read, &frames_read);
        if (frames_read == 0ULL) {
            break;
        }
        pcm.insert(
            pcm.end(),
            chunk.begin(),
            chunk.begin() + static_cast<std::ptrdiff_t>(frames_read * channels));
        total_frames += frames_read;
        if (rrc != MA_SUCCESS) {
            break;
        }
    }

    ma_decoder_uninit(&decoder);

    if (cancelled || is_cancelled(cancel_flag)) {
        std::error_code rm_ec;
        std::filesystem::remove(output_wav_path, rm_ec);
        out_error = "Audio preview generation cancelled";
        return false;
    }

    if (total_frames == 0ULL) {
        out_error = "Audio file contained 0 decodable PCM frames: " + source_audio_path.string();
        return false;
    }

    if (!write_pcm16_wav(
            output_wav_path,
            sample_rate,
            static_cast<std::uint16_t>(channels),
            pcm.data(),
            total_frames,
            out_error)) {
        std::error_code rm_ec;
        std::filesystem::remove(output_wav_path, rm_ec);
        return false;
    }
    return true;
}

struct AvFormatInputGuard {
    AVFormatContext* ctx{nullptr};
    ~AvFormatInputGuard() {
        reset();
    }
    void reset() noexcept {
        if (ctx != nullptr) {
            avformat_close_input(&ctx);
        }
    }
};

struct AvFormatOutputGuard {
    AVFormatContext* ctx{nullptr};
    ~AvFormatOutputGuard() {
        reset();
    }
    void reset() noexcept {
        if (ctx != nullptr) {
            if (ctx->oformat != nullptr && !(ctx->oformat->flags & AVFMT_NOFILE) && ctx->pb != nullptr) {
                avio_closep(&ctx->pb);
            }
            avformat_free_context(ctx);
            ctx = nullptr;
        }
    }
};

struct AvPacketGuard {
    AVPacket* pkt{nullptr};
    ~AvPacketGuard() {
        if (pkt != nullptr) {
            av_packet_free(&pkt);
        }
    }
};

bool open_ffmpeg_input(
    const std::filesystem::path& input_path,
    AvFormatInputGuard& out_guard,
    const std::atomic<bool>* cancel_flag,
    std::string& out_error) {
    if (is_cancelled(cancel_flag)) {
        out_error = "Media operation cancelled";
        return false;
    }
    if (cancel_flag != nullptr) {
        out_guard.ctx = avformat_alloc_context();
        if (out_guard.ctx == nullptr) {
            out_error = format_preview_error("open_input", "avformat_alloc_context failed");
            return false;
        }
        out_guard.ctx->interrupt_callback.callback = &ffmpeg_interrupt_cb;
        out_guard.ctx->interrupt_callback.opaque = const_cast<std::atomic<bool>*>(cancel_flag);
    }

    const std::string in_utf8 = path_to_utf8(input_path);
    int rc = avformat_open_input(&out_guard.ctx, in_utf8.c_str(), nullptr, nullptr);
    if (rc < 0 || out_guard.ctx == nullptr) {
        out_error = is_cancelled(cancel_flag)
            ? "Media operation cancelled"
            : format_preview_error("open_input", "avformat_open_input(" + in_utf8 + ") failed: " + av_err_str(rc));
        return false;
    }
    rc = avformat_find_stream_info(out_guard.ctx, nullptr);
    if (rc < 0) {
        out_error = is_cancelled(cancel_flag)
            ? "Media operation cancelled"
            : format_preview_error("find_stream", "avformat_find_stream_info(" + in_utf8 + ") failed: " + av_err_str(rc));
        return false;
    }
    return true;
}

bool remux_stream_copy_capped(
    const std::filesystem::path& source_path,
    const std::filesystem::path& output_path,
    double max_seconds,
    bool enable_faststart,
    bool require_video_stream,
    std::string& out_error,
    const std::atomic<bool>* cancel_flag = nullptr) {
    std::error_code ec;
    if (std::filesystem::exists(output_path, ec) &&
        std::filesystem::equivalent(source_path, output_path, ec)) {
        out_error = "Preview output path cannot match source media path";
        return false;
    }
    if (output_path.has_parent_path()) {
        std::filesystem::create_directories(output_path.parent_path(), ec);
        if (ec) {
            out_error = "Failed to create output directory: " + ec.message();
            return false;
        }
    }

    AvFormatInputGuard in_guard{};
    if (!open_ffmpeg_input(source_path, in_guard, cancel_flag, out_error)) {
        return false;
    }
    if (in_guard.ctx == nullptr || in_guard.ctx->streams == nullptr || in_guard.ctx->nb_streams == 0U) {
        out_error = format_preview_error("find_stream", "Media file contains no streams: " + path_to_utf8(source_path));
        return false;
    }

    AvFormatOutputGuard out_guard{};
    const std::string out_utf8 = path_to_utf8(output_path);
    int rc = avformat_alloc_output_context2(&out_guard.ctx, nullptr, nullptr, out_utf8.c_str());
    if (rc < 0 || out_guard.ctx == nullptr || out_guard.ctx->oformat == nullptr) {
        out_error = format_preview_error("remux_output", "avformat_alloc_output_context2 failed: " + av_err_str(rc));
        return false;
    }

    const unsigned int nb_streams = in_guard.ctx->nb_streams;
    std::vector<int> stream_map(nb_streams, -1);
    int out_stream_idx = 0;
    int primary_video_in_idx = -1;

    for (unsigned int i = 0; i < nb_streams; ++i) {
        const AVStream* in_st = in_guard.ctx->streams[i];
        if (in_st == nullptr || in_st->codecpar == nullptr) {
            continue;
        }
        if ((in_st->disposition & AV_DISPOSITION_ATTACHED_PIC) != 0) {
            continue;
        }
        const AVMediaType mtype = in_st->codecpar->codec_type;
        if (mtype != AVMEDIA_TYPE_VIDEO && mtype != AVMEDIA_TYPE_AUDIO) {
            continue;
        }
        if (mtype == AVMEDIA_TYPE_VIDEO) {
            if (in_st->codecpar->width <= 0 ||
                in_st->codecpar->height <= 0 ||
                in_st->codecpar->width > kMaxVideoDimension ||
                in_st->codecpar->height > kMaxVideoDimension) {
                continue;
            }
            if (avcodec_find_decoder(in_st->codecpar->codec_id) == nullptr) {
                continue;
            }
            if (primary_video_in_idx < 0) {
                primary_video_in_idx = static_cast<int>(i);
            }
        }
        AVStream* out_st = avformat_new_stream(out_guard.ctx, nullptr);
        if (out_st == nullptr) {
            out_error = "avformat_new_stream failed";
            return false;
        }
        rc = avcodec_parameters_copy(out_st->codecpar, in_st->codecpar);
        if (rc < 0) {
            out_error = "avcodec_parameters_copy failed: " + av_err_str(rc);
            return false;
        }
        out_st->codecpar->codec_tag = 0;
        out_st->avg_frame_rate = in_st->avg_frame_rate;
        out_st->r_frame_rate = in_st->r_frame_rate;
        stream_map[i] = out_stream_idx++;
    }

    if (require_video_stream && primary_video_in_idx < 0) {
        out_error = format_preview_error("find_stream", "No supported decodable video stream found in " + path_to_utf8(source_path.filename()));
        return false;
    }
    if (out_stream_idx == 0) {
        out_error = format_preview_error("find_stream", "No copyable media streams found in " + path_to_utf8(source_path));
        return false;
    }

    bool output_opened = false;
    auto cleanup_partial_output = [&]() {
        out_guard.reset();
        if (output_opened) {
            std::error_code rm_ec;
            std::filesystem::remove(output_path, rm_ec);
        }
    };

    if (!(out_guard.ctx->oformat->flags & AVFMT_NOFILE)) {
        rc = avio_open(&out_guard.ctx->pb, out_utf8.c_str(), AVIO_FLAG_WRITE);
        if (rc < 0) {
            out_error = format_preview_error("remux_output", "avio_open failed: " + av_err_str(rc));
            return false;
        }
        output_opened = true;
    }

    AVDictionary* mux_opts = nullptr;
    if (enable_faststart) {
        (void)av_dict_set(&mux_opts, "movflags", "+faststart", 0);
    }
    rc = avformat_write_header(out_guard.ctx, &mux_opts);
    av_dict_free(&mux_opts);
    if (rc < 0) {
        out_error = format_preview_error("remux_header", "avformat_write_header failed: " + av_err_str(rc));
        cleanup_partial_output();
        return false;
    }

    AvPacketGuard pkt_guard{av_packet_alloc()};
    if (pkt_guard.pkt == nullptr) {
        out_error = "av_packet_alloc failed";
        cleanup_partial_output();
        return false;
    }

    std::vector<bool> have_first_ts(nb_streams, false);
    std::vector<int64_t> first_ts(nb_streams, 0);
    std::vector<int64_t> last_out_dts(nb_streams, AV_NOPTS_VALUE);
    std::vector<bool> stream_done(nb_streams, false);
    std::uint64_t packets_written = 0;

    while (!is_cancelled(cancel_flag) && av_read_frame(in_guard.ctx, pkt_guard.pkt) >= 0) {
        AVPacket* pkt = pkt_guard.pkt;
        const int in_idx = pkt->stream_index;
        if (in_idx < 0 || static_cast<unsigned int>(in_idx) >= nb_streams) {
            av_packet_unref(pkt);
            continue;
        }
        const int mapped_idx = stream_map[static_cast<std::size_t>(in_idx)];
        if (mapped_idx < 0 || stream_done[static_cast<std::size_t>(in_idx)]) {
            av_packet_unref(pkt);
            continue;
        }

        const AVStream* in_st = in_guard.ctx->streams[in_idx];
        const AVStream* out_st = out_guard.ctx->streams[mapped_idx];
        if (in_st == nullptr || out_st == nullptr || in_st->time_base.den <= 0 || out_st->time_base.den <= 0) {
            av_packet_unref(pkt);
            continue;
        }

        const int64_t raw_ts = (pkt->dts != AV_NOPTS_VALUE) ? pkt->dts : pkt->pts;
        if (raw_ts != AV_NOPTS_VALUE) {
            if (!have_first_ts[static_cast<std::size_t>(in_idx)]) {
                have_first_ts[static_cast<std::size_t>(in_idx)] = true;
                first_ts[static_cast<std::size_t>(in_idx)] = raw_ts;
            }
            const double tb_sec = av_q2d(in_st->time_base);
            const double rel_sec = static_cast<double>(raw_ts - first_ts[static_cast<std::size_t>(in_idx)]) * tb_sec;
            const double pkt_dur_sec = (pkt->duration > 0) ? (static_cast<double>(pkt->duration) * tb_sec) : 0.0;
            if (rel_sec >= max_seconds || (rel_sec + pkt_dur_sec) > (max_seconds + 0.001)) {
                stream_done[static_cast<std::size_t>(in_idx)] = true;
                av_packet_unref(pkt);
                if (in_idx == primary_video_in_idx) {
                    break;
                }
                continue;
            }
        }

        if (have_first_ts[static_cast<std::size_t>(in_idx)]) {
            const int64_t base_ts = first_ts[static_cast<std::size_t>(in_idx)];
            if (pkt->dts != AV_NOPTS_VALUE) {
                pkt->dts = std::max<int64_t>(0, pkt->dts - base_ts);
            }
            if (pkt->pts != AV_NOPTS_VALUE) {
                pkt->pts = std::max<int64_t>(0, pkt->pts - base_ts);
            }
            if (pkt->dts != AV_NOPTS_VALUE && pkt->pts != AV_NOPTS_VALUE && pkt->pts < pkt->dts) {
                pkt->pts = pkt->dts;
            }
        }

        av_packet_rescale_ts(pkt, in_st->time_base, out_st->time_base);
        pkt->stream_index = mapped_idx;
        pkt->pos = -1;

        if (pkt->dts != AV_NOPTS_VALUE) {
            const int64_t prev_dts = last_out_dts[static_cast<std::size_t>(in_idx)];
            if (prev_dts != AV_NOPTS_VALUE && pkt->dts <= prev_dts) {
                pkt->dts = prev_dts + 1;
                if (pkt->pts != AV_NOPTS_VALUE && pkt->pts < pkt->dts) {
                    pkt->pts = pkt->dts;
                }
            }
            last_out_dts[static_cast<std::size_t>(in_idx)] = pkt->dts;
        }

        rc = av_interleaved_write_frame(out_guard.ctx, pkt);
        av_packet_unref(pkt);
        if (rc < 0) {
            out_error = format_preview_error("remux_packet", "av_interleaved_write_frame failed: " + av_err_str(rc));
            cleanup_partial_output();
            return false;
        }
        ++packets_written;
    }

    if (is_cancelled(cancel_flag)) {
        out_error = "Media preview generation cancelled";
        cleanup_partial_output();
        return false;
    }

    if (packets_written == 0ULL) {
        out_error = format_preview_error("remux_packet", "No media packets could be written for preview");
        cleanup_partial_output();
        return false;
    }

    rc = av_write_trailer(out_guard.ctx);
    if (rc < 0) {
        out_error = format_preview_error("remux_trailer", "av_write_trailer failed: " + av_err_str(rc));
        cleanup_partial_output();
        return false;
    }

    return true;
}

} // namespace

bool probe_media_duration_seconds(
    const std::filesystem::path& input_path,
    double& out_duration_sec,
    std::string& out_error) {
    out_duration_sec = 0.0;
    std::error_code ec;
    if (input_path.empty() || !std::filesystem::exists(input_path, ec) ||
        !std::filesystem::is_regular_file(input_path, ec)) {
        out_error = format_preview_error("open_input", "Media file does not exist: " + path_to_utf8(input_path));
        return false;
    }

    if (lowercase_ext(input_path) == ".wav") {
        ma_decoder decoder{};
        ma_decoder_config cfg = ma_decoder_config_init(ma_format_s16, 0, 0);
        const std::wstring wpath = input_path.wstring();
        if (ma_decoder_init_file_w(wpath.c_str(), &cfg, &decoder) == MA_SUCCESS) {
            ma_uint64 frames = 0;
            const ma_uint32 rate = decoder.outputSampleRate;
            const ma_result len_rc = ma_decoder_get_length_in_pcm_frames(&decoder, &frames);
            ma_decoder_uninit(&decoder);
            if (len_rc == MA_SUCCESS && rate > 0U) {
                out_duration_sec = static_cast<double>(frames) / static_cast<double>(rate);
                return true;
            }
        }
    }

    AvFormatInputGuard in_guard{};
    if (!open_ffmpeg_input(input_path, in_guard, nullptr, out_error)) {
        return false;
    }
    if (in_guard.ctx == nullptr) {
        out_error = "Failed to open media format context";
        return false;
    }

    if (in_guard.ctx->duration != AV_NOPTS_VALUE && in_guard.ctx->duration > 0) {
        out_duration_sec = static_cast<double>(in_guard.ctx->duration) / static_cast<double>(AV_TIME_BASE);
        return true;
    }

    double max_stream_sec = 0.0;
    if (in_guard.ctx->streams != nullptr) {
        for (unsigned int i = 0; i < in_guard.ctx->nb_streams; ++i) {
            const AVStream* st = in_guard.ctx->streams[i];
            if (st != nullptr &&
                st->duration != AV_NOPTS_VALUE &&
                st->duration > 0 &&
                st->time_base.den > 0) {
                const double sec = static_cast<double>(st->duration) * av_q2d(st->time_base);
                max_stream_sec = std::max(max_stream_sec, sec);
            }
        }
    }
    out_duration_sec = max_stream_sec;
    return true;
}

bool generate_music_preview_30s(
    const std::filesystem::path& source_audio_path,
    const std::filesystem::path& output_preview_path,
    std::string& out_error,
    double max_seconds,
    const std::atomic<bool>* cancel_flag) {
    if (is_cancelled(cancel_flag)) {
        out_error = "Music preview generation cancelled";
        return false;
    }
    std::error_code ec;
    if (source_audio_path.empty() || !std::filesystem::exists(source_audio_path, ec) ||
        !std::filesystem::is_regular_file(source_audio_path, ec)) {
        out_error = "Source audio file does not exist: " + source_audio_path.string();
        return false;
    }
    if (std::filesystem::file_size(source_audio_path, ec) == 0ULL) {
        out_error = "Source audio file is empty (0 bytes): " + source_audio_path.string();
        return false;
    }
    if (max_seconds <= 0.0) {
        max_seconds = kMaxMusicPreviewSeconds;
    }

    const std::string src_ext = lowercase_ext(source_audio_path);
    const std::string dst_ext = lowercase_ext(output_preview_path);
    if (src_ext == ".wav" || dst_ext == ".wav") {
        return slice_pcm_wav_with_miniaudio(
            source_audio_path, output_preview_path, max_seconds, out_error, cancel_flag);
    }

    std::string remux_err;
    if (remux_stream_copy_capped(
            source_audio_path,
            output_preview_path,
            max_seconds,
            false,
            false,
            remux_err,
            cancel_flag)) {
        return true;
    }
    if (is_cancelled(cancel_flag)) {
        out_error = remux_err;
        return false;
    }

    if (dst_ext != ".wav") {
        out_error = remux_err;
        return false;
    }

    // Fallback to miniaudio PCM slice when target is .wav and stream copy failed.
    return slice_pcm_wav_with_miniaudio(
        source_audio_path, output_preview_path, max_seconds, out_error, cancel_flag);
}

bool trim_movie_trailer_60s(
    const std::filesystem::path& source_video_path,
    const std::filesystem::path& output_trailer_path,
    bool& out_was_trimmed,
    std::string& out_error,
    double max_seconds,
    const std::atomic<bool>* cancel_flag) {
    out_was_trimmed = false;
    if (is_cancelled(cancel_flag)) {
        out_error = "Trailer preparation cancelled";
        return false;
    }
    std::error_code ec;
    if (source_video_path.empty() || !std::filesystem::exists(source_video_path, ec) ||
        !std::filesystem::is_regular_file(source_video_path, ec)) {
        out_error = format_preview_error("open_input", "Trailer video file does not exist: " + path_to_utf8(source_video_path));
        return false;
    }
    if (std::filesystem::file_size(source_video_path, ec) == 0ULL) {
        out_error = format_preview_error("open_input", "Trailer video file is empty (0 bytes): " + path_to_utf8(source_video_path));
        return false;
    }
    if (std::filesystem::exists(output_trailer_path, ec) &&
        std::filesystem::equivalent(source_video_path, output_trailer_path, ec)) {
        out_error = "Trailer output path cannot match source video path";
        return false;
    }
    if (max_seconds <= 0.0) {
        max_seconds = kMaxMovieTrailerSeconds;
    }

    VideoMediaInfo vinfo{};
    if (!VideoPlayer::verify_video_decodable(source_video_path, vinfo, out_error)) {
        return false;
    }
    if (is_cancelled(cancel_flag)) {
        out_error = "Trailer preparation cancelled";
        return false;
    }

    double duration_sec = vinfo.duration_seconds;
    if (duration_sec <= 0.0) {
        if (!probe_media_duration_seconds(source_video_path, duration_sec, out_error)) {
            return false;
        }
    }

    if (duration_sec > 0.0 && duration_sec <= max_seconds + 0.05) {
        if (is_cancelled(cancel_flag)) {
            out_error = "Trailer preparation cancelled";
            return false;
        }
        if (output_trailer_path.has_parent_path()) {
            std::filesystem::create_directories(output_trailer_path.parent_path(), ec);
        }
        std::filesystem::copy_file(
            source_video_path,
            output_trailer_path,
            std::filesystem::copy_options::overwrite_existing,
            ec);
        if (ec) {
            out_error = "Failed to copy trailer file: " + ec.message();
            return false;
        }
        out_was_trimmed = false;
        return true;
    }

    out_was_trimmed = true;
    const std::string ext = lowercase_ext(output_trailer_path);
    const bool use_faststart = (ext == ".mp4" || ext == ".mov" || ext == ".m4v");
    return remux_stream_copy_capped(
        source_video_path,
        output_trailer_path,
        max_seconds,
        use_faststart,
        true,
        out_error,
        cancel_flag);
}

} // namespace desktop
