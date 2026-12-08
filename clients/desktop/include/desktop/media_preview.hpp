#pragma once

#include <atomic>
#include <filesystem>
#include <string>

namespace desktop {

inline constexpr double kMaxMusicPreviewSeconds = 30.0;
inline constexpr double kMaxVideoPreviewSeconds = 120.0;
inline constexpr double kMaxMovieTrailerSeconds = kMaxVideoPreviewSeconds;

bool probe_media_duration_seconds(
    const std::filesystem::path& input_path,
    double& out_duration_sec,
    std::string& out_error);

bool generate_music_preview_30s(
    const std::filesystem::path& source_audio_path,
    const std::filesystem::path& output_preview_path,
    std::string& out_error,
    double max_seconds = kMaxMusicPreviewSeconds,
    const std::atomic<bool>* cancel_flag = nullptr);

bool trim_movie_trailer_60s(
    const std::filesystem::path& source_video_path,
    const std::filesystem::path& output_trailer_path,
    bool& out_was_trimmed,
    std::string& out_error,
    double max_seconds = kMaxVideoPreviewSeconds,
    const std::atomic<bool>* cancel_flag = nullptr);

bool clip_video_preview_120s(
    const std::filesystem::path& source_video_path,
    const std::filesystem::path& output_preview_path,
    bool& out_was_trimmed,
    std::string& out_error,
    double max_seconds = kMaxVideoPreviewSeconds,
    const std::atomic<bool>* cancel_flag = nullptr);

bool verify_media_watermark_with_ffmpeg(
    const std::filesystem::path& media_path,
    std::string& out_receipt_id_uuid,
    std::string& out_method,
    std::string& out_error);

} // namespace desktop
