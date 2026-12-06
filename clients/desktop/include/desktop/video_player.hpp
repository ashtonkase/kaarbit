#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace desktop {

struct VideoMediaInfo {
    int width{0};
    int height{0};
    double duration_seconds{0.0};
    double fps{0.0};
    bool has_audio{false};
};

struct VideoPlaybackStatus {
    bool loaded{false};
    bool playing{false};
    bool paused{false};
    bool has_audio{false};
    bool muted{false};
    int width{0};
    int height{0};
    double position_seconds{0.0};
    double duration_seconds{0.0};
    float volume{0.85F};
    float playback_speed{1.0F};
    std::string current_file_name;
    std::filesystem::path current_path;
};

class VideoPlayer {
public:
    VideoPlayer();
    ~VideoPlayer();

    VideoPlayer(const VideoPlayer&) = delete;
    VideoPlayer& operator=(const VideoPlayer&) = delete;

    bool load_file(const std::filesystem::path& video_path, std::string& out_error);
    void load_file_async(
        const std::filesystem::path& video_path,
        double preview_cap_seconds = 0.0,
        bool auto_play = true);
    bool is_loading() const;
    bool consume_last_error(std::string& out_error);
    void unload();

    bool play();
    void pause();
    void stop();
    bool seek(double seconds);
    void set_volume(float volume);
    void set_muted(bool muted);
    bool is_muted() const;
    void set_playback_speed(float speed);
    float playback_speed() const;
    void set_preview_cap_seconds(double cap_seconds);
    double preview_cap_seconds() const;

    VideoPlaybackStatus status() const;

    // Copies the latest decoded RGBA frame if frame_serial > in_out_serial.
    // The 4-arg overload always returns tightly packed width * height * 4 bytes.
    bool fetch_latest_frame_rgba(
        std::uint64_t& in_out_serial,
        std::vector<std::uint8_t>& out_rgba,
        int& out_width,
        int& out_height) const;

    bool fetch_latest_frame_rgba(
        std::uint64_t& in_out_serial,
        std::vector<std::uint8_t>& out_rgba,
        int& out_width,
        int& out_height,
        int& out_row_pitch) const;

    static bool verify_video_decodable(
        const std::filesystem::path& video_path,
        VideoMediaInfo& out_info,
        std::string& out_error);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace desktop
