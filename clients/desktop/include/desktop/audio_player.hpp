#pragma once

#include "desktop/equalizer.hpp"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>

namespace desktop {

struct WavAudioInfo {
    std::uint32_t sample_rate{0};
    std::uint32_t channels{0};
    std::uint64_t total_frames{0};
};

struct PlaybackStatus {
    bool loaded{false};
    bool playing{false};
    bool paused{false};
    bool at_end{false};
    bool muted{false};
    float cursor_seconds{0.0F};
    float length_seconds{0.0F};
    float volume{0.85F};
    std::string current_file_name;
    std::filesystem::path current_path;
};

class AudioPlayer {
public:
    AudioPlayer();
    ~AudioPlayer();

    AudioPlayer(const AudioPlayer&) = delete;
    AudioPlayer& operator=(const AudioPlayer&) = delete;

    bool load_file(const std::filesystem::path& wav_path, std::string& out_error);
    bool play();
    void pause();
    void stop();
    bool seek(float seconds);
    void set_volume(float volume);
    void set_muted(bool muted);
    bool is_muted() const;
    void set_equalizer_settings(const EqualizerSettings& settings);
    EqualizerSettings equalizer_settings() const;
    void set_preview_cap_seconds(float cap_seconds);
    float preview_cap_seconds() const;
    bool is_headless() const;
    bool step_headless_frames(std::uint64_t frame_count);

    PlaybackStatus status() const;

    static bool verify_wav_loadable(
        const std::filesystem::path& wav_path,
        WavAudioInfo& out_info,
        std::string& out_error);

private:
    struct Impl;
    bool ensure_engine_locked(std::string& out_error);
    void unload_sound_locked();

    mutable std::mutex mu_;
    std::unique_ptr<Impl> impl_;
    bool engine_initialized_{false};
    bool sound_loaded_{false};
    bool paused_{false};
    bool muted_{false};
    float volume_{0.85F};
    float preview_cap_seconds_{0.0F};
    EqualizerSettings eq_settings_{};
    std::string current_file_name_;
    std::filesystem::path current_path_;
};

} // namespace desktop
