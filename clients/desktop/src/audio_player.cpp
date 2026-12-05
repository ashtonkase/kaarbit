#include "desktop/audio_player.hpp"

#if defined(_MSC_VER)
#pragma warning(push, 0)
#endif
#include <miniaudio.h>
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

#include <algorithm>
#include <vector>

namespace desktop {

struct AudioPlayer::Impl {
    ma_engine engine{};
    ma_sound sound{};
};

AudioPlayer::AudioPlayer()
    : impl_(std::make_unique<Impl>()) {}

AudioPlayer::~AudioPlayer() {
    std::lock_guard lock(mu_);
    unload_sound_locked();
    if (engine_initialized_) {
        ma_engine_uninit(&impl_->engine);
        engine_initialized_ = false;
    }
}

bool AudioPlayer::ensure_engine_locked(std::string& out_error) {
    if (engine_initialized_) {
        return true;
    }

    ma_engine_config cfg = ma_engine_config_init();
    ma_result res = ma_engine_init(&cfg, &impl_->engine);
    if (res != MA_SUCCESS) {
        // Fallback to headless/noDevice mode when no audio output hardware is present (e.g. CI).
        cfg.noDevice = MA_TRUE;
        cfg.channels = 2;
        cfg.sampleRate = 44100;
        res = ma_engine_init(&cfg, &impl_->engine);
        if (res != MA_SUCCESS) {
            out_error = "ma_engine_init failed (code " + std::to_string(static_cast<int>(res)) + ")";
            return false;
        }
    }

    engine_initialized_ = true;
    return true;
}

void AudioPlayer::unload_sound_locked() {
    if (sound_loaded_) {
        ma_sound_stop(&impl_->sound);
        ma_sound_uninit(&impl_->sound);
        sound_loaded_ = false;
    }
    paused_ = false;
}

bool AudioPlayer::load_file(const std::filesystem::path& wav_path, std::string& out_error) {
    std::error_code ec;
    if (!std::filesystem::exists(wav_path, ec) || !std::filesystem::is_regular_file(wav_path, ec)) {
        out_error = "Audio file does not exist: " + wav_path.string();
        return false;
    }

    std::lock_guard lock(mu_);
    if (!ensure_engine_locked(out_error)) {
        return false;
    }

    unload_sound_locked();

    const std::wstring wpath = wav_path.wstring();
    const ma_result res = ma_sound_init_from_file_w(
        &impl_->engine,
        wpath.c_str(),
        MA_SOUND_FLAG_DECODE,
        nullptr,
        nullptr,
        &impl_->sound);
    if (res != MA_SUCCESS) {
        out_error = "ma_sound_init_from_file_w failed (code " + std::to_string(static_cast<int>(res)) + ")";
        return false;
    }

    ma_sound_set_volume(&impl_->sound, volume_);
    sound_loaded_ = true;
    paused_ = false;
    current_path_ = wav_path;
    current_file_name_ = wav_path.filename().string();
    return true;
}

bool AudioPlayer::play() {
    std::lock_guard lock(mu_);
    if (!sound_loaded_) {
        return false;
    }
    if (ma_sound_at_end(&impl_->sound) == MA_TRUE) {
        ma_sound_seek_to_pcm_frame(&impl_->sound, 0);
    }
    const ma_result res = ma_sound_start(&impl_->sound);
    if (res != MA_SUCCESS) {
        return false;
    }
    paused_ = false;
    return true;
}

void AudioPlayer::pause() {
    std::lock_guard lock(mu_);
    if (!sound_loaded_) {
        return;
    }
    ma_sound_stop(&impl_->sound);
    paused_ = true;
}

void AudioPlayer::stop() {
    std::lock_guard lock(mu_);
    if (!sound_loaded_) {
        return;
    }
    ma_sound_stop(&impl_->sound);
    ma_sound_seek_to_pcm_frame(&impl_->sound, 0);
    paused_ = false;
}

bool AudioPlayer::seek(float seconds) {
    std::lock_guard lock(mu_);
    if (!sound_loaded_) {
        return false;
    }
    float length_sec = 0.0F;
    ma_uint64 length_frames = 0;
    if (ma_sound_get_length_in_seconds(&impl_->sound, &length_sec) != MA_SUCCESS ||
        ma_sound_get_length_in_pcm_frames(&impl_->sound, &length_frames) != MA_SUCCESS ||
        length_sec <= 0.0F || length_frames == 0ULL) {
        return false;
    }
    const float clamped = std::clamp(seconds, 0.0F, length_sec);
    const double ratio = static_cast<double>(clamped) / static_cast<double>(length_sec);
    const auto target_frame = static_cast<ma_uint64>(ratio * static_cast<double>(length_frames));
    return ma_sound_seek_to_pcm_frame(&impl_->sound, target_frame) == MA_SUCCESS;
}

void AudioPlayer::set_volume(float volume) {
    const float clamped = std::clamp(volume, 0.0F, 1.0F);
    std::lock_guard lock(mu_);
    volume_ = clamped;
    if (sound_loaded_) {
        ma_sound_set_volume(&impl_->sound, volume_);
    }
}

PlaybackStatus AudioPlayer::status() const {
    std::lock_guard lock(mu_);
    PlaybackStatus st{};
    st.loaded = sound_loaded_;
    st.volume = volume_;
    st.current_file_name = current_file_name_;
    st.current_path = current_path_;

    if (sound_loaded_) {
        const ma_bool32 is_playing = ma_sound_is_playing(&impl_->sound);
        st.playing = (is_playing == MA_TRUE);
        st.paused = (!st.playing && paused_);
        (void)ma_sound_get_cursor_in_seconds(&impl_->sound, &st.cursor_seconds);
        (void)ma_sound_get_length_in_seconds(&impl_->sound, &st.length_seconds);
    }
    return st;
}

bool AudioPlayer::verify_wav_loadable(
    const std::filesystem::path& wav_path,
    WavAudioInfo& out_info,
    std::string& out_error) {
    out_info = WavAudioInfo{};
    std::error_code ec;
    if (!std::filesystem::exists(wav_path, ec) || !std::filesystem::is_regular_file(wav_path, ec)) {
        out_error = "WAV file missing: " + wav_path.string();
        return false;
    }

    ma_decoder decoder{};
    ma_decoder_config dec_cfg = ma_decoder_config_init(ma_format_s16, 0, 0);
    const std::wstring wpath = wav_path.wstring();
    ma_result res = ma_decoder_init_file_w(wpath.c_str(), &dec_cfg, &decoder);
    if (res != MA_SUCCESS) {
        out_error = "ma_decoder_init_file_w failed (code " + std::to_string(static_cast<int>(res)) + ")";
        return false;
    }

    out_info.sample_rate = decoder.outputSampleRate;
    out_info.channels = decoder.outputChannels;
    ma_uint64 total_frames = 0;
    if (ma_decoder_get_length_in_pcm_frames(&decoder, &total_frames) == MA_SUCCESS) {
        out_info.total_frames = static_cast<std::uint64_t>(total_frames);
    }

    if (out_info.channels > 0U) {
        std::vector<std::int16_t> pcm_buf(static_cast<std::size_t>(1024U) * out_info.channels);
        ma_uint64 frames_read = 0;
        const ma_result read_res = ma_decoder_read_pcm_frames(&decoder, pcm_buf.data(), 1024U, &frames_read);
        if (read_res != MA_SUCCESS || frames_read == 0U) {
            ma_decoder_uninit(&decoder);
            out_error = "ma_decoder_read_pcm_frames failed or read 0 frames";
            return false;
        }
    }

    ma_decoder_uninit(&decoder);

    ma_engine engine{};
    ma_engine_config eng_cfg = ma_engine_config_init();
    eng_cfg.noDevice = MA_TRUE;
    eng_cfg.channels = out_info.channels > 0U ? out_info.channels : 2U;
    eng_cfg.sampleRate = out_info.sample_rate > 0U ? out_info.sample_rate : 44100U;

    res = ma_engine_init(&eng_cfg, &engine);
    if (res != MA_SUCCESS) {
        out_error = "ma_engine_init(noDevice) failed";
        return false;
    }

    ma_sound sound{};
    res = ma_sound_init_from_file_w(&engine, wpath.c_str(), MA_SOUND_FLAG_DECODE, nullptr, nullptr, &sound);
    if (res != MA_SUCCESS) {
        ma_engine_uninit(&engine);
        out_error = "ma_sound_init_from_file_w failed in verify";
        return false;
    }

    ma_sound_uninit(&sound);
    ma_engine_uninit(&engine);
    return out_info.sample_rate > 0U && out_info.channels > 0U && out_info.total_frames > 0U;
}

} // namespace desktop
