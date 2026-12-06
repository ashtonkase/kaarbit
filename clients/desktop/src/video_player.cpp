#include "desktop/video_player.hpp"

#if defined(_MSC_VER)
#pragma warning(push, 0)
#endif
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libavutil/pixdesc.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}
#include <miniaudio.h>
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <iostream>
#include <string_view>
#include <system_error>
#include <thread>

namespace desktop {

namespace {

constexpr ma_uint32 kAudioSampleRate = 48000U;
constexpr ma_uint32 kAudioChannels = 2U;
constexpr ma_uint32 kRingBufferFrames = 48000U * 2U; // 2 seconds of stereo f32
constexpr int kMaxVideoDimension = 16384;
constexpr std::uint64_t kMaxRgbaFrameBytes = 128ULL * 1024ULL * 1024ULL;

std::string path_to_utf8(const std::filesystem::path& p) {
    const std::u8string u8 = p.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

int ffmpeg_interrupt_cb(void* opaque) noexcept {
    const auto* flag = static_cast<const std::atomic<bool>*>(opaque);
    return (flag != nullptr && flag->load(std::memory_order_acquire)) ? 1 : 0;
}

AVPixelFormat normalize_sws_pix_fmt(AVPixelFormat fmt) noexcept {
    switch (fmt) {
        case AV_PIX_FMT_YUVJ420P:
            return AV_PIX_FMT_YUV420P;
        case AV_PIX_FMT_YUVJ422P:
            return AV_PIX_FMT_YUV422P;
        case AV_PIX_FMT_YUVJ444P:
            return AV_PIX_FMT_YUV444P;
        case AV_PIX_FMT_YUVJ440P:
            return AV_PIX_FMT_YUV440P;
        default:
            return fmt;
    }
}

bool is_sws_supported_pix_fmt(AVPixelFormat fmt) noexcept {
    if (fmt == AV_PIX_FMT_NONE) {
        return false;
    }
    const AVPixFmtDescriptor* desc = av_pix_fmt_desc_get(fmt);
    if (desc == nullptr || (desc->flags & AV_PIX_FMT_FLAG_HWACCEL) != 0ULL) {
        return false;
    }
    return true;
}

std::string av_err_str(int errnum) {
    char buf[AV_ERROR_MAX_STRING_SIZE]{};
    av_strerror(errnum, buf, sizeof(buf));
    return std::string(buf);
}

std::string format_stage_error(std::string_view stage, const std::string& detail) {
    std::string msg = "[" + std::string(stage) + "] " + detail;
    std::cerr << "[VideoPlayer] " << msg << '\n';
    return msg;
}

} // namespace

struct VideoPlayer::Impl {
    static void ma_video_audio_callback(ma_device* device, void* output, const void* input, ma_uint32 frame_count);
    mutable std::mutex mu;
    std::condition_variable cv;

    // FFmpeg state (owned by decode thread while loaded, cleaned up on unload)
    AVFormatContext* fmt_ctx{nullptr};
    AVCodecContext* v_dec{nullptr};
    AVCodecContext* a_dec{nullptr};
    SwsContext* sws_ctx{nullptr};
    SwrContext* swr_ctx{nullptr};
    int video_stream_idx{-1};
    int audio_stream_idx{-1};
    AVRational video_tb{1, 1000};
    AVRational audio_tb{1, 1000};

    // Audio device + ring buffer
    mutable std::mutex audio_rb_mu;
    ma_pcm_rb audio_rb{};
    bool rb_initialized{false};
    ma_device audio_dev{};
    bool audio_dev_initialized{false};
    std::atomic<bool> audio_playing{false};
    std::atomic<float> volume{0.85F};
    std::atomic<bool> muted{false};
    std::atomic<float> playback_speed{1.0F};
    std::atomic<std::uint64_t> audio_media_usec_played{0};
    std::vector<float> cb_resample_buf;
    double cb_src_frac{0.0};
    float cb_prev_l{0.0F};
    float cb_prev_r{0.0F};
    std::atomic<double> audio_clock_base_sec{0.0};

    // Media metadata
    bool loaded{false};
    bool playing{false};
    bool paused{false};
    bool has_audio{false};
    int width{0};
    int height{0};
    double duration_seconds{0.0};
    double position_seconds{0.0};
    double preview_cap_seconds{0.0};
    std::string current_file_name;
    std::filesystem::path current_path;
    std::string last_error;

    // Decode & async loader thread control
    std::atomic<bool> stop_thread{false};
    std::thread decode_thread;
    std::atomic<bool> cancel_load{false};
    std::atomic<bool> loading{false};
    std::atomic<std::uint64_t> load_generation{0};
    std::thread loader_thread;
    bool seek_requested{false};
    double seek_target_sec{0.0};

    // Latest RGBA frame buffer
    mutable std::mutex frame_mu;
    std::vector<std::uint8_t> latest_rgba;
    int latest_w{0};
    int latest_h{0};
    int latest_row_pitch{0};
    std::uint64_t frame_serial{0};

    ~Impl() {
        cancel_load.store(true, std::memory_order_release);
        stop_thread.store(true, std::memory_order_release);
        cv.notify_all();
        if (loader_thread.joinable()) {
            loader_thread.join();
        }
        unload_media_only();
    }

    void reset_audio_rb() {
        std::lock_guard rb_lock(audio_rb_mu);
        if (rb_initialized) {
            ma_pcm_rb_reset(&audio_rb);
        }
        audio_media_usec_played.store(0ULL, std::memory_order_release);
        cb_src_frac = 0.0;
        cb_prev_l = 0.0F;
        cb_prev_r = 0.0F;
    }

    void close_media_resources() {
        audio_playing.store(false, std::memory_order_release);
        if (audio_dev_initialized) {
            ma_device_stop(&audio_dev);
            ma_device_uninit(&audio_dev);
            audio_dev_initialized = false;
        }
        {
            std::lock_guard rb_lock(audio_rb_mu);
            if (rb_initialized) {
                ma_pcm_rb_uninit(&audio_rb);
                rb_initialized = false;
            }
        }
        if (sws_ctx) {
            sws_freeContext(sws_ctx);
            sws_ctx = nullptr;
        }
        if (swr_ctx) {
            swr_free(&swr_ctx);
        }
        if (v_dec) {
            avcodec_free_context(&v_dec);
        }
        if (a_dec) {
            avcodec_free_context(&a_dec);
        }
        if (fmt_ctx) {
            avformat_close_input(&fmt_ctx);
        }
        video_stream_idx = -1;
        audio_stream_idx = -1;
    }

    void unload_media_only() {
        {
            std::lock_guard lock(mu);
            stop_thread.store(true, std::memory_order_release);
            playing = false;
            paused = false;
        }
        audio_playing.store(false, std::memory_order_release);
        cv.notify_all();
        if (decode_thread.joinable()) {
            decode_thread.join();
        }

        std::lock_guard lock(mu);
        close_media_resources();
        loaded = false;
        has_audio = false;
        width = 0;
        height = 0;
        duration_seconds = 0.0;
        position_seconds = 0.0;
        preview_cap_seconds = 0.0;
        current_file_name.clear();
        current_path.clear();
        seek_requested = false;
        seek_target_sec = 0.0;
        audio_clock_base_sec.store(0.0, std::memory_order_release);
        stop_thread.store(false, std::memory_order_release);

        std::lock_guard flock(frame_mu);
        latest_rgba.clear();
        latest_w = 0;
        latest_h = 0;
        latest_row_pitch = 0;
        ++frame_serial;
    }

    void unload_all() {
        cancel_load.store(true, std::memory_order_release);
        stop_thread.store(true, std::memory_order_release);
        cv.notify_all();
        if (loader_thread.joinable()) {
            loader_thread.join();
        }
        unload_media_only();
        cancel_load.store(false, std::memory_order_release);
    }

    void set_error(std::string err) {
        std::lock_guard lock(mu);
        last_error = std::move(err);
    }

    void publish_rgba_frame(const AVFrame* frame) {
        if (frame == nullptr || frame->data[0] == nullptr || frame->linesize[0] == 0) {
            set_error(format_stage_error("decode_frame", "Decoded video frame had null plane or zero linesize"));
            return;
        }
        const int fw = frame->width;
        const int fh = frame->height;
        if (fw <= 0 || fh <= 0 || fw > kMaxVideoDimension || fh > kMaxVideoDimension) {
            set_error(format_stage_error(
                "decode_frame",
                "Invalid decoded frame dimensions: " + std::to_string(fw) + "x" + std::to_string(fh)));
            return;
        }
        const int aligned_stride = ((fw * 4) + 31) & ~31;
        const std::uint64_t pitched_bytes64 =
            static_cast<std::uint64_t>(aligned_stride) * static_cast<std::uint64_t>(fh);
        if (pitched_bytes64 == 0ULL || pitched_bytes64 > kMaxRgbaFrameBytes) {
            set_error(format_stage_error(
                "sws_scale",
                "Frame buffer exceeds max supported size for " + std::to_string(fw) + "x" + std::to_string(fh)));
            return;
        }
        const AVPixelFormat raw_fmt = static_cast<AVPixelFormat>(frame->format);
        const AVPixelFormat src_fmt = normalize_sws_pix_fmt(raw_fmt);
        if (!is_sws_supported_pix_fmt(src_fmt)) {
            const char* fname = av_get_pix_fmt_name(raw_fmt);
            set_error(format_stage_error(
                "sws_scale",
                std::string("Unsupported pixel format: ") + (fname ? fname : "unknown")));
            return;
        }

        sws_ctx = sws_getCachedContext(
            sws_ctx,
            fw,
            fh,
            src_fmt,
            fw,
            fh,
            AV_PIX_FMT_RGBA,
            SWS_BILINEAR,
            nullptr,
            nullptr,
            nullptr);
        if (sws_ctx == nullptr) {
            const char* fname = av_get_pix_fmt_name(src_fmt);
            set_error(format_stage_error(
                "sws_scale",
                "sws_getCachedContext failed for " + std::to_string(fw) + "x" + std::to_string(fh) +
                    " fmt=" + (fname ? fname : "unknown")));
            return;
        }

        std::vector<std::uint8_t> rgba;
        try {
            // 64-byte tail slack keeps sws_scale SIMD writes safe on odd widths (e.g. 127x95).
            rgba.resize(static_cast<std::size_t>(pitched_bytes64) + 64U);
        } catch (const std::bad_alloc&) {
            set_error(format_stage_error("sws_scale", "Insufficient memory to allocate video frame buffer"));
            return;
        }

        uint8_t* dst_slices[4] = {rgba.data(), nullptr, nullptr, nullptr};
        int dst_strides[4] = {aligned_stride, 0, 0, 0};
        const int scaled_h = sws_scale(
            sws_ctx,
            frame->data,
            frame->linesize,
            0,
            fh,
            dst_slices,
            dst_strides);
        if (scaled_h <= 0) {
            set_error(format_stage_error(
                "sws_scale",
                "sws_scale returned " + std::to_string(scaled_h) + " for " +
                    std::to_string(fw) + "x" + std::to_string(fh) +
                    " (src_linesize=" + std::to_string(frame->linesize[0]) + ")"));
            return;
        }
        rgba.resize(static_cast<std::size_t>(pitched_bytes64));

        {
            std::lock_guard lock(mu);
            width = fw;
            height = fh;
        }
        std::lock_guard flock(frame_mu);
        latest_rgba = std::move(rgba);
        latest_w = fw;
        latest_h = fh;
        latest_row_pitch = aligned_stride;
        ++frame_serial;
    }

    void push_audio_frame(const AVFrame* frame) {
        if (frame == nullptr || frame->nb_samples <= 0 || frame->extended_data == nullptr ||
            swr_ctx == nullptr || !rb_initialized) {
            return;
        }
        const int max_out_samples = swr_get_out_samples(swr_ctx, frame->nb_samples);
        if (max_out_samples <= 0 || max_out_samples > 1048576) {
            return;
        }
        std::vector<float> out_buf;
        try {
            out_buf.resize(static_cast<std::size_t>(max_out_samples) * kAudioChannels);
        } catch (const std::bad_alloc&) {
            return;
        }
        uint8_t* out_ptr = reinterpret_cast<uint8_t*>(out_buf.data());
        const int converted = swr_convert(
            swr_ctx,
            &out_ptr,
            max_out_samples,
            const_cast<const uint8_t**>(frame->extended_data),
            frame->nb_samples);
        if (converted <= 0) {
            return;
        }

        ma_uint32 frames_left = static_cast<ma_uint32>(converted);
        ma_uint32 offset_frames = 0;
        int wait_iters = 0;
        while (frames_left > 0U &&
               !stop_thread.load(std::memory_order_acquire) &&
               audio_playing.load(std::memory_order_acquire)) {
            {
                std::lock_guard lock(mu);
                if (seek_requested) {
                    return;
                }
            }
            ma_uint32 written_now = 0;
            {
                std::lock_guard rb_lock(audio_rb_mu);
                if (!rb_initialized) {
                    return;
                }
                ma_uint32 writable = frames_left;
                void* dst = nullptr;
                if (ma_pcm_rb_acquire_write(&audio_rb, &writable, &dst) == MA_SUCCESS &&
                    writable > 0U && dst != nullptr) {
                    std::memcpy(
                        dst,
                        out_buf.data() + static_cast<std::size_t>(offset_frames) * kAudioChannels,
                        static_cast<std::size_t>(writable) * kAudioChannels * sizeof(float));
                    ma_pcm_rb_commit_write(&audio_rb, writable);
                    written_now = writable;
                }
            }
            if (written_now == 0U) {
                if (++wait_iters > 50) {
                    return;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds{4});
                continue;
            }
            wait_iters = 0;
            frames_left -= written_now;
            offset_frames += written_now;
        }
    }

    void decode_loop() {
        if (fmt_ctx == nullptr || v_dec == nullptr || video_tb.den <= 0) {
            return;
        }

        AVPacket* pkt = av_packet_alloc();
        AVFrame* frame = av_frame_alloc();
        if (!pkt || !frame) {
            if (pkt) {
                av_packet_free(&pkt);
            }
            if (frame) {
                av_frame_free(&frame);
            }
            set_error("Failed to allocate FFmpeg packet/frame");
            return;
        }

        try {
            // Decode and publish the very first frame immediately as a poster/preview.
            bool first_frame_shown = false;
            bool eof_reached = false;
            auto wall_anchor = std::chrono::steady_clock::now();
            double wall_pts_anchor = 0.0;
            bool wall_anchor_valid = false;
            float last_speed = playback_speed.load(std::memory_order_acquire);

            while (!stop_thread.load(std::memory_order_acquire)) {
            bool do_seek = false;
            double seek_sec = 0.0;
            bool is_playing = false;
            {
                std::unique_lock lock(mu);
                if (first_frame_shown && !playing && !seek_requested) {
                    cv.wait(lock, [&]() {
                        return stop_thread.load(std::memory_order_acquire) || playing || seek_requested;
                    });
                    wall_anchor_valid = false;
                }
                if (stop_thread.load(std::memory_order_acquire)) {
                    break;
                }
                if (seek_requested) {
                    do_seek = true;
                    seek_sec = seek_target_sec;
                    seek_requested = false;
                }
                is_playing = playing;
            }

            if (do_seek) {
                const int64_t ts = static_cast<int64_t>(seek_sec * static_cast<double>(AV_TIME_BASE));
                if (av_seek_frame(fmt_ctx, -1, ts, AVSEEK_FLAG_BACKWARD) >= 0) {
                    avcodec_flush_buffers(v_dec);
                    if (a_dec) {
                        avcodec_flush_buffers(a_dec);
                    }
                    reset_audio_rb();
                    {
                        std::lock_guard lock(mu);
                        audio_clock_base_sec.store(seek_sec, std::memory_order_release);
                        position_seconds = seek_sec;
                    }
                    eof_reached = false;
                    wall_anchor_valid = false;
                    first_frame_shown = false;
                }
                // Decode forward until we hit a video frame >= seek_sec (or first available) so paused scrubbing updates!
                bool got_seek_frame = false;
                while (!stop_thread.load(std::memory_order_acquire) && !got_seek_frame) {
                    const int rd = av_read_frame(fmt_ctx, pkt);
                    if (rd < 0) {
                        eof_reached = true;
                        break;
                    }
                    if (pkt->stream_index == video_stream_idx) {
                        if (avcodec_send_packet(v_dec, pkt) >= 0) {
                            while (avcodec_receive_frame(v_dec, frame) >= 0) {
                                const int64_t best_ts = (frame->best_effort_timestamp != AV_NOPTS_VALUE)
                                    ? frame->best_effort_timestamp
                                    : frame->pts;
                                const double pts_sec = (best_ts != AV_NOPTS_VALUE)
                                    ? static_cast<double>(best_ts) * av_q2d(video_tb)
                                    : seek_sec;
                                if (pts_sec >= seek_sec - 0.04) {
                                    publish_rgba_frame(frame);
                                    std::lock_guard lock(mu);
                                    position_seconds = pts_sec;
                                    got_seek_frame = true;
                                    first_frame_shown = true;
                                    break;
                                }
                            }
                        }
                    } else if (pkt->stream_index == audio_stream_idx && a_dec && is_playing) {
                        if (avcodec_send_packet(a_dec, pkt) >= 0) {
                            while (avcodec_receive_frame(a_dec, frame) >= 0) {
                                push_audio_frame(frame);
                            }
                        }
                    }
                    av_packet_unref(pkt);
                }
                continue;
            }

            if (eof_reached) {
                std::unique_lock lock(mu);
                playing = false;
                paused = false;
                audio_playing.store(false, std::memory_order_release);
                cv.wait(lock, [&]() {
                    return stop_thread.load(std::memory_order_acquire) || seek_requested || playing;
                });
                if (playing && !seek_requested) {
                    // Replay from start if user presses Play at EOF
                    seek_requested = true;
                    seek_target_sec = 0.0;
                    eof_reached = false;
                }
                continue;
            }

            const int rd = av_read_frame(fmt_ctx, pkt);
            if (rd < 0) {
                if (rd != AVERROR_EOF && !stop_thread.load(std::memory_order_acquire)) {
                    set_error(format_stage_error("decode_frame", "av_read_frame failed: " + av_err_str(rd)));
                }
                // Flush video decoder
                (void)avcodec_send_packet(v_dec, nullptr);
                while (avcodec_receive_frame(v_dec, frame) >= 0) {
                    publish_rgba_frame(frame);
                }
                eof_reached = true;
                continue;
            }

            if (pkt->stream_index == audio_stream_idx && a_dec && swr_ctx &&
                has_audio && audio_dev_initialized && is_playing) {
                if (avcodec_send_packet(a_dec, pkt) >= 0) {
                    while (avcodec_receive_frame(a_dec, frame) >= 0) {
                        push_audio_frame(frame);
                    }
                }
            } else if (pkt->stream_index == video_stream_idx) {
                int send_rc = avcodec_send_packet(v_dec, pkt);
                if (send_rc == AVERROR(EAGAIN)) {
                    while (avcodec_receive_frame(v_dec, frame) >= 0) {
                        publish_rgba_frame(frame);
                        first_frame_shown = true;
                    }
                    send_rc = avcodec_send_packet(v_dec, pkt);
                }
                if (send_rc < 0 && send_rc != AVERROR(EAGAIN) && send_rc != AVERROR_EOF) {
                    set_error(format_stage_error("decode_frame", "avcodec_send_packet failed: " + av_err_str(send_rc)));
                } else {
                    while (avcodec_receive_frame(v_dec, frame) >= 0) {
                        const int64_t best_ts = (frame->best_effort_timestamp != AV_NOPTS_VALUE)
                            ? frame->best_effort_timestamp
                            : frame->pts;
                        const double pts_sec = (best_ts != AV_NOPTS_VALUE)
                            ? static_cast<double>(best_ts) * av_q2d(video_tb)
                            : 0.0;

                        if (first_frame_shown && is_playing) {
                            const float cur_speed = std::clamp(
                                playback_speed.load(std::memory_order_acquire), 0.5F, 2.0F);
                            if (std::abs(cur_speed - last_speed) > 0.001F) {
                                wall_anchor_valid = false;
                                last_speed = cur_speed;
                            }
                            if (has_audio && audio_dev_initialized) {
                                const double audio_clk =
                                    audio_clock_base_sec.load(std::memory_order_acquire) +
                                    static_cast<double>(audio_media_usec_played.load(std::memory_order_acquire)) /
                                        1000000.0;
                                const double diff = (pts_sec - audio_clk) / static_cast<double>(cur_speed);
                                if (diff > 0.004 && diff < 1.0) {
                                    std::this_thread::sleep_for(
                                        std::chrono::duration<double>(diff));
                                }
                            } else {
                                if (!wall_anchor_valid) {
                                    wall_anchor = std::chrono::steady_clock::now();
                                    wall_pts_anchor = pts_sec;
                                    wall_anchor_valid = true;
                                } else {
                                    const double elapsed =
                                        std::chrono::duration<double>(
                                            std::chrono::steady_clock::now() - wall_anchor)
                                            .count();
                                    const double target_elapsed =
                                        (pts_sec - wall_pts_anchor) / static_cast<double>(cur_speed);
                                    if (target_elapsed > elapsed + 0.002 && target_elapsed - elapsed < 1.0) {
                                        std::this_thread::sleep_for(
                                            std::chrono::duration<double>(target_elapsed - elapsed));
                                    }
                                }
                            }
                        }

                        publish_rgba_frame(frame);
                        double active_cap = 0.0;
                        {
                            std::lock_guard lock(mu);
                            active_cap = preview_cap_seconds;
                            if (active_cap > 0.0 && pts_sec >= active_cap) {
                                position_seconds = active_cap;
                                playing = false;
                                paused = false;
                                audio_playing.store(false, std::memory_order_release);
                                eof_reached = true;
                            } else {
                                position_seconds = pts_sec;
                            }
                        }
                        first_frame_shown = true;

                        if (eof_reached || !is_playing) {
                            break;
                        }
                    }
                }
            }
            av_packet_unref(pkt);
        }
        } catch (const std::exception& ex) {
            set_error(std::string("Video decode error: ") + ex.what());
        } catch (...) {
            set_error("Unknown video decode error");
        }

        av_frame_free(&frame);
        av_packet_free(&pkt);
    }

    bool open_and_start(
        const std::filesystem::path& video_path,
        double preview_cap_sec,
        bool auto_play,
        const std::atomic<bool>* cancel_flag,
        std::string& out_error);
};

void VideoPlayer::Impl::ma_video_audio_callback(
    ma_device* device,
    void* output,
    const void* /*input*/,
    ma_uint32 frame_count) {
    auto* impl = static_cast<VideoPlayer::Impl*>(device->pUserData);
    float* out_f = static_cast<float*>(output);
    const std::size_t total_samples = static_cast<std::size_t>(frame_count) * kAudioChannels;
    std::memset(out_f, 0, total_samples * sizeof(float));

    if (!impl || !impl->audio_playing.load(std::memory_order_acquire)) {
        return;
    }
    std::unique_lock rb_lock(impl->audio_rb_mu, std::try_to_lock);
    if (!rb_lock.owns_lock() || !impl->rb_initialized) {
        return;
    }

    const float eff_vol = impl->muted.load(std::memory_order_acquire)
        ? 0.0F
        : impl->volume.load(std::memory_order_acquire);
    const float speed = std::clamp(impl->playback_speed.load(std::memory_order_acquire), 0.5F, 2.0F);

    if (std::abs(speed - 1.0F) < 0.001F) {
        ma_uint32 frames_read = 0;
        while (frames_read < frame_count) {
            ma_uint32 to_read = frame_count - frames_read;
            void* src = nullptr;
            if (ma_pcm_rb_acquire_read(&impl->audio_rb, &to_read, &src) != MA_SUCCESS || to_read == 0U) {
                break;
            }
            const float* src_f = static_cast<const float*>(src);
            float* dst_f = out_f + static_cast<std::size_t>(frames_read) * kAudioChannels;
            const ma_uint32 samples = to_read * kAudioChannels;
            for (ma_uint32 i = 0; i < samples; ++i) {
                dst_f[i] = src_f[i] * eff_vol;
            }
            if (to_read > 0U) {
                impl->cb_prev_l = src_f[(to_read - 1U) * kAudioChannels];
                impl->cb_prev_r = src_f[(to_read - 1U) * kAudioChannels + 1U];
            }
            ma_pcm_rb_commit_read(&impl->audio_rb, to_read);
            frames_read += to_read;
        }
        impl->cb_src_frac = 0.0;
        const std::uint64_t usec =
            (static_cast<std::uint64_t>(frames_read) * 1000000ULL) / kAudioSampleRate;
        impl->audio_media_usec_played.fetch_add(usec, std::memory_order_release);
        return;
    }

    const ma_uint32 max_scratch_frames =
        static_cast<ma_uint32>(impl->cb_resample_buf.size() / kAudioChannels);
    if (max_scratch_frames < 2U) {
        return;
    }

    const double max_pos = impl->cb_src_frac + static_cast<double>(frame_count) * static_cast<double>(speed);
    const ma_uint32 needed_in = std::min(
        static_cast<ma_uint32>(std::ceil(max_pos)) + 1U,
        max_scratch_frames - 1U);

    impl->cb_resample_buf[0] = impl->cb_prev_l;
    impl->cb_resample_buf[1] = impl->cb_prev_r;

    ma_uint32 pulled = 0;
    while (pulled < needed_in) {
        ma_uint32 to_read = needed_in - pulled;
        void* src = nullptr;
        if (ma_pcm_rb_acquire_read(&impl->audio_rb, &to_read, &src) != MA_SUCCESS || to_read == 0U) {
            break;
        }
        std::memcpy(
            impl->cb_resample_buf.data() + static_cast<std::size_t>(pulled + 1U) * kAudioChannels,
            src,
            static_cast<std::size_t>(to_read) * kAudioChannels * sizeof(float));
        ma_pcm_rb_commit_read(&impl->audio_rb, to_read);
        pulled += to_read;
    }

    if (pulled == 0U) {
        return;
    }

    const double available_max = static_cast<double>(pulled);
    double pos = impl->cb_src_frac;
    for (ma_uint32 out_i = 0; out_i < frame_count; ++out_i) {
        const double idx_pos = pos + 1.0; // offset by 1 because slot 0 holds cb_prev
        if (pos >= available_max) {
            break;
        }
        const ma_uint32 i0 = std::min(static_cast<ma_uint32>(idx_pos), pulled);
        const ma_uint32 i1 = std::min(i0 + 1U, pulled);
        const float frac = static_cast<float>(idx_pos - static_cast<double>(i0));
        const float l0 = impl->cb_resample_buf[static_cast<std::size_t>(i0) * kAudioChannels];
        const float r0 = impl->cb_resample_buf[static_cast<std::size_t>(i0) * kAudioChannels + 1U];
        const float l1 = impl->cb_resample_buf[static_cast<std::size_t>(i1) * kAudioChannels];
        const float r1 = impl->cb_resample_buf[static_cast<std::size_t>(i1) * kAudioChannels + 1U];
        out_f[static_cast<std::size_t>(out_i) * kAudioChannels] = (l0 + (l1 - l0) * frac) * eff_vol;
        out_f[static_cast<std::size_t>(out_i) * kAudioChannels + 1U] = (r0 + (r1 - r0) * frac) * eff_vol;
        pos += static_cast<double>(speed);
    }

    impl->cb_prev_l = impl->cb_resample_buf[static_cast<std::size_t>(pulled) * kAudioChannels];
    impl->cb_prev_r = impl->cb_resample_buf[static_cast<std::size_t>(pulled) * kAudioChannels + 1U];
    impl->cb_src_frac = std::max(0.0, pos - static_cast<double>(pulled));
    const std::uint64_t usec =
        (static_cast<std::uint64_t>(pulled) * 1000000ULL) / kAudioSampleRate;
    impl->audio_media_usec_played.fetch_add(usec, std::memory_order_release);
}

namespace {

bool open_ffmpeg_streams(
    const std::filesystem::path& video_path,
    AVFormatContext*& fmt_ctx,
    AVCodecContext*& v_dec,
    AVCodecContext*& a_dec,
    int& v_idx,
    int& a_idx,
    const std::atomic<bool>* cancel_flag,
    std::string& out_error) {
    if (cancel_flag != nullptr && cancel_flag->load(std::memory_order_acquire)) {
        out_error = "Video load cancelled";
        return false;
    }
    if (cancel_flag != nullptr) {
        fmt_ctx = avformat_alloc_context();
        if (fmt_ctx == nullptr) {
            out_error = format_stage_error("open_input", "avformat_alloc_context failed");
            return false;
        }
        fmt_ctx->interrupt_callback.callback = &ffmpeg_interrupt_cb;
        fmt_ctx->interrupt_callback.opaque = const_cast<std::atomic<bool>*>(cancel_flag);
    }

    const std::string utf8_path = path_to_utf8(video_path);
    int rc = avformat_open_input(&fmt_ctx, utf8_path.c_str(), nullptr, nullptr);
    if (rc < 0 || fmt_ctx == nullptr) {
        out_error = (cancel_flag != nullptr && cancel_flag->load(std::memory_order_acquire))
            ? "Video load cancelled"
            : format_stage_error("open_input", "avformat_open_input(" + utf8_path + ") failed: " + av_err_str(rc));
        return false;
    }
    rc = avformat_find_stream_info(fmt_ctx, nullptr);
    if (rc < 0) {
        out_error = (cancel_flag != nullptr && cancel_flag->load(std::memory_order_acquire))
            ? "Video load cancelled"
            : format_stage_error("find_stream", "avformat_find_stream_info(" + utf8_path + ") failed: " + av_err_str(rc));
        return false;
    }
    if (fmt_ctx->streams == nullptr || fmt_ctx->nb_streams == 0U) {
        out_error = format_stage_error("find_stream", "Media file contains no streams: " + utf8_path);
        return false;
    }

    v_idx = av_find_best_stream(fmt_ctx, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    if (v_idx >= 0 && static_cast<unsigned int>(v_idx) < fmt_ctx->nb_streams) {
        const AVStream* cand = fmt_ctx->streams[v_idx];
        if (cand == nullptr || (cand->disposition & AV_DISPOSITION_ATTACHED_PIC) != 0) {
            v_idx = -1;
        }
    }
    if (v_idx < 0 || static_cast<unsigned int>(v_idx) >= fmt_ctx->nb_streams) {
        for (unsigned int i = 0; i < fmt_ctx->nb_streams; ++i) {
            const AVStream* st = fmt_ctx->streams[i];
            if (st != nullptr && st->codecpar != nullptr &&
                st->codecpar->codec_type == AVMEDIA_TYPE_VIDEO &&
                (st->disposition & AV_DISPOSITION_ATTACHED_PIC) == 0) {
                v_idx = static_cast<int>(i);
                break;
            }
        }
    }
    if (v_idx < 0 || static_cast<unsigned int>(v_idx) >= fmt_ctx->nb_streams) {
        out_error = format_stage_error(
            "find_stream",
            "No video stream found in " + path_to_utf8(video_path.filename()));
        return false;
    }

    const AVStream* v_stream = fmt_ctx->streams[v_idx];
    if (v_stream == nullptr || v_stream->codecpar == nullptr) {
        out_error = format_stage_error("find_stream", "Invalid video stream parameters");
        return false;
    }
    const AVCodec* v_codec = avcodec_find_decoder(v_stream->codecpar->codec_id);
    if (!v_codec) {
        const char* cname = avcodec_get_name(v_stream->codecpar->codec_id);
        out_error = format_stage_error(
            "open_video_codec",
            std::string("Unsupported video codec: ") + (cname ? cname : "unknown"));
        return false;
    }
    v_dec = avcodec_alloc_context3(v_codec);
    if (!v_dec) {
        out_error = format_stage_error("open_video_codec", "avcodec_alloc_context3(video) failed");
        return false;
    }
    rc = avcodec_parameters_to_context(v_dec, v_stream->codecpar);
    if (rc < 0) {
        out_error = format_stage_error(
            "open_video_codec",
            "avcodec_parameters_to_context(video) failed: " + av_err_str(rc));
        return false;
    }
    rc = avcodec_open2(v_dec, v_codec, nullptr);
    if (rc < 0) {
        out_error = format_stage_error(
            "open_video_codec",
            std::string("avcodec_open2(") + (v_codec->name ? v_codec->name : "video") +
                ") failed: " + av_err_str(rc));
        return false;
    }
    if (v_dec->width <= 0 || v_dec->height <= 0 ||
        v_dec->width > kMaxVideoDimension || v_dec->height > kMaxVideoDimension) {
        out_error = format_stage_error(
            "open_video_codec",
            "Invalid video frame dimensions: " +
                std::to_string(v_dec->width) + "x" + std::to_string(v_dec->height));
        return false;
    }
    const std::uint64_t frame_bytes =
        static_cast<std::uint64_t>(v_dec->width) * static_cast<std::uint64_t>(v_dec->height) * 4ULL;
    if (frame_bytes == 0ULL || frame_bytes > kMaxRgbaFrameBytes) {
        out_error = format_stage_error(
            "open_video_codec",
            "Video resolution exceeds maximum supported frame size: " +
                std::to_string(v_dec->width) + "x" + std::to_string(v_dec->height));
        return false;
    }

    a_idx = av_find_best_stream(fmt_ctx, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
    if (a_idx >= 0 && static_cast<unsigned int>(a_idx) < fmt_ctx->nb_streams) {
        const AVStream* a_stream = fmt_ctx->streams[a_idx];
        const AVCodec* a_codec = (a_stream != nullptr && a_stream->codecpar != nullptr)
            ? avcodec_find_decoder(a_stream->codecpar->codec_id)
            : nullptr;
        if (a_codec) {
            a_dec = avcodec_alloc_context3(a_codec);
            int a_rc = a_dec ? avcodec_parameters_to_context(a_dec, a_stream->codecpar) : AVERROR(ENOMEM);
            if (a_rc >= 0) {
                a_rc = avcodec_open2(a_dec, a_codec, nullptr);
            }
            if (a_rc >= 0 &&
                a_dec->sample_fmt != AV_SAMPLE_FMT_NONE &&
                a_dec->sample_rate > 0) {
                // Audio decoder ready.
            } else {
                std::cerr << "[VideoPlayer] [audio_init] Non-fatal audio decoder init failure (continuing video-only): "
                          << av_err_str(a_rc) << '\n';
                avcodec_free_context(&a_dec);
                a_idx = -1;
            }
        } else {
            a_idx = -1;
        }
    } else {
        a_idx = -1;
    }
    return true;
}

} // namespace

bool VideoPlayer::Impl::open_and_start(
    const std::filesystem::path& video_path,
    double preview_cap_sec,
    bool auto_play,
    const std::atomic<bool>* cancel_flag,
    std::string& out_error) {
    VideoPlayer::Impl& impl = *this;
    std::error_code ec;
    if (video_path.empty() || !std::filesystem::exists(video_path, ec) ||
        !std::filesystem::is_regular_file(video_path, ec)) {
        out_error = format_stage_error("open_input", "Video file does not exist: " + path_to_utf8(video_path));
        return false;
    }
    if (std::filesystem::file_size(video_path, ec) == 0ULL) {
        out_error = format_stage_error("open_input", "Video file is empty (0 bytes): " + path_to_utf8(video_path.filename()));
        return false;
    }

    impl.unload_media_only();

    AVFormatContext* new_fmt_ctx = nullptr;
    AVCodecContext* new_v_dec = nullptr;
    AVCodecContext* new_a_dec = nullptr;
    int v_idx = -1;
    int a_idx = -1;
    if (!open_ffmpeg_streams(video_path, new_fmt_ctx, new_v_dec, new_a_dec, v_idx, a_idx, cancel_flag, out_error)) {
        if (new_v_dec) avcodec_free_context(&new_v_dec);
        if (new_a_dec) avcodec_free_context(&new_a_dec);
        if (new_fmt_ctx) avformat_close_input(&new_fmt_ctx);
        return false;
    }

    if (cancel_flag != nullptr && cancel_flag->load(std::memory_order_acquire)) {
        if (new_v_dec) avcodec_free_context(&new_v_dec);
        if (new_a_dec) avcodec_free_context(&new_a_dec);
        if (new_fmt_ctx) avformat_close_input(&new_fmt_ctx);
        out_error = "Video load cancelled";
        return false;
    }

    SwrContext* new_swr_ctx = nullptr;
    bool rb_ok = false;
    bool dev_ok = false;

    if (new_a_dec) {
        AVChannelLayout out_ch_layout{};
        AVChannelLayout in_ch_layout{};
        av_channel_layout_default(&out_ch_layout, static_cast<int>(kAudioChannels));
        if (new_a_dec->ch_layout.nb_channels > 0) {
            if (av_channel_layout_copy(&in_ch_layout, &new_a_dec->ch_layout) < 0) {
                av_channel_layout_default(&in_ch_layout, 2);
            }
        } else {
            av_channel_layout_default(&in_ch_layout, 2);
        }
        const int swr_alloc_rc = swr_alloc_set_opts2(
            &new_swr_ctx,
            &out_ch_layout,
            AV_SAMPLE_FMT_FLT,
            static_cast<int>(kAudioSampleRate),
            &in_ch_layout,
            new_a_dec->sample_fmt,
            new_a_dec->sample_rate > 0 ? new_a_dec->sample_rate : static_cast<int>(kAudioSampleRate),
            0,
            nullptr);
        const int swr_init_rc = (swr_alloc_rc == 0 && new_swr_ctx != nullptr)
            ? swr_init(new_swr_ctx)
            : swr_alloc_rc;
        if (swr_init_rc >= 0) {
            ma_result rb_res = MA_ERROR;
            {
                std::lock_guard rb_lock(impl.audio_rb_mu);
                rb_res = ma_pcm_rb_init(
                    ma_format_f32, kAudioChannels, kRingBufferFrames, nullptr, nullptr, &impl.audio_rb);
                if (rb_res == MA_SUCCESS) {
                    impl.rb_initialized = true;
                    rb_ok = true;
                }
            }
            if (rb_ok) {
                impl.cb_resample_buf.assign(static_cast<std::size_t>(8192U) * kAudioChannels, 0.0F);
                impl.cb_src_frac = 0.0;
                impl.cb_prev_l = 0.0F;
                impl.cb_prev_r = 0.0F;
                impl.audio_media_usec_played.store(0ULL, std::memory_order_release);
                impl.audio_clock_base_sec.store(0.0, std::memory_order_release);
                impl.audio_playing.store(false, std::memory_order_release);

                ma_device_config dev_cfg = ma_device_config_init(ma_device_type_playback);
                dev_cfg.playback.format = ma_format_f32;
                dev_cfg.playback.channels = kAudioChannels;
                dev_cfg.sampleRate = kAudioSampleRate;
                dev_cfg.dataCallback = &VideoPlayer::Impl::ma_video_audio_callback;
                dev_cfg.pUserData = &impl;
                // Initialize and start directly in-place on impl.audio_dev (never a stack copy).
                const ma_result dev_init_res = ma_device_init(nullptr, &dev_cfg, &impl.audio_dev);
                if (dev_init_res == MA_SUCCESS) {
                    const ma_result dev_start_res = ma_device_start(&impl.audio_dev);
                    if (dev_start_res == MA_SUCCESS) {
                        impl.audio_dev_initialized = true;
                        dev_ok = true;
                    } else {
                        std::cerr << "[VideoPlayer] [audio_init] Non-fatal ma_device_start failed (ma_result="
                                  << static_cast<int>(dev_start_res) << "); continuing video-only playback\n";
                        ma_device_uninit(&impl.audio_dev);
                    }
                } else {
                    std::cerr << "[VideoPlayer] [audio_init] Non-fatal ma_device_init failed (ma_result="
                              << static_cast<int>(dev_init_res) << "); continuing video-only playback\n";
                }
                if (!dev_ok) {
                    std::lock_guard rb_lock(impl.audio_rb_mu);
                    if (impl.rb_initialized) {
                        ma_pcm_rb_uninit(&impl.audio_rb);
                        impl.rb_initialized = false;
                    }
                    rb_ok = false;
                }
            } else {
                std::cerr << "[VideoPlayer] [audio_init] Non-fatal ma_pcm_rb_init failed (ma_result="
                          << static_cast<int>(rb_res) << "); continuing video-only playback\n";
            }
        } else {
            std::cerr << "[VideoPlayer] [audio_init] Non-fatal swr_init failed (" << av_err_str(swr_init_rc)
                      << "); continuing video-only playback\n";
        }
        if (!dev_ok || !rb_ok) {
            if (new_swr_ctx) {
                swr_free(&new_swr_ctx);
            }
            if (new_a_dec) {
                avcodec_free_context(&new_a_dec);
            }
            a_idx = -1;
        }
        av_channel_layout_uninit(&in_ch_layout);
        av_channel_layout_uninit(&out_ch_layout);
    }

    if (cancel_flag != nullptr && cancel_flag->load(std::memory_order_acquire)) {
        if (impl.audio_dev_initialized) {
            ma_device_stop(&impl.audio_dev);
            ma_device_uninit(&impl.audio_dev);
            impl.audio_dev_initialized = false;
        }
        {
            std::lock_guard rb_lock(impl.audio_rb_mu);
            if (impl.rb_initialized) {
                ma_pcm_rb_uninit(&impl.audio_rb);
                impl.rb_initialized = false;
            }
        }
        if (new_swr_ctx) swr_free(&new_swr_ctx);
        if (new_v_dec) avcodec_free_context(&new_v_dec);
        if (new_a_dec) avcodec_free_context(&new_a_dec);
        if (new_fmt_ctx) avformat_close_input(&new_fmt_ctx);
        out_error = "Video load cancelled";
        return false;
    }

    {
        std::lock_guard lock(impl.mu);
        impl.fmt_ctx = new_fmt_ctx;
        impl.v_dec = new_v_dec;
        impl.a_dec = new_a_dec;
        impl.sws_ctx = nullptr; // Created lazily via sws_getCachedContext on first decoded frame
        impl.swr_ctx = new_swr_ctx;
        impl.video_stream_idx = v_idx;
        impl.audio_stream_idx = a_idx;
        const AVStream* v_st = new_fmt_ctx->streams[v_idx];
        impl.video_tb = (v_st != nullptr && v_st->time_base.den > 0) ? v_st->time_base : AVRational{1, 1000};
        if (a_idx >= 0 && new_fmt_ctx->streams[a_idx] != nullptr) {
            impl.audio_tb = new_fmt_ctx->streams[a_idx]->time_base;
        }
        impl.has_audio = (a_idx >= 0) && dev_ok && rb_ok;
        impl.width = new_v_dec->width;
        impl.height = new_v_dec->height;
        double dur_sec = (new_fmt_ctx->duration != AV_NOPTS_VALUE && new_fmt_ctx->duration > 0)
            ? (static_cast<double>(new_fmt_ctx->duration) / static_cast<double>(AV_TIME_BASE))
            : 0.0;
        if (dur_sec <= 0.0 && v_st != nullptr && v_st->duration != AV_NOPTS_VALUE && v_st->duration > 0 &&
            impl.video_tb.den > 0) {
            dur_sec = static_cast<double>(v_st->duration) * av_q2d(impl.video_tb);
        }
        impl.duration_seconds = dur_sec;
        impl.position_seconds = 0.0;
        impl.preview_cap_seconds = (preview_cap_sec > 0.0) ? preview_cap_sec : 0.0;
        impl.current_path = video_path;
        impl.current_file_name = path_to_utf8(video_path.filename());
        impl.last_error.clear();
        impl.loaded = true;
        impl.playing = auto_play;
        impl.paused = false;
        impl.audio_playing.store(auto_play && impl.has_audio, std::memory_order_release);
        impl.stop_thread.store(false, std::memory_order_release);
        impl.decode_thread = std::thread([&impl]() {
            impl.decode_loop();
        });
    }

    return true;
}

VideoPlayer::VideoPlayer()
    : impl_(std::make_unique<Impl>()) {}

VideoPlayer::~VideoPlayer() = default;

bool VideoPlayer::load_file(const std::filesystem::path& video_path, std::string& out_error) {
    impl_->unload_all();
    return impl_->open_and_start(video_path, 0.0, false, nullptr, out_error);
}

void VideoPlayer::load_file_async(
    const std::filesystem::path& video_path,
    double preview_cap_seconds,
    bool auto_play) {
    impl_->unload_all();
    {
        std::lock_guard lock(impl_->mu);
        impl_->last_error.clear();
    }
    const std::uint64_t gen = impl_->load_generation.fetch_add(1ULL, std::memory_order_acq_rel) + 1ULL;
    impl_->cancel_load.store(false, std::memory_order_release);
    impl_->loading.store(true, std::memory_order_release);
    impl_->loader_thread = std::thread([this, video_path, preview_cap_seconds, auto_play, gen]() {
        std::string err;
        const bool ok = impl_->open_and_start(
            video_path, preview_cap_seconds, auto_play, &impl_->cancel_load, err);
        if (!ok &&
            !impl_->cancel_load.load(std::memory_order_acquire) &&
            impl_->load_generation.load(std::memory_order_acquire) == gen) {
            impl_->set_error(err.empty() ? format_stage_error("open_input", "Failed to open video file") : std::move(err));
        }
        if (impl_->load_generation.load(std::memory_order_acquire) == gen) {
            impl_->loading.store(false, std::memory_order_release);
        }
    });
}

bool VideoPlayer::is_loading() const {
    return impl_->loading.load(std::memory_order_acquire);
}

bool VideoPlayer::consume_last_error(std::string& out_error) {
    std::lock_guard lock(impl_->mu);
    if (impl_->last_error.empty()) {
        return false;
    }
    out_error = std::move(impl_->last_error);
    impl_->last_error.clear();
    return true;
}

void VideoPlayer::unload() {
    impl_->unload_all();
}

bool VideoPlayer::play() {
    std::lock_guard lock(impl_->mu);
    if (!impl_->loaded) {
        return false;
    }
    impl_->playing = true;
    impl_->paused = false;
    impl_->audio_playing.store(true, std::memory_order_release);
    impl_->cv.notify_all();
    return true;
}

void VideoPlayer::pause() {
    std::lock_guard lock(impl_->mu);
    if (!impl_->loaded) {
        return;
    }
    impl_->playing = false;
    impl_->paused = true;
    impl_->audio_playing.store(false, std::memory_order_release);
    impl_->cv.notify_all();
}

void VideoPlayer::stop() {
    std::lock_guard lock(impl_->mu);
    if (!impl_->loaded) {
        return;
    }
    impl_->playing = false;
    impl_->paused = false;
    impl_->audio_playing.store(false, std::memory_order_release);
    impl_->seek_requested = true;
    impl_->seek_target_sec = 0.0;
    impl_->cv.notify_all();
}

bool VideoPlayer::seek(double seconds) {
    std::lock_guard lock(impl_->mu);
    if (!impl_->loaded) {
        return false;
    }
    double max_sec = impl_->duration_seconds;
    if (impl_->preview_cap_seconds > 0.0) {
        max_sec = (max_sec > 0.0) ? std::min(max_sec, impl_->preview_cap_seconds) : impl_->preview_cap_seconds;
    }
    const double clamped = (max_sec > 0.0)
        ? std::clamp(seconds, 0.0, max_sec)
        : std::max(0.0, seconds);
    impl_->seek_requested = true;
    impl_->seek_target_sec = clamped;
    impl_->cv.notify_all();
    return true;
}

void VideoPlayer::set_volume(float volume) {
    impl_->volume.store(std::clamp(volume, 0.0F, 1.0F), std::memory_order_release);
}

void VideoPlayer::set_muted(bool muted) {
    impl_->muted.store(muted, std::memory_order_release);
}

bool VideoPlayer::is_muted() const {
    return impl_->muted.load(std::memory_order_acquire);
}

void VideoPlayer::set_playback_speed(float speed) {
    const float clamped = std::isfinite(speed) ? std::clamp(speed, 0.5F, 2.0F) : 1.0F;
    impl_->playback_speed.store(clamped, std::memory_order_release);
}

float VideoPlayer::playback_speed() const {
    return impl_->playback_speed.load(std::memory_order_acquire);
}

void VideoPlayer::set_preview_cap_seconds(double cap_seconds) {
    std::lock_guard lock(impl_->mu);
    impl_->preview_cap_seconds = (cap_seconds > 0.0) ? cap_seconds : 0.0;
}

double VideoPlayer::preview_cap_seconds() const {
    std::lock_guard lock(impl_->mu);
    return impl_->preview_cap_seconds;
}

VideoPlaybackStatus VideoPlayer::status() const {
    std::lock_guard lock(impl_->mu);
    double effective_dur = impl_->duration_seconds;
    if (impl_->preview_cap_seconds > 0.0 && effective_dur > impl_->preview_cap_seconds) {
        effective_dur = impl_->preview_cap_seconds;
    }
    return VideoPlaybackStatus{
        .loaded = impl_->loaded,
        .playing = impl_->playing,
        .paused = impl_->paused,
        .has_audio = impl_->has_audio,
        .muted = impl_->muted.load(std::memory_order_acquire),
        .width = impl_->width,
        .height = impl_->height,
        .position_seconds = impl_->position_seconds,
        .duration_seconds = effective_dur,
        .volume = impl_->volume.load(std::memory_order_acquire),
        .playback_speed = impl_->playback_speed.load(std::memory_order_acquire),
        .current_file_name = impl_->current_file_name,
        .current_path = impl_->current_path,
    };
}

bool VideoPlayer::fetch_latest_frame_rgba(
    std::uint64_t& in_out_serial,
    std::vector<std::uint8_t>& out_rgba,
    int& out_width,
    int& out_height,
    int& out_row_pitch) const {
    std::lock_guard flock(impl_->frame_mu);
    if (impl_->frame_serial == in_out_serial || impl_->latest_rgba.empty() ||
        impl_->latest_w <= 0 || impl_->latest_h <= 0) {
        return false;
    }
    in_out_serial = impl_->frame_serial;
    out_rgba = impl_->latest_rgba;
    out_width = impl_->latest_w;
    out_height = impl_->latest_h;
    out_row_pitch = (impl_->latest_row_pitch > 0) ? impl_->latest_row_pitch : (impl_->latest_w * 4);
    return true;
}

bool VideoPlayer::fetch_latest_frame_rgba(
    std::uint64_t& in_out_serial,
    std::vector<std::uint8_t>& out_rgba,
    int& out_width,
    int& out_height) const {
    std::lock_guard flock(impl_->frame_mu);
    if (impl_->frame_serial == in_out_serial || impl_->latest_rgba.empty() ||
        impl_->latest_w <= 0 || impl_->latest_h <= 0) {
        return false;
    }
    in_out_serial = impl_->frame_serial;
    out_width = impl_->latest_w;
    out_height = impl_->latest_h;
    const int src_pitch = (impl_->latest_row_pitch > 0) ? impl_->latest_row_pitch : (impl_->latest_w * 4);
    const std::size_t row_bytes = static_cast<std::size_t>(impl_->latest_w) * 4U;
    if (src_pitch == static_cast<int>(row_bytes)) {
        out_rgba = impl_->latest_rgba;
    } else {
        out_rgba.resize(row_bytes * static_cast<std::size_t>(impl_->latest_h));
        for (int y = 0; y < impl_->latest_h; ++y) {
            std::memcpy(
                out_rgba.data() + static_cast<std::size_t>(y) * row_bytes,
                impl_->latest_rgba.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(src_pitch),
                row_bytes);
        }
    }
    return true;
}

bool VideoPlayer::verify_video_decodable(
    const std::filesystem::path& video_path,
    VideoMediaInfo& out_info,
    std::string& out_error) {
    out_info = VideoMediaInfo{};
    std::error_code ec;
    if (video_path.empty() || !std::filesystem::exists(video_path, ec) ||
        !std::filesystem::is_regular_file(video_path, ec)) {
        out_error = format_stage_error("open_input", "Video file missing: " + path_to_utf8(video_path));
        return false;
    }
    if (std::filesystem::file_size(video_path, ec) == 0ULL) {
        out_error = format_stage_error("open_input", "Video file is empty (0 bytes): " + path_to_utf8(video_path.filename()));
        return false;
    }

    AVFormatContext* fmt_ctx = nullptr;
    AVCodecContext* v_dec = nullptr;
    AVCodecContext* a_dec = nullptr;
    int v_idx = -1;
    int a_idx = -1;
    if (!open_ffmpeg_streams(video_path, fmt_ctx, v_dec, a_dec, v_idx, a_idx, nullptr, out_error)) {
        if (v_dec) avcodec_free_context(&v_dec);
        if (a_dec) avcodec_free_context(&a_dec);
        if (fmt_ctx) avformat_close_input(&fmt_ctx);
        return false;
    }

    out_info.width = v_dec->width;
    out_info.height = v_dec->height;
    out_info.has_audio = (a_idx >= 0);
    if (fmt_ctx->duration != AV_NOPTS_VALUE && fmt_ctx->duration > 0) {
        out_info.duration_seconds =
            static_cast<double>(fmt_ctx->duration) / static_cast<double>(AV_TIME_BASE);
    }
    const AVRational avg_fps = fmt_ctx->streams[v_idx]->avg_frame_rate;
    if (avg_fps.den > 0 && avg_fps.num > 0) {
        out_info.fps = av_q2d(avg_fps);
    }

    SwsContext* sws_ctx = nullptr;
    AVPacket* pkt = av_packet_alloc();
    AVFrame* frame = av_frame_alloc();
    bool decoded_one = false;
    std::string last_frame_err;

    auto try_scale_frame = [&](const AVFrame* f) -> bool {
        if (f == nullptr || f->data[0] == nullptr || f->linesize[0] == 0) {
            last_frame_err = format_stage_error("decode_frame", "Decoded frame had null plane or zero linesize");
            return false;
        }
        if (f->width <= 0 || f->height <= 0 ||
            f->width > kMaxVideoDimension || f->height > kMaxVideoDimension) {
            last_frame_err = format_stage_error(
                "decode_frame",
                "Invalid frame dimensions: " + std::to_string(f->width) + "x" + std::to_string(f->height));
            return false;
        }
        const int aligned_stride = ((f->width * 4) + 31) & ~31;
        const std::uint64_t bytes =
            static_cast<std::uint64_t>(aligned_stride) * static_cast<std::uint64_t>(f->height);
        if (bytes == 0ULL || bytes > kMaxRgbaFrameBytes) {
            last_frame_err = format_stage_error("sws_scale", "Frame buffer exceeds maximum supported size");
            return false;
        }
        const AVPixelFormat raw_fmt = static_cast<AVPixelFormat>(f->format);
        const AVPixelFormat src_fmt = normalize_sws_pix_fmt(raw_fmt);
        if (!is_sws_supported_pix_fmt(src_fmt)) {
            const char* fname = av_get_pix_fmt_name(raw_fmt);
            last_frame_err = format_stage_error(
                "sws_scale",
                std::string("Unsupported pixel format: ") + (fname ? fname : "unknown"));
            return false;
        }
        sws_ctx = sws_getCachedContext(
            sws_ctx, f->width, f->height, src_fmt,
            f->width, f->height, AV_PIX_FMT_RGBA,
            SWS_BILINEAR, nullptr, nullptr, nullptr);
        if (!sws_ctx) {
            last_frame_err = format_stage_error("sws_scale", "sws_getCachedContext failed");
            return false;
        }
        try {
            std::vector<std::uint8_t> rgba(static_cast<std::size_t>(bytes) + 64U);
            uint8_t* dst[4] = {rgba.data(), nullptr, nullptr, nullptr};
            int stride[4] = {aligned_stride, 0, 0, 0};
            const int scaled_h = sws_scale(sws_ctx, f->data, f->linesize, 0, f->height, dst, stride);
            if (scaled_h > 0) {
                out_info.width = f->width;
                out_info.height = f->height;
                return true;
            }
            last_frame_err = format_stage_error("sws_scale", "sws_scale returned " + std::to_string(scaled_h));
        } catch (const std::bad_alloc&) {
            last_frame_err = format_stage_error("sws_scale", "Insufficient memory for RGBA conversion");
            return false;
        }
        return false;
    };

    if (pkt && frame) {
        while (av_read_frame(fmt_ctx, pkt) >= 0 && !decoded_one) {
            if (pkt->stream_index == v_idx && avcodec_send_packet(v_dec, pkt) >= 0) {
                if (avcodec_receive_frame(v_dec, frame) >= 0) {
                    decoded_one = try_scale_frame(frame);
                }
            }
            av_packet_unref(pkt);
        }
        if (!decoded_one) {
            (void)avcodec_send_packet(v_dec, nullptr);
            if (avcodec_receive_frame(v_dec, frame) >= 0) {
                decoded_one = try_scale_frame(frame);
            }
        }
    }

    if (pkt) av_packet_free(&pkt);
    if (frame) av_frame_free(&frame);
    if (sws_ctx) sws_freeContext(sws_ctx);
    avcodec_free_context(&v_dec);
    if (a_dec) avcodec_free_context(&a_dec);
    avformat_close_input(&fmt_ctx);

    if (!decoded_one) {
        out_error = !last_frame_err.empty()
            ? last_frame_err
            : format_stage_error(
                  "decode_frame",
                  "Failed to decode any video frame from " + path_to_utf8(video_path.filename()));
        return false;
    }
    return true;
}

} // namespace desktop
