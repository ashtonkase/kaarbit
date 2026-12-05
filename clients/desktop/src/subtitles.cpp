#include "desktop/subtitles.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>
#include <system_error>

namespace desktop {

namespace {

std::string to_lower_ascii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (const char c : s) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return out;
}

std::string trim_ws(std::string_view s) {
    std::size_t b = 0;
    while (b < s.size() && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n')) {
        ++b;
    }
    std::size_t e = s.size();
    while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r' || s[e - 1] == '\n')) {
        --e;
    }
    return std::string(s.substr(b, e - b));
}

bool is_digits_only(std::string_view s) noexcept {
    if (s.empty()) {
        return false;
    }
    for (const char c : s) {
        if (c < '0' || c > '9') {
            return false;
        }
    }
    return true;
}

std::string normalize_subtitle_content(std::string_view raw) {
    if (raw.size() >= 3U &&
        static_cast<unsigned char>(raw[0]) == 0xEFU &&
        static_cast<unsigned char>(raw[1]) == 0xBBU &&
        static_cast<unsigned char>(raw[2]) == 0xBFU) {
        raw.remove_prefix(3U);
    }
    std::string out;
    out.reserve(raw.size());
    for (std::size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] == '\r') {
            out.push_back('\n');
            if (i + 1U < raw.size() && raw[i + 1U] == '\n') {
                ++i;
            }
        } else {
            out.push_back(raw[i]);
        }
    }
    return out;
}

bool parse_uint_field(std::string_view s, int& out_val) noexcept {
    if (s.empty()) {
        return false;
    }
    int v = 0;
    for (const char c : s) {
        if (c < '0' || c > '9') {
            return false;
        }
        v = v * 10 + (c - '0');
    }
    out_val = v;
    return true;
}

bool parse_timestamp_token(std::string_view tok, bool allow_short_mm_ss, double& out_sec) noexcept {
    const std::string t = trim_ws(tok);
    if (t.empty()) {
        return false;
    }

    std::size_t sep_pos = t.find(',');
    if (sep_pos == std::string::npos) {
        sep_pos = t.find('.');
    }
    if (sep_pos == std::string::npos) {
        return false;
    }

    const std::string_view hms(t.data(), sep_pos);
    const std::string_view ms_str(t.data() + sep_pos + 1U, t.size() - sep_pos - 1U);
    if (ms_str.empty() || ms_str.size() > 3U) {
        return false;
    }

    int ms = 0;
    if (!parse_uint_field(ms_str, ms)) {
        return false;
    }
    if (ms_str.size() == 1U) {
        ms *= 100;
    } else if (ms_str.size() == 2U) {
        ms *= 10;
    }

    const std::size_t c1 = hms.find(':');
    if (c1 == std::string::npos) {
        return false;
    }
    const std::size_t c2 = hms.find(':', c1 + 1U);

    int hours = 0;
    int mins = 0;
    int secs = 0;
    if (c2 == std::string::npos) {
        if (!allow_short_mm_ss) {
            return false;
        }
        if (!parse_uint_field(hms.substr(0, c1), mins) ||
            !parse_uint_field(hms.substr(c1 + 1U), secs)) {
            return false;
        }
    } else {
        if (!parse_uint_field(hms.substr(0, c1), hours) ||
            !parse_uint_field(hms.substr(c1 + 1U, c2 - c1 - 1U), mins) ||
            !parse_uint_field(hms.substr(c2 + 1U), secs)) {
            return false;
        }
    }

    if (mins < 0 || mins >= 60 || secs < 0 || secs >= 60) {
        return false;
    }

    out_sec = static_cast<double>(hours) * 3600.0 +
              static_cast<double>(mins) * 60.0 +
              static_cast<double>(secs) +
              static_cast<double>(ms) / 1000.0;
    return true;
}

bool parse_timing_line(
    std::string_view line,
    bool allow_short_mm_ss,
    double& out_start,
    double& out_end) noexcept {
    const std::size_t arrow = line.find("-->");
    if (arrow == std::string::npos) {
        return false;
    }
    const std::string_view left = line.substr(0, arrow);
    std::string_view right = line.substr(arrow + 3U);

    // Trim leading whitespace on right, then take first whitespace-delimited token as end timestamp
    std::size_t rb = 0;
    while (rb < right.size() && (right[rb] == ' ' || right[rb] == '\t')) {
        ++rb;
    }
    right.remove_prefix(rb);
    std::size_t re = 0;
    while (re < right.size() && right[re] != ' ' && right[re] != '\t') {
        ++re;
    }
    const std::string_view end_tok = right.substr(0, re);

    if (!parse_timestamp_token(left, allow_short_mm_ss, out_start) ||
        !parse_timestamp_token(end_tok, allow_short_mm_ss, out_end)) {
        return false;
    }
    return out_end > out_start;
}

std::string clean_cue_line(std::string_view line) {
    std::string stripped;
    stripped.reserve(line.size());
    for (std::size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (c == '<') {
            const std::size_t close = line.find('>', i + 1U);
            if (close != std::string_view::npos) {
                i = close;
                continue;
            }
        }
        if (c == '{' && i + 1U < line.size() && line[i + 1U] == '\\') {
            const std::size_t close = line.find('}', i + 1U);
            if (close != std::string_view::npos) {
                i = close;
                continue;
            }
        }
        stripped.push_back(c);
    }

    // Decode common HTML entities
    std::string out;
    out.reserve(stripped.size());
    for (std::size_t i = 0; i < stripped.size(); ++i) {
        if (stripped[i] == '&') {
            const std::string_view rem(stripped.data() + i, stripped.size() - i);
            if (rem.starts_with("&amp;")) {
                out.push_back('&');
                i += 4U;
                continue;
            }
            if (rem.starts_with("&lt;")) {
                out.push_back('<');
                i += 3U;
                continue;
            }
            if (rem.starts_with("&gt;")) {
                out.push_back('>');
                i += 3U;
                continue;
            }
            if (rem.starts_with("&nbsp;")) {
                out.push_back(' ');
                i += 5U;
                continue;
            }
            if (rem.starts_with("&quot;")) {
                out.push_back('"');
                i += 5U;
                continue;
            }
            if (rem.starts_with("&#39;") || rem.starts_with("&apos;")) {
                out.push_back('\'');
                i += rem.starts_with("&#39;") ? 4U : 5U;
                continue;
            }
        }
        out.push_back(stripped[i]);
    }
    return trim_ws(out);
}

std::vector<std::string> split_lines(const std::string& text) {
    std::vector<std::string> lines;
    std::size_t start = 0;
    while (start <= text.size()) {
        const std::size_t nl = text.find('\n', start);
        if (nl == std::string::npos) {
            lines.push_back(text.substr(start));
            break;
        }
        lines.push_back(text.substr(start, nl - start));
        start = nl + 1U;
    }
    return lines;
}

bool is_subtitle_ext(const std::filesystem::path& p) {
    const std::string ext = to_lower_ascii(p.extension().string());
    return ext == ".srt" || ext == ".vtt";
}

} // namespace

bool SubtitleTrack::load_from_file(const std::filesystem::path& path, std::string& out_error) {
    std::error_code ec;
    if (path.empty() || !std::filesystem::exists(path, ec) || !std::filesystem::is_regular_file(path, ec)) {
        out_error = "Subtitle file does not exist: " + path.string();
        return false;
    }
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) {
        out_error = "Failed to open subtitle file: " + path.string();
        return false;
    }
    const std::string raw((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    if (!parse_auto(raw, path.extension().string(), out_error)) {
        return false;
    }
    source_path_ = path;
    return true;
}

bool SubtitleTrack::parse_srt(std::string_view content, std::string& out_error) {
    const std::string norm = normalize_subtitle_content(content);
    const std::vector<std::string> lines = split_lines(norm);

    std::vector<SubtitleCue> parsed;
    std::size_t i = 0;
    while (i < lines.size()) {
        const std::string trimmed = trim_ws(lines[i]);
        if (trimmed.empty()) {
            ++i;
            continue;
        }

        std::size_t timing_idx = i;
        if (is_digits_only(trimmed) && i + 1U < lines.size() && lines[i + 1U].find("-->") != std::string::npos) {
            timing_idx = i + 1U;
        } else if (trimmed.find("-->") == std::string::npos) {
            ++i;
            continue;
        }

        double start_sec = 0.0;
        double end_sec = 0.0;
        if (!parse_timing_line(lines[timing_idx], false, start_sec, end_sec)) {
            ++i;
            continue;
        }

        std::string cue_text;
        std::size_t j = timing_idx + 1U;
        while (j < lines.size()) {
            const std::string raw_line = trim_ws(lines[j]);
            if (raw_line.empty()) {
                break;
            }
            const std::string cleaned = clean_cue_line(raw_line);
            if (!cleaned.empty()) {
                if (!cue_text.empty()) {
                    cue_text.push_back('\n');
                }
                cue_text.append(cleaned);
            }
            ++j;
        }

        if (!cue_text.empty()) {
            parsed.push_back(SubtitleCue{
                .start_seconds = start_sec,
                .end_seconds = end_sec,
                .text = std::move(cue_text),
            });
        }
        i = j + 1U;
    }

    if (parsed.empty()) {
        out_error = "No valid SRT subtitle cues found";
        return false;
    }

    std::sort(parsed.begin(), parsed.end(), [](const SubtitleCue& a, const SubtitleCue& b) {
        if (a.start_seconds != b.start_seconds) {
            return a.start_seconds < b.start_seconds;
        }
        return a.end_seconds < b.end_seconds;
    });

    cues_ = std::move(parsed);
    source_path_.clear();
    return true;
}

bool SubtitleTrack::parse_vtt(std::string_view content, std::string& out_error) {
    const std::string norm = normalize_subtitle_content(content);
    const std::vector<std::string> lines = split_lines(norm);

    std::size_t i = 0;
    while (i < lines.size() && trim_ws(lines[i]).empty()) {
        ++i;
    }
    if (i >= lines.size() || !trim_ws(lines[i]).starts_with("WEBVTT")) {
        out_error = "Missing WEBVTT header";
        return false;
    }
    ++i;

    // Skip optional header metadata lines until first blank line
    while (i < lines.size() && !trim_ws(lines[i]).empty()) {
        ++i;
    }

    std::vector<SubtitleCue> parsed;
    while (i < lines.size()) {
        const std::string trimmed = trim_ws(lines[i]);
        if (trimmed.empty()) {
            ++i;
            continue;
        }

        // Skip NOTE, STYLE, REGION blocks
        if (trimmed == "NOTE" || trimmed.starts_with("NOTE ") ||
            trimmed == "STYLE" || trimmed.starts_with("STYLE ") ||
            trimmed == "REGION" || trimmed.starts_with("REGION ")) {
            ++i;
            while (i < lines.size() && !trim_ws(lines[i]).empty()) {
                ++i;
            }
            continue;
        }

        std::size_t timing_idx = i;
        if (trimmed.find("-->") == std::string::npos) {
            // Optional cue identifier line before timing line
            if (i + 1U < lines.size() && lines[i + 1U].find("-->") != std::string::npos) {
                timing_idx = i + 1U;
            } else {
                ++i;
                continue;
            }
        }

        double start_sec = 0.0;
        double end_sec = 0.0;
        if (!parse_timing_line(lines[timing_idx], true, start_sec, end_sec)) {
            ++i;
            continue;
        }

        std::string cue_text;
        std::size_t j = timing_idx + 1U;
        while (j < lines.size()) {
            const std::string raw_line = trim_ws(lines[j]);
            if (raw_line.empty()) {
                break;
            }
            const std::string cleaned = clean_cue_line(raw_line);
            if (!cleaned.empty()) {
                if (!cue_text.empty()) {
                    cue_text.push_back('\n');
                }
                cue_text.append(cleaned);
            }
            ++j;
        }

        if (!cue_text.empty()) {
            parsed.push_back(SubtitleCue{
                .start_seconds = start_sec,
                .end_seconds = end_sec,
                .text = std::move(cue_text),
            });
        }
        i = j + 1U;
    }

    if (parsed.empty()) {
        out_error = "No valid WebVTT subtitle cues found";
        return false;
    }

    std::sort(parsed.begin(), parsed.end(), [](const SubtitleCue& a, const SubtitleCue& b) {
        if (a.start_seconds != b.start_seconds) {
            return a.start_seconds < b.start_seconds;
        }
        return a.end_seconds < b.end_seconds;
    });

    cues_ = std::move(parsed);
    source_path_.clear();
    return true;
}

bool SubtitleTrack::parse_auto(
    std::string_view content,
    std::string_view extension_hint,
    std::string& out_error) {
    const std::string ext = to_lower_ascii(extension_hint);
    if (ext == ".vtt") {
        return parse_vtt(content, out_error);
    }
    if (ext == ".srt") {
        return parse_srt(content, out_error);
    }

    const std::string norm = normalize_subtitle_content(content);
    const std::string trimmed = trim_ws(norm);
    if (trimmed.starts_with("WEBVTT")) {
        return parse_vtt(content, out_error);
    }
    return parse_srt(content, out_error);
}

void SubtitleTrack::clear() {
    source_path_.clear();
    cues_.clear();
}

std::string SubtitleTrack::active_text_at(double time_seconds) const {
    if (cues_.empty() || time_seconds < 0.0) {
        return {};
    }
    std::string result;
    for (const auto& cue : cues_) {
        if (cue.start_seconds > time_seconds) {
            break;
        }
        if (time_seconds >= cue.start_seconds && time_seconds < cue.end_seconds) {
            if (!result.empty()) {
                result.push_back('\n');
            }
            result.append(cue.text);
        }
    }
    return result;
}

std::vector<std::filesystem::path> SubtitleTrack::find_all_in_folder(
    const std::filesystem::path& folder_path) {
    std::vector<std::filesystem::path> out;
    std::error_code ec;
    if (folder_path.empty() || !std::filesystem::exists(folder_path, ec) ||
        !std::filesystem::is_directory(folder_path, ec)) {
        return out;
    }
    for (const auto& entry : std::filesystem::directory_iterator(folder_path, ec)) {
        if (ec || !entry.is_regular_file(ec)) {
            continue;
        }
        if (is_subtitle_ext(entry.path())) {
            out.push_back(entry.path());
        }
    }
    std::sort(out.begin(), out.end(), [](const std::filesystem::path& a, const std::filesystem::path& b) {
        return to_lower_ascii(a.filename().string()) < to_lower_ascii(b.filename().string());
    });
    return out;
}

std::optional<std::filesystem::path> SubtitleTrack::find_sidecar_for_video(
    const std::filesystem::path& video_path) {
    if (video_path.empty()) {
        return std::nullopt;
    }
    const auto folder = video_path.parent_path();
    const auto candidates = find_all_in_folder(folder);
    if (candidates.empty()) {
        return std::nullopt;
    }

    const std::string video_stem = to_lower_ascii(video_path.stem().string());

    // Priority 1: Exact stem match (<stem>.srt or <stem>.vtt)
    for (const char* preferred_ext : {".srt", ".vtt"}) {
        for (const auto& p : candidates) {
            if (to_lower_ascii(p.stem().string()) == video_stem &&
                to_lower_ascii(p.extension().string()) == preferred_ext) {
                return p;
            }
        }
    }

    // Priority 2: Language-tagged sidecar (<stem>.en.srt, <stem>.*.srt/vtt)
    for (const auto& p : candidates) {
        const std::string sub_stem = to_lower_ascii(p.stem().string());
        if (sub_stem.starts_with(video_stem + ".en")) {
            return p;
        }
    }
    for (const auto& p : candidates) {
        const std::string sub_stem = to_lower_ascii(p.stem().string());
        if (sub_stem.starts_with(video_stem + ".")) {
            return p;
        }
    }

    // Priority 3: First subtitle file in the same pack folder
    return candidates.front();
}

} // namespace desktop
