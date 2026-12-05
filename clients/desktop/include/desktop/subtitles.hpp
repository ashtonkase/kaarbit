#pragma once

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace desktop {

struct SubtitleCue {
    double start_seconds{0.0};
    double end_seconds{0.0};
    std::string text;
};

class SubtitleTrack {
public:
    bool load_from_file(const std::filesystem::path& path, std::string& out_error);
    bool parse_srt(std::string_view content, std::string& out_error);
    bool parse_vtt(std::string_view content, std::string& out_error);
    bool parse_auto(std::string_view content, std::string_view extension_hint, std::string& out_error);

    void clear();
    bool empty() const noexcept { return cues_.empty(); }
    std::size_t cue_count() const noexcept { return cues_.size(); }
    const std::vector<SubtitleCue>& cues() const noexcept { return cues_; }
    const std::filesystem::path& source_path() const noexcept { return source_path_; }

    std::string active_text_at(double time_seconds) const;

    static std::optional<std::filesystem::path> find_sidecar_for_video(
        const std::filesystem::path& video_path);
    static std::vector<std::filesystem::path> find_all_in_folder(
        const std::filesystem::path& folder_path);

private:
    std::filesystem::path source_path_;
    std::vector<SubtitleCue> cues_;
};

} // namespace desktop
