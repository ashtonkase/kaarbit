#include "desktop/equalizer.hpp"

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

namespace desktop {

namespace {

constexpr double kShelfSlope = 0.7071067811865476;
constexpr double kPeakQ = 1.0;

} // namespace

EqualizerSettings eq_preset_settings(EqPreset preset) {
    switch (preset) {
        case EqPreset::Flat:
            return EqualizerSettings{
                .enabled = true,
                .preset_name = "Flat",
                .band_gains_db = {0.0F, 0.0F, 0.0F, 0.0F, 0.0F},
            };
        case EqPreset::BassBoost:
            return EqualizerSettings{
                .enabled = true,
                .preset_name = "Bass Boost",
                .band_gains_db = {6.5F, 3.5F, 0.0F, 0.5F, 1.0F},
            };
        case EqPreset::Vocal:
            return EqualizerSettings{
                .enabled = true,
                .preset_name = "Vocal",
                .band_gains_db = {-2.0F, 1.0F, 4.0F, 3.5F, 1.0F},
            };
        case EqPreset::Electronic:
            return EqualizerSettings{
                .enabled = true,
                .preset_name = "Electronic",
                .band_gains_db = {5.5F, 2.0F, -1.5F, 3.0F, 4.5F},
            };
        case EqPreset::Cinematic:
            return EqualizerSettings{
                .enabled = true,
                .preset_name = "Cinematic",
                .band_gains_db = {4.5F, 1.5F, -1.0F, 2.0F, 3.5F},
            };
        case EqPreset::Custom:
            return EqualizerSettings{
                .enabled = true,
                .preset_name = "Custom",
                .band_gains_db = {0.0F, 0.0F, 0.0F, 0.0F, 0.0F},
            };
    }
    return EqualizerSettings{};
}

EqualizerSettings clamp_eq_settings(EqualizerSettings s) {
    for (float& g : s.band_gains_db) {
        if (!std::isfinite(g)) {
            g = 0.0F;
        } else {
            g = std::clamp(g, kEqMinGainDb, kEqMaxGainDb);
        }
    }
    if (s.preset_name.empty()) {
        s.preset_name = "Custom";
    }
    return s;
}

struct FiveBandEqualizer::Impl {
    ma_uint32 channels{2};
    ma_uint32 sample_rate{48000};
    ma_loshelf2 low_shelf{};
    ma_peak2 peak_230{};
    ma_peak2 peak_910{};
    ma_peak2 peak_3600{};
    ma_hishelf2 high_shelf{};
    bool low_init{false};
    bool peak1_init{false};
    bool peak2_init{false};
    bool peak3_init{false};
    bool high_init{false};

    void uninit_all() {
        if (high_init) {
            ma_hishelf2_uninit(&high_shelf, nullptr);
            high_init = false;
        }
        if (peak3_init) {
            ma_peak2_uninit(&peak_3600, nullptr);
            peak3_init = false;
        }
        if (peak2_init) {
            ma_peak2_uninit(&peak_910, nullptr);
            peak2_init = false;
        }
        if (peak1_init) {
            ma_peak2_uninit(&peak_230, nullptr);
            peak1_init = false;
        }
        if (low_init) {
            ma_loshelf2_uninit(&low_shelf, nullptr);
            low_init = false;
        }
    }
};

FiveBandEqualizer::FiveBandEqualizer()
    : impl_(std::make_unique<Impl>()) {
    for (auto& g : target_gains_db_) {
        g.store(0.0F, std::memory_order_relaxed);
    }
}

FiveBandEqualizer::~FiveBandEqualizer() {
    uninit();
}

bool FiveBandEqualizer::init(
    std::uint32_t channels,
    std::uint32_t sample_rate,
    const EqualizerSettings& initial) {
    uninit();
    if (channels == 0U || sample_rate == 0U) {
        return false;
    }

    const EqualizerSettings clamped = clamp_eq_settings(initial);
    impl_->channels = channels;
    impl_->sample_rate = sample_rate;

    const auto cfg0 = ma_loshelf2_config_init(
        ma_format_f32, channels, sample_rate,
        static_cast<double>(clamped.band_gains_db[0]),
        kShelfSlope, kEqBandFrequenciesHz[0]);
    if (ma_loshelf2_init(&cfg0, nullptr, &impl_->low_shelf) != MA_SUCCESS) {
        impl_->uninit_all();
        return false;
    }
    impl_->low_init = true;

    const auto cfg1 = ma_peak2_config_init(
        ma_format_f32, channels, sample_rate,
        static_cast<double>(clamped.band_gains_db[1]),
        kPeakQ, kEqBandFrequenciesHz[1]);
    if (ma_peak2_init(&cfg1, nullptr, &impl_->peak_230) != MA_SUCCESS) {
        impl_->uninit_all();
        return false;
    }
    impl_->peak1_init = true;

    const auto cfg2 = ma_peak2_config_init(
        ma_format_f32, channels, sample_rate,
        static_cast<double>(clamped.band_gains_db[2]),
        kPeakQ, kEqBandFrequenciesHz[2]);
    if (ma_peak2_init(&cfg2, nullptr, &impl_->peak_910) != MA_SUCCESS) {
        impl_->uninit_all();
        return false;
    }
    impl_->peak2_init = true;

    const auto cfg3 = ma_peak2_config_init(
        ma_format_f32, channels, sample_rate,
        static_cast<double>(clamped.band_gains_db[3]),
        kPeakQ, kEqBandFrequenciesHz[3]);
    if (ma_peak2_init(&cfg3, nullptr, &impl_->peak_3600) != MA_SUCCESS) {
        impl_->uninit_all();
        return false;
    }
    impl_->peak3_init = true;

    const auto cfg4 = ma_hishelf2_config_init(
        ma_format_f32, channels, sample_rate,
        static_cast<double>(clamped.band_gains_db[4]),
        kShelfSlope, kEqBandFrequenciesHz[4]);
    if (ma_hishelf2_init(&cfg4, nullptr, &impl_->high_shelf) != MA_SUCCESS) {
        impl_->uninit_all();
        return false;
    }
    impl_->high_init = true;

    apply_settings(clamped);
    applied_version_ = param_version_.load(std::memory_order_acquire);
    initialized_.store(true, std::memory_order_release);
    return true;
}

void FiveBandEqualizer::uninit() {
    initialized_.store(false, std::memory_order_release);
    if (impl_) {
        impl_->uninit_all();
    }
}

bool FiveBandEqualizer::is_initialized() const noexcept {
    return initialized_.load(std::memory_order_acquire);
}

void FiveBandEqualizer::apply_settings(const EqualizerSettings& settings) {
    const EqualizerSettings clamped = clamp_eq_settings(settings);
    enabled_.store(clamped.enabled, std::memory_order_release);
    for (std::size_t i = 0; i < kEqBandCount; ++i) {
        target_gains_db_[i].store(clamped.band_gains_db[i], std::memory_order_release);
    }
    {
        std::lock_guard lock(ui_mu_);
        preset_name_ = clamped.preset_name;
    }
    param_version_.fetch_add(1ULL, std::memory_order_release);
}

EqualizerSettings FiveBandEqualizer::settings() const {
    EqualizerSettings out{};
    out.enabled = enabled_.load(std::memory_order_acquire);
    for (std::size_t i = 0; i < kEqBandCount; ++i) {
        out.band_gains_db[i] = target_gains_db_[i].load(std::memory_order_acquire);
    }
    std::lock_guard lock(ui_mu_);
    out.preset_name = preset_name_;
    return out;
}

void FiveBandEqualizer::process_pcm_f32(
    float* out_frames,
    const float* in_frames,
    std::uint64_t frame_count) {
    if (!initialized_.load(std::memory_order_acquire) ||
        frame_count == 0ULL ||
        out_frames == nullptr ||
        in_frames == nullptr) {
        return;
    }

    const std::size_t total_samples =
        static_cast<std::size_t>(frame_count) * static_cast<std::size_t>(impl_->channels);

    if (!enabled_.load(std::memory_order_acquire)) {
        if (out_frames != in_frames) {
            std::memcpy(out_frames, in_frames, total_samples * sizeof(float));
        }
        return;
    }

    const std::uint64_t latest_ver = param_version_.load(std::memory_order_acquire);
    if (latest_ver != applied_version_) {
        const double g0 = static_cast<double>(target_gains_db_[0].load(std::memory_order_acquire));
        const double g1 = static_cast<double>(target_gains_db_[1].load(std::memory_order_acquire));
        const double g2 = static_cast<double>(target_gains_db_[2].load(std::memory_order_acquire));
        const double g3 = static_cast<double>(target_gains_db_[3].load(std::memory_order_acquire));
        const double g4 = static_cast<double>(target_gains_db_[4].load(std::memory_order_acquire));

        const auto cfg0 = ma_loshelf2_config_init(
            ma_format_f32, impl_->channels, impl_->sample_rate, g0, kShelfSlope, kEqBandFrequenciesHz[0]);
        const auto cfg1 = ma_peak2_config_init(
            ma_format_f32, impl_->channels, impl_->sample_rate, g1, kPeakQ, kEqBandFrequenciesHz[1]);
        const auto cfg2 = ma_peak2_config_init(
            ma_format_f32, impl_->channels, impl_->sample_rate, g2, kPeakQ, kEqBandFrequenciesHz[2]);
        const auto cfg3 = ma_peak2_config_init(
            ma_format_f32, impl_->channels, impl_->sample_rate, g3, kPeakQ, kEqBandFrequenciesHz[3]);
        const auto cfg4 = ma_hishelf2_config_init(
            ma_format_f32, impl_->channels, impl_->sample_rate, g4, kShelfSlope, kEqBandFrequenciesHz[4]);

        (void)ma_loshelf2_reinit(&cfg0, &impl_->low_shelf);
        (void)ma_peak2_reinit(&cfg1, &impl_->peak_230);
        (void)ma_peak2_reinit(&cfg2, &impl_->peak_910);
        (void)ma_peak2_reinit(&cfg3, &impl_->peak_3600);
        (void)ma_hishelf2_reinit(&cfg4, &impl_->high_shelf);

        applied_version_ = latest_ver;
    }

    (void)ma_loshelf2_process_pcm_frames(&impl_->low_shelf, out_frames, in_frames, frame_count);
    (void)ma_peak2_process_pcm_frames(&impl_->peak_230, out_frames, out_frames, frame_count);
    (void)ma_peak2_process_pcm_frames(&impl_->peak_910, out_frames, out_frames, frame_count);
    (void)ma_peak2_process_pcm_frames(&impl_->peak_3600, out_frames, out_frames, frame_count);
    (void)ma_hishelf2_process_pcm_frames(&impl_->high_shelf, out_frames, out_frames, frame_count);

    constexpr float kSoftKneeThreshold = 0.90F;
    constexpr float kSoftKneeHeadroom = 0.10F;
    for (std::size_t i = 0; i < total_samples; ++i) {
        float s = out_frames[i];
        if (!std::isfinite(s)) {
            out_frames[i] = 0.0F;
            continue;
        }
        const float abs_s = std::abs(s);
        if (abs_s > kSoftKneeThreshold) {
            const float shaped =
                kSoftKneeThreshold + kSoftKneeHeadroom * std::tanh((abs_s - kSoftKneeThreshold) / kSoftKneeHeadroom);
            s = std::clamp(std::copysign(shaped, s), -1.0F, 1.0F);
            out_frames[i] = s;
        }
    }
}

} // namespace desktop
