#include "desktop/audio_player.hpp"

#if defined(_MSC_VER)
#pragma warning(push, 0)
#endif
#include <miniaudio.h>
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace desktop {

namespace {

struct EqGraphNode {
    ma_node_base base{};
    FiveBandEqualizer* eq{nullptr};
};

void eq_node_process_pcm_frames(
    ma_node* p_node,
    const float** pp_frames_in,
    ma_uint32* p_frame_count_in,
    float** pp_frames_out,
    ma_uint32* p_frame_count_out) {
    auto* node = reinterpret_cast<EqGraphNode*>(p_node);
    const ma_uint32 frames = (p_frame_count_out != nullptr) ? *p_frame_count_out : 0U;
    if (frames == 0U || pp_frames_out == nullptr || pp_frames_out[0] == nullptr) {
        return;
    }

    const ma_uint32 channels = ma_node_get_output_channels(p_node, 0U);
    if (pp_frames_in == nullptr || pp_frames_in[0] == nullptr || p_frame_count_in == nullptr) {
        std::memset(
            pp_frames_out[0],
            0,
            static_cast<std::size_t>(frames) * static_cast<std::size_t>(channels) * sizeof(float));
        return;
    }

    const ma_uint32 in_frames = std::min(frames, *p_frame_count_in);
    if (node != nullptr && node->eq != nullptr && node->eq->is_initialized()) {
        node->eq->process_pcm_f32(pp_frames_out[0], pp_frames_in[0], in_frames);
    } else {
        std::memcpy(
            pp_frames_out[0],
            pp_frames_in[0],
            static_cast<std::size_t>(in_frames) * static_cast<std::size_t>(channels) * sizeof(float));
    }

    if (in_frames < frames) {
        std::memset(
            pp_frames_out[0] + static_cast<std::size_t>(in_frames) * static_cast<std::size_t>(channels),
            0,
            static_cast<std::size_t>(frames - in_frames) * static_cast<std::size_t>(channels) * sizeof(float));
    }
    *p_frame_count_in = in_frames;
    *p_frame_count_out = frames;
}

constexpr ma_node_vtable kEqNodeVtable = {
    eq_node_process_pcm_frames,
    nullptr,
    1U,
    1U,
    0U,
};

} // namespace

struct AudioPlayer::Impl {
    ma_engine engine{};
    ma_sound sound{};
    FiveBandEqualizer eq;
    EqGraphNode eq_node{};
    bool eq_node_initialized{false};
    ma_uint64 uncapped_length_frames{0};
    float uncapped_length_seconds{0.0F};
    bool headless_mode{false};
};

AudioPlayer::AudioPlayer()
    : impl_(std::make_unique<Impl>()) {}

AudioPlayer::~AudioPlayer() {
    std::lock_guard lock(mu_);
    unload_sound_locked();
    if (engine_initialized_) {
        (void)ma_engine_stop(&impl_->engine);
        if (impl_->eq_node_initialized) {
            (void)ma_node_detach_all_output_buses(&impl_->eq_node);
            ma_node_uninit(&impl_->eq_node, nullptr);
            impl_->eq_node_initialized = false;
        }
        impl_->eq.uninit();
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
    impl_->headless_mode = false;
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
        impl_->headless_mode = true;
    }

    const ma_uint32 eng_channels = ma_engine_get_channels(&impl_->engine);
    const ma_uint32 eng_rate = ma_engine_get_sample_rate(&impl_->engine);
    if (eng_channels > 0U && eng_rate > 0U &&
        impl_->eq.init(eng_channels, eng_rate, eq_settings_)) {
        ma_node_graph* graph = ma_engine_get_node_graph(&impl_->engine);
        ma_node* endpoint = ma_engine_get_endpoint(&impl_->engine);
        if (graph != nullptr && endpoint != nullptr) {
            const ma_uint32 in_ch[1] = {eng_channels};
            const ma_uint32 out_ch[1] = {eng_channels};
            ma_node_config node_cfg = ma_node_config_init();
            node_cfg.vtable = &kEqNodeVtable;
            node_cfg.pInputChannels = in_ch;
            node_cfg.pOutputChannels = out_ch;
            impl_->eq_node.eq = &impl_->eq;
            if (ma_node_init(graph, &node_cfg, nullptr, &impl_->eq_node) == MA_SUCCESS) {
                if (ma_node_attach_output_bus(&impl_->eq_node, 0U, endpoint, 0U) == MA_SUCCESS) {
                    impl_->eq_node_initialized = true;
                } else {
                    ma_node_uninit(&impl_->eq_node, nullptr);
                }
            }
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
    impl_->uncapped_length_frames = 0;
    impl_->uncapped_length_seconds = 0.0F;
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
    const ma_uint32 sound_flags = MA_SOUND_FLAG_DECODE |
        (impl_->eq_node_initialized ? MA_SOUND_FLAG_NO_DEFAULT_ATTACHMENT : 0U);
    const ma_result res = ma_sound_init_from_file_w(
        &impl_->engine,
        wpath.c_str(),
        sound_flags,
        nullptr,
        nullptr,
        &impl_->sound);
    if (res != MA_SUCCESS) {
        out_error = "ma_sound_init_from_file_w failed (code " + std::to_string(static_cast<int>(res)) + ")";
        return false;
    }

    if (impl_->eq_node_initialized) {
        (void)ma_node_attach_output_bus(&impl_->sound, 0U, &impl_->eq_node, 0U);
    }

    ma_sound_set_volume(&impl_->sound, muted_ ? 0.0F : volume_);
    impl_->uncapped_length_frames = 0;
    impl_->uncapped_length_seconds = 0.0F;
    (void)ma_sound_get_length_in_pcm_frames(&impl_->sound, &impl_->uncapped_length_frames);
    (void)ma_sound_get_length_in_seconds(&impl_->sound, &impl_->uncapped_length_seconds);
    sound_loaded_ = true;
    paused_ = false;
    preview_cap_seconds_ = 0.0F;
    current_path_ = wav_path;
    current_file_name_ = wav_path.filename().string();
    return true;
}

bool AudioPlayer::play() {
    std::lock_guard lock(mu_);
    if (!sound_loaded_) {
        return false;
    }
    float cur_sec = 0.0F;
    (void)ma_sound_get_cursor_in_seconds(&impl_->sound, &cur_sec);
    if (ma_sound_at_end(&impl_->sound) == MA_TRUE ||
        (preview_cap_seconds_ > 0.0F && cur_sec >= preview_cap_seconds_ - 0.01F)) {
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
    float length_sec = impl_->uncapped_length_seconds;
    ma_uint64 length_frames = impl_->uncapped_length_frames;
    if (length_sec <= 0.0F) {
        (void)ma_sound_get_length_in_seconds(&impl_->sound, &length_sec);
    }
    if (length_frames == 0ULL) {
        (void)ma_sound_get_length_in_pcm_frames(&impl_->sound, &length_frames);
    }
    if (length_sec <= 0.0F || length_frames == 0ULL) {
        return false;
    }
    float max_sec = length_sec;
    if (preview_cap_seconds_ > 0.0F) {
        max_sec = std::min(max_sec, preview_cap_seconds_);
    }
    const float clamped = std::clamp(seconds, 0.0F, max_sec);
    const double ratio = static_cast<double>(clamped) / static_cast<double>(length_sec);
    const auto target_frame = static_cast<ma_uint64>(ratio * static_cast<double>(length_frames));
    return ma_sound_seek_to_pcm_frame(&impl_->sound, target_frame) == MA_SUCCESS;
}

void AudioPlayer::set_volume(float volume) {
    const float clamped = std::clamp(volume, 0.0F, 1.0F);
    std::lock_guard lock(mu_);
    volume_ = clamped;
    if (sound_loaded_) {
        ma_sound_set_volume(&impl_->sound, muted_ ? 0.0F : volume_);
    }
}

void AudioPlayer::set_muted(bool muted) {
    std::lock_guard lock(mu_);
    muted_ = muted;
    if (sound_loaded_) {
        ma_sound_set_volume(&impl_->sound, muted_ ? 0.0F : volume_);
    }
}

bool AudioPlayer::is_muted() const {
    std::lock_guard lock(mu_);
    return muted_;
}

void AudioPlayer::set_equalizer_settings(const EqualizerSettings& settings) {
    const EqualizerSettings clamped = clamp_eq_settings(settings);
    std::lock_guard lock(mu_);
    eq_settings_ = clamped;
    impl_->eq.apply_settings(clamped);
}

EqualizerSettings AudioPlayer::equalizer_settings() const {
    std::lock_guard lock(mu_);
    return eq_settings_;
}

void AudioPlayer::set_preview_cap_seconds(float cap_seconds) {
    std::lock_guard lock(mu_);
    preview_cap_seconds_ = (cap_seconds > 0.0F) ? cap_seconds : 0.0F;
    if (sound_loaded_) {
        ma_data_source* ds = ma_sound_get_data_source(&impl_->sound);
        if (ds != nullptr) {
            if (preview_cap_seconds_ > 0.0F) {
                ma_uint32 ds_rate = 0;
                (void)ma_data_source_get_data_format(ds, nullptr, nullptr, &ds_rate, nullptr, 0);
                if (ds_rate == 0U) {
                    ds_rate = ma_engine_get_sample_rate(&impl_->engine);
                }
                if (ds_rate > 0U) {
                    ma_uint64 cap_frames = static_cast<ma_uint64>(
                        std::max(1.0, std::floor(static_cast<double>(preview_cap_seconds_) *
                                                 static_cast<double>(ds_rate))));
                    if (impl_->uncapped_length_frames > 0ULL) {
                        cap_frames = std::min(cap_frames, impl_->uncapped_length_frames);
                    }
                    (void)ma_data_source_set_range_in_pcm_frames(ds, 0, cap_frames);
                }
            } else {
                (void)ma_data_source_set_range_in_pcm_frames(ds, 0, ~static_cast<ma_uint64>(0));
            }
        }
    }
}

float AudioPlayer::preview_cap_seconds() const {
    std::lock_guard lock(mu_);
    return preview_cap_seconds_;
}

bool AudioPlayer::is_headless() const {
    std::lock_guard lock(mu_);
    return impl_->headless_mode;
}

bool AudioPlayer::step_headless_frames(std::uint64_t frame_count) {
    std::lock_guard lock(mu_);
    if (!engine_initialized_ || !impl_->headless_mode || frame_count == 0ULL) {
        return false;
    }
    const ma_uint32 ch = ma_engine_get_channels(&impl_->engine);
    if (ch == 0U) {
        return false;
    }
    constexpr ma_uint64 kChunk = 1024ULL;
    std::vector<float> sink(static_cast<std::size_t>(kChunk) * static_cast<std::size_t>(ch));
    ma_uint64 remaining = frame_count;
    while (remaining > 0ULL) {
        const ma_uint64 n = std::min(kChunk, remaining);
        ma_uint64 frames_read = 0;
        if (ma_engine_read_pcm_frames(&impl_->engine, sink.data(), n, &frames_read) != MA_SUCCESS ||
            frames_read == 0ULL) {
            break;
        }
        remaining -= frames_read;
    }
    return true;
}

PlaybackStatus AudioPlayer::status() const {
    std::lock_guard lock(mu_);
    PlaybackStatus st{};
    st.loaded = sound_loaded_;
    st.muted = muted_;
    st.volume = volume_;
    st.current_file_name = current_file_name_;
    st.current_path = current_path_;

    if (sound_loaded_) {
        const ma_bool32 is_playing = ma_sound_is_playing(&impl_->sound);
        st.playing = (is_playing == MA_TRUE);
        st.paused = (!st.playing && paused_);
        st.at_end = (ma_sound_at_end(&impl_->sound) == MA_TRUE);
        (void)ma_sound_get_cursor_in_seconds(&impl_->sound, &st.cursor_seconds);
        (void)ma_sound_get_length_in_seconds(&impl_->sound, &st.length_seconds);
        if (impl_->uncapped_length_seconds > 0.0F && st.length_seconds <= 0.0F) {
            st.length_seconds = impl_->uncapped_length_seconds;
        }
        if (preview_cap_seconds_ > 0.0F) {
            st.length_seconds = std::min(st.length_seconds, preview_cap_seconds_);
            if (st.cursor_seconds >= preview_cap_seconds_ - 0.005F) {
                ma_sound_stop(&impl_->sound);
                st.playing = false;
                st.at_end = true;
                st.cursor_seconds = preview_cap_seconds_;
            }
        }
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
