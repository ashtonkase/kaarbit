#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>

namespace desktop {

constexpr std::size_t kEqBandCount = 5U;

inline constexpr std::array<double, kEqBandCount> kEqBandFrequenciesHz = {
    60.0,
    230.0,
    910.0,
    3600.0,
    14000.0,
};

inline constexpr std::array<const char*, kEqBandCount> kEqBandLabels = {
    "60Hz",
    "230Hz",
    "910Hz",
    "3.6kHz",
    "14kHz",
};

constexpr float kEqMinGainDb = -12.0F;
constexpr float kEqMaxGainDb = 12.0F;

enum class EqPreset {
    Flat = 0,
    BassBoost = 1,
    Vocal = 2,
    Electronic = 3,
    Cinematic = 4,
    Custom = 5,
};

struct EqualizerSettings {
    bool enabled{true};
    std::string preset_name{"Flat"};
    std::array<float, kEqBandCount> band_gains_db{0.0F, 0.0F, 0.0F, 0.0F, 0.0F};
};

EqualizerSettings eq_preset_settings(EqPreset preset);
EqualizerSettings clamp_eq_settings(EqualizerSettings s);

class FiveBandEqualizer {
public:
    FiveBandEqualizer();
    ~FiveBandEqualizer();

    FiveBandEqualizer(const FiveBandEqualizer&) = delete;
    FiveBandEqualizer& operator=(const FiveBandEqualizer&) = delete;

    bool init(std::uint32_t channels, std::uint32_t sample_rate, const EqualizerSettings& initial = {});
    void uninit();
    bool is_initialized() const noexcept;

    void apply_settings(const EqualizerSettings& settings);
    EqualizerSettings settings() const;

    void process_pcm_f32(float* out_frames, const float* in_frames, std::uint64_t frame_count);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    std::atomic<bool> initialized_{false};
    std::atomic<bool> enabled_{true};
    std::array<std::atomic<float>, kEqBandCount> target_gains_db_{};
    std::atomic<std::uint64_t> param_version_{0};
    std::uint64_t applied_version_{0};
    mutable std::mutex ui_mu_;
    std::string preset_name_{"Flat"};
};

} // namespace desktop
