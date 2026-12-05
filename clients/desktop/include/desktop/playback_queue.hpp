#pragma once

#include "desktop/models.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <random>
#include <utility>
#include <vector>

namespace desktop {

enum class RepeatMode {
    Off = 0,
    All = 1,
    One = 2,
};

class PlaybackQueue {
public:
    PlaybackQueue();

    void set_rng_seed(std::uint64_t seed);

    void set_queue(std::vector<LibraryTrack> tracks, std::size_t start_index = 0);
    void clear();

    bool empty() const noexcept;
    std::size_t size() const noexcept;

    std::optional<std::size_t> current_order_pos() const noexcept;
    const LibraryTrack* current_track() const noexcept;

    bool jump_to_order_pos(std::size_t pos);
    bool jump_to_path(const std::filesystem::path& path);
    void append_track(const LibraryTrack& track);
    bool remove_at_order_pos(std::size_t pos);

    void set_shuffle(bool enabled);
    bool shuffle() const noexcept { return shuffle_; }

    void set_repeat_mode(RepeatMode mode) noexcept { repeat_mode_ = mode; }
    RepeatMode repeat_mode() const noexcept { return repeat_mode_; }
    RepeatMode cycle_repeat_mode() noexcept;

    const LibraryTrack* next(bool user_initiated = true);
    const LibraryTrack* previous();

    std::vector<std::pair<std::size_t, LibraryTrack>> ordered_tracks() const;

private:
    void rebuild_play_order(std::size_t pinned_canonical_idx);

    std::vector<LibraryTrack> tracks_;
    std::vector<std::size_t> play_order_;
    std::size_t order_pos_{0};
    bool has_current_{false};
    bool shuffle_{false};
    RepeatMode repeat_mode_{RepeatMode::Off};
    std::mt19937_64 rng_;
};

} // namespace desktop
