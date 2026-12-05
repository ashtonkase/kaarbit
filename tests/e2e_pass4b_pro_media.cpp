#include "desktop/audio_player.hpp"
#include "desktop/desktop_controller.hpp"
#include "desktop/equalizer.hpp"
#include "desktop/playback_queue.hpp"
#include "desktop/subtitles.hpp"
#include "desktop/video_player.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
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

void generate_pcm_wav(
    const std::filesystem::path& path,
    std::uint32_t num_frames,
    double freq_hz) {
    constexpr std::uint32_t kSampleRate = 44100U;
    constexpr std::uint16_t kChannels = 2U;
    constexpr std::uint16_t kBitsPerSample = 16U;
    const std::uint32_t data_bytes = num_frames * kChannels * (kBitsPerSample / 8U);

    std::vector<std::uint8_t> buf(44U + data_bytes, 0U);
    std::memcpy(buf.data(), "RIFF", 4);
    write_le32(buf.data() + 4, 36U + data_bytes);
    std::memcpy(buf.data() + 8, "WAVE", 4);
    std::memcpy(buf.data() + 12, "fmt ", 4);
    write_le32(buf.data() + 16, 16U);
    write_le16(buf.data() + 20, 1U);
    write_le16(buf.data() + 22, kChannels);
    write_le32(buf.data() + 24, kSampleRate);
    write_le32(buf.data() + 28, kSampleRate * kChannels * (kBitsPerSample / 8U));
    write_le16(buf.data() + 32, kChannels * (kBitsPerSample / 8U));
    write_le16(buf.data() + 34, kBitsPerSample);
    std::memcpy(buf.data() + 36, "data", 4);
    write_le32(buf.data() + 40, data_bytes);

    constexpr double kPi = 3.14159265358979323846;
    for (std::uint32_t f = 0; f < num_frames; ++f) {
        const double t = static_cast<double>(f) / static_cast<double>(kSampleRate);
        const double s = std::sin(2.0 * kPi * freq_hz * t);
        const auto sample = static_cast<std::int16_t>(s * 12000.0);
        const auto usample = static_cast<std::uint16_t>(sample);
        const std::size_t off = 44U + static_cast<std::size_t>(f) * 4U;
        write_le16(buf.data() + off, usample);
        write_le16(buf.data() + off + 2U, usample);
    }

    std::filesystem::create_directories(path.parent_path());
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    require(static_cast<bool>(ofs), "Failed to create WAV fixture: " + path.string());
    ofs.write(reinterpret_cast<const char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
    ofs.flush();
    require(static_cast<bool>(ofs), "Failed to flush WAV fixture");
}

double compute_rms(const std::vector<float>& pcm) {
    double sum = 0.0;
    for (const float s : pcm) {
        require(std::isfinite(s), "PCM sample must be finite (no NaN/Inf)");
        require(std::abs(s) <= 1.00001F, "PCM sample exceeded [-1.0, 1.0] clipping bound");
        sum += static_cast<double>(s) * static_cast<double>(s);
    }
    return pcm.empty() ? 0.0 : std::sqrt(sum / static_cast<double>(pcm.size()));
}

void test_subtitles(const std::filesystem::path& temp_root) {
    // 1. SRT parsing (UTF-8 BOM, CRLF, multi-line, HTML/ASS tags, overlapping cues)
    const std::string srt_raw =
        "\xEF\xBB\xBF"
        "1\r\n"
        "00:00:01,500 --> 00:00:04,250\r\n"
        "<i>Hello</i> world!\r\n"
        "Second line &amp; more\r\n"
        "\r\n"
        "2\r\n"
        "00:00:03,000 --> 00:00:06,000\r\n"
        "{\\an8}Overlapping cue\r\n"
        "\r\n"
        "3\r\n"
        "00:01:05,000 --> 00:01:08,500\r\n"
        "Final line\r\n";

    desktop::SubtitleTrack srt;
    std::string err;
    require(srt.parse_srt(srt_raw, err), "parse_srt failed: " + err);
    require(srt.cue_count() == 3U, "Expected 3 SRT cues");
    require(srt.active_text_at(1.0).empty(), "Before cue 1 must be empty");
    require(srt.active_text_at(1.5) == "Hello world!\nSecond line & more", "Cue 1 start boundary mismatch");
    require(srt.active_text_at(3.5) == "Hello world!\nSecond line & more\nOverlapping cue", "Overlapping cue mismatch");
    require(srt.active_text_at(4.25) == "Overlapping cue", "Cue 1 end boundary must be exclusive");
    require(srt.active_text_at(6.0).empty(), "Cue 2 end boundary must be exclusive");
    require(srt.active_text_at(65.5) == "Final line", "Minute cue mismatch");
    require(srt.active_text_at(99.0).empty(), "Past EOF must be empty");

    // 2. VTT parsing (WEBVTT header, NOTE, STYLE, MM:SS.mmm & HH:MM:SS.mmm, cue settings)
    const std::string vtt_raw =
        "WEBVTT - Test Track\n"
        "\n"
        "NOTE This comment should be ignored\n"
        "00:00.500 --> 00:02.000\n"
        "Ignored note cue\n"
        "\n"
        "STYLE\n"
        "::cue { color: white; }\n"
        "\n"
        "intro\n"
        "00:02.500 --> 00:05.000 align:middle position:50%\n"
        "<v Narrator>Welcome to <b>KAARBIT</b>\n"
        "Line two\n"
        "\n"
        "00:00:10.000 --> 00:00:12.500\n"
        "Second &lt;cue&gt;\n";

    desktop::SubtitleTrack vtt;
    require(vtt.parse_vtt(vtt_raw, err), "parse_vtt failed: " + err);
    require(vtt.cue_count() == 2U, "Expected 2 VTT cues, got " + std::to_string(vtt.cue_count()));
    require(vtt.active_text_at(2.5) == "Welcome to KAARBIT\nLine two", "VTT short timestamp cue mismatch");
    require(vtt.active_text_at(11.0) == "Second <cue>", "VTT entity decode mismatch");

    // Invalid VTT without header must fail
    desktop::SubtitleTrack bad_vtt;
    require(!bad_vtt.parse_vtt("00:01.000 --> 00:02.000\nBad\n", err), "Missing WEBVTT header must fail");

    // 3. Sidecar auto-detection in pack folder
    const auto movie_dir = temp_root / "movie_pack";
    std::filesystem::create_directories(movie_dir);
    const auto video_path = movie_dir / "neon_film.mp4";
    {
        std::ofstream vf(video_path, std::ios::binary);
        vf << "stub_mp4";
    }
    const auto en_sub = movie_dir / "neon_film.en.vtt";
    {
        std::ofstream sf(en_sub, std::ios::binary);
        sf << vtt_raw;
    }
    const auto detected1 = desktop::SubtitleTrack::find_sidecar_for_video(video_path);
    require(detected1.has_value() && *detected1 == en_sub, "Must detect language sidecar neon_film.en.vtt");

    const auto exact_srt = movie_dir / "neon_film.srt";
    {
        std::ofstream sf(exact_srt, std::ios::binary);
        sf << srt_raw;
    }
    const auto detected2 = desktop::SubtitleTrack::find_sidecar_for_video(video_path);
    require(detected2.has_value() && *detected2 == exact_srt, "Exact stem neon_film.srt must take priority");

    desktop::SubtitleTrack loaded_sub;
    require(loaded_sub.load_from_file(*detected2, err), "load_from_file failed: " + err);
    require(loaded_sub.cue_count() == 3U && loaded_sub.source_path() == exact_srt, "Loaded sidecar mismatch");
}

void test_equalizer_and_persistence(const std::filesystem::path& temp_root) {
    desktop::FiveBandEqualizer eq;
    require(eq.init(2U, 48000U), "FiveBandEqualizer::init failed");
    require(eq.is_initialized(), "FiveBandEqualizer must report initialized");

    constexpr std::size_t kFrames = 4096U;
    constexpr double kPi = 3.14159265358979323846;

    auto make_sine_stereo = [&](double freq_hz, float amp) {
        std::vector<float> buf(kFrames * 2U);
        for (std::size_t f = 0; f < kFrames; ++f) {
            const float s = amp * static_cast<float>(
                std::sin(2.0 * kPi * freq_hz * static_cast<double>(f) / 48000.0));
            buf[f * 2U] = s;
            buf[f * 2U + 1U] = s;
        }
        return buf;
    };

    const std::vector<float> bass_in = make_sine_stereo(60.0, 0.35F);
    const std::vector<float> treble_in = make_sine_stereo(14000.0, 0.35F);
    std::vector<float> out_buf(kFrames * 2U);

    // Bypass check: output must match input exactly
    desktop::EqualizerSettings bypass = desktop::eq_preset_settings(desktop::EqPreset::BassBoost);
    bypass.enabled = false;
    eq.apply_settings(bypass);
    eq.process_pcm_f32(out_buf.data(), bass_in.data(), kFrames);
    for (std::size_t i = 0; i < out_buf.size(); ++i) {
        require(out_buf[i] == bass_in[i], "Bypassed EQ must pass audio bit-identically");
    }

    // Flat vs Bass Boost on 60 Hz
    eq.apply_settings(desktop::eq_preset_settings(desktop::EqPreset::Flat));
    eq.process_pcm_f32(out_buf.data(), bass_in.data(), kFrames);
    const double flat_bass_rms = compute_rms(out_buf);

    eq.apply_settings(desktop::eq_preset_settings(desktop::EqPreset::BassBoost));
    eq.process_pcm_f32(out_buf.data(), bass_in.data(), kFrames);
    const double boosted_bass_rms = compute_rms(out_buf);
    require(boosted_bass_rms > flat_bass_rms * 1.4, "Bass Boost preset must significantly boost 60 Hz RMS");

    // High-shelf -12 dB cut on 14 kHz
    eq.apply_settings(desktop::eq_preset_settings(desktop::EqPreset::Flat));
    eq.process_pcm_f32(out_buf.data(), treble_in.data(), kFrames);
    const double flat_treble_rms = compute_rms(out_buf);

    desktop::EqualizerSettings treble_cut{};
    treble_cut.enabled = true;
    treble_cut.preset_name = "Custom";
    treble_cut.band_gains_db = {0.0F, 0.0F, 0.0F, 0.0F, -12.0F};
    eq.apply_settings(treble_cut);
    eq.process_pcm_f32(out_buf.data(), treble_in.data(), kFrames);
    const double cut_treble_rms = compute_rms(out_buf);
    require(cut_treble_rms < flat_treble_rms * 0.65, "14 kHz -12 dB shelf must attenuate 14 kHz RMS");

    // All presets + extreme +12 dB hot input must produce zero NaN/Inf and zero clipping
    const std::vector<float> hot_in = make_sine_stereo(230.0, 0.85F);
    for (const auto preset : {
             desktop::EqPreset::Flat,
             desktop::EqPreset::BassBoost,
             desktop::EqPreset::Vocal,
             desktop::EqPreset::Electronic,
             desktop::EqPreset::Cinematic}) {
        eq.apply_settings(desktop::eq_preset_settings(preset));
        eq.process_pcm_f32(out_buf.data(), hot_in.data(), kFrames);
        (void)compute_rms(out_buf);
    }

    desktop::EqualizerSettings max_boost{};
    max_boost.enabled = true;
    max_boost.preset_name = "MaxBoost";
    max_boost.band_gains_db = {12.0F, 12.0F, 12.0F, 12.0F, 12.0F};
    eq.apply_settings(max_boost);
    eq.process_pcm_f32(out_buf.data(), hot_in.data(), kFrames);
    (void)compute_rms(out_buf);

    eq.uninit();

    // AudioPlayer integration + state.json persistence
    const auto wav_path = temp_root / "eq_test.wav";
    generate_pcm_wav(wav_path, 44100U, 440.0);

    const auto storage_dir = temp_root / "ctrl_storage";
    const auto state_path = temp_root / "ctrl_profile" / "state.json";
    std::string err;

    {
        desktop::DesktopController ctrl;
        require(ctrl.connect(
            desktop::DesktopConfig{
                .server_http_url = "http://127.0.0.1:1",
                .user_id = desktop::DesktopController::generate_uuid_v4(),
                .user_handle = "EqTester",
                .storage_dir = storage_dir,
                .profile_name = "eq_test",
                .state_file_path = state_path,
            },
            err),
            "DesktopController::connect failed: " + err);

        desktop::EqualizerSettings custom_eq = desktop::eq_preset_settings(desktop::EqPreset::Electronic);
        custom_eq.band_gains_db[2] = 4.25F;
        custom_eq.preset_name = "Custom";
        ctrl.set_equalizer_settings(custom_eq, true);

        require(ctrl.audio_player().load_file(wav_path, err), "AudioPlayer::load_file failed: " + err);
        require(ctrl.audio_player().play(), "AudioPlayer::play failed");
        ctrl.audio_player().set_muted(true);
        require(ctrl.audio_player().is_muted(), "AudioPlayer mute state mismatch");
        ctrl.audio_player().set_muted(false);
        require(ctrl.audio_player().seek(0.25F), "AudioPlayer::seek failed");
        ctrl.audio_player().stop();
        ctrl.disconnect();
    }

    {
        desktop::DesktopController reloaded;
        require(reloaded.connect(
            desktop::DesktopConfig{
                .server_http_url = "http://127.0.0.1:1",
                .storage_dir = storage_dir,
                .profile_name = "eq_test",
                .state_file_path = state_path,
            },
            err),
            "Reloaded DesktopController::connect failed: " + err);

        const desktop::EqualizerSettings restored = reloaded.equalizer_settings();
        require(restored.enabled, "Restored EQ enabled flag mismatch");
        require(restored.preset_name == "Custom", "Restored EQ preset_name mismatch");
        require(std::abs(restored.band_gains_db[0] - 5.5F) < 0.01F, "Restored band 0 gain mismatch");
        require(std::abs(restored.band_gains_db[2] - 4.25F) < 0.01F, "Restored band 2 gain mismatch");
        require(std::abs(restored.band_gains_db[4] - 4.5F) < 0.01F, "Restored band 4 gain mismatch");
        reloaded.disconnect();
    }
}

void test_playback_queue() {
    std::vector<desktop::LibraryTrack> tracks;
    for (int i = 1; i <= 6; ++i) {
        tracks.push_back(desktop::LibraryTrack{
            .pack_id = "album-1",
            .file_name = "track_" + std::to_string(i) + ".wav",
            .relative_path = "track_" + std::to_string(i) + ".wav",
            .pack_title = "Album One",
            .artist = "Artist",
            .full_path = std::filesystem::path("C:/music/track_" + std::to_string(i) + ".wav"),
        });
    }

    desktop::PlaybackQueue q;
    q.set_rng_seed(42ULL);
    q.set_queue(tracks, 0U);
    require(q.size() == 6U, "Queue size must be 6");
    require(q.current_track()->file_name == "track_1.wav", "Start track mismatch");

    // RepeatMode::Off sequential forward & backward
    q.set_repeat_mode(desktop::RepeatMode::Off);
    require(q.previous() == nullptr, "previous() at index 0 with Repeat Off must return nullptr");
    for (int i = 2; i <= 6; ++i) {
        const auto* t = q.next(false);
        require(t != nullptr && t->file_name == ("track_" + std::to_string(i) + ".wav"), "Sequential next mismatch");
    }
    require(q.next(false) == nullptr, "next() past end with Repeat Off must return nullptr");
    const auto* back = q.previous();
    require(back != nullptr && back->file_name == "track_5.wav", "previous() from last track mismatch");

    // RepeatMode::All wrap-around
    q.set_repeat_mode(desktop::RepeatMode::All);
    require(q.jump_to_order_pos(5U), "jump_to_order_pos(5) failed");
    const auto* wrapped_next = q.next(false);
    require(wrapped_next != nullptr && wrapped_next->file_name == "track_1.wav", "Repeat All next wrap mismatch");
    const auto* wrapped_prev = q.previous();
    require(wrapped_prev != nullptr && wrapped_prev->file_name == "track_6.wav", "Repeat All prev wrap mismatch");

    // RepeatMode::One: auto-advance repeats same track, user next advances
    q.set_repeat_mode(desktop::RepeatMode::One);
    require(q.jump_to_order_pos(2U), "jump_to_order_pos(2) failed");
    const auto* stay = q.next(false);
    require(stay != nullptr && stay->file_name == "track_3.wav", "Repeat One auto-advance must stay on track 3");
    const auto* user_skip = q.next(true);
    require(user_skip != nullptr && user_skip->file_name == "track_4.wav", "Repeat One user next must advance");

    // Shuffle: pins current track at pos 0, visits all 6 unique tracks, restores canonical on disable
    q.set_repeat_mode(desktop::RepeatMode::Off);
    q.set_shuffle(true);
    require(q.current_order_pos() == 0U, "Enabling shuffle must pin current track at order pos 0");
    require(q.current_track()->file_name == "track_4.wav", "Pinned track must remain track_4.wav");

    std::vector<std::string> shuffled_seq;
    shuffled_seq.push_back(q.current_track()->file_name);
    for (int step = 0; step < 5; ++step) {
        const auto* t = q.next(true);
        require(t != nullptr, "Shuffled next unexpectedly returned nullptr");
        shuffled_seq.push_back(t->file_name);
    }
    require(q.next(true) == nullptr, "Shuffled end with Repeat Off must return nullptr");
    std::set<std::string> unique_seen(shuffled_seq.begin(), shuffled_seq.end());
    require(unique_seen.size() == 6U, "Shuffle must visit all 6 tracks without duplicates");

    q.set_shuffle(false);
    require(q.current_track()->file_name == shuffled_seq.back(), "Disabling shuffle must keep current track");
}

void test_video_controls() {
    desktop::VideoPlayer vp;
    vp.set_playback_speed(0.25F);
    require(std::abs(vp.playback_speed() - 0.5F) < 0.001F, "Speed lower bound clamp failed");
    vp.set_playback_speed(1.5F);
    require(std::abs(vp.playback_speed() - 1.5F) < 0.001F, "Speed 1.5x set failed");
    vp.set_playback_speed(3.0F);
    require(std::abs(vp.playback_speed() - 2.0F) < 0.001F, "Speed upper bound clamp failed");

    vp.set_muted(true);
    require(vp.is_muted(), "VideoPlayer mute failed");
    const auto st = vp.status();
    require(st.muted && std::abs(st.playback_speed - 2.0F) < 0.001F, "VideoPlaybackStatus mismatch");
}

} // namespace

int main() {
    std::filesystem::path temp_root;
    try {
        temp_root = std::filesystem::temp_directory_path() /
                    ("kaarbit_pass4b_" + desktop::DesktopController::generate_uuid_v4());
        std::filesystem::create_directories(temp_root);

        test_subtitles(temp_root);
        test_equalizer_and_persistence(temp_root);
        test_playback_queue();
        test_video_controls();

        std::error_code ec;
        std::filesystem::remove_all(temp_root, ec);

        std::cout << "[PASS] Pass 4B Acceptance Gate (e2e_pass4b_pro_media)\n"
                  << "  .srt/.vtt subtitle parser & sidecars    = verified\n"
                  << "  5-band miniaudio EQ & state.json persist  = verified\n"
                  << "  Album queue next/prev/shuffle/repeat      = verified\n"
                  << "  VideoPlayer speed & mute controls         = verified\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "[FAIL] e2e_pass4b_pro_media: " << ex.what() << '\n';
        if (!temp_root.empty()) {
            std::error_code ec;
            std::filesystem::remove_all(temp_root, ec);
        }
        return 1;
    }
}
