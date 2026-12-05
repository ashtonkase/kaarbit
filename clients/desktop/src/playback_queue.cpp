#include "desktop/playback_queue.hpp"

#include <algorithm>
#include <numeric>

namespace desktop {

PlaybackQueue::PlaybackQueue()
    : rng_(std::random_device{}()) {}

void PlaybackQueue::set_rng_seed(std::uint64_t seed) {
    rng_.seed(seed);
}

void PlaybackQueue::set_queue(std::vector<LibraryTrack> tracks, std::size_t start_index) {
    tracks_ = std::move(tracks);
    play_order_.clear();
    if (tracks_.empty()) {
        order_pos_ = 0;
        has_current_ = false;
        return;
    }
    const std::size_t clamped_start = std::min(start_index, tracks_.size() - 1U);
    has_current_ = true;
    rebuild_play_order(clamped_start);
}

void PlaybackQueue::clear() {
    tracks_.clear();
    play_order_.clear();
    order_pos_ = 0;
    has_current_ = false;
}

bool PlaybackQueue::empty() const noexcept {
    return tracks_.empty();
}

std::size_t PlaybackQueue::size() const noexcept {
    return tracks_.size();
}

std::optional<std::size_t> PlaybackQueue::current_order_pos() const noexcept {
    if (!has_current_ || play_order_.empty() || order_pos_ >= play_order_.size()) {
        return std::nullopt;
    }
    return order_pos_;
}

const LibraryTrack* PlaybackQueue::current_track() const noexcept {
    if (!has_current_ || play_order_.empty() || order_pos_ >= play_order_.size()) {
        return nullptr;
    }
    const std::size_t idx = play_order_[order_pos_];
    if (idx >= tracks_.size()) {
        return nullptr;
    }
    return &tracks_[idx];
}

bool PlaybackQueue::jump_to_order_pos(std::size_t pos) {
    if (pos >= play_order_.size()) {
        return false;
    }
    order_pos_ = pos;
    has_current_ = true;
    return true;
}

bool PlaybackQueue::jump_to_path(const std::filesystem::path& path) {
    for (std::size_t i = 0; i < play_order_.size(); ++i) {
        if (tracks_[play_order_[i]].full_path == path) {
            order_pos_ = i;
            has_current_ = true;
            return true;
        }
    }
    return false;
}

void PlaybackQueue::append_track(const LibraryTrack& track) {
    const std::size_t new_idx = tracks_.size();
    tracks_.push_back(track);
    play_order_.push_back(new_idx);
    if (!has_current_) {
        order_pos_ = 0;
        has_current_ = true;
    }
}

bool PlaybackQueue::remove_at_order_pos(std::size_t pos) {
    if (pos >= play_order_.size()) {
        return false;
    }
    if (has_current_ && pos == order_pos_) {
        return false;
    }
    const std::size_t removed_canonical = play_order_[pos];
    play_order_.erase(play_order_.begin() + static_cast<std::ptrdiff_t>(pos));
    tracks_.erase(tracks_.begin() + static_cast<std::ptrdiff_t>(removed_canonical));
    for (std::size_t& idx : play_order_) {
        if (idx > removed_canonical) {
            --idx;
        }
    }
    if (tracks_.empty()) {
        order_pos_ = 0;
        has_current_ = false;
    } else if (has_current_ && pos < order_pos_) {
        --order_pos_;
    }
    return true;
}

void PlaybackQueue::set_shuffle(bool enabled) {
    if (shuffle_ == enabled) {
        return;
    }
    shuffle_ = enabled;
    if (tracks_.empty()) {
        return;
    }
    const std::size_t pinned = (has_current_ && order_pos_ < play_order_.size())
        ? play_order_[order_pos_]
        : 0U;
    rebuild_play_order(pinned);
}

RepeatMode PlaybackQueue::cycle_repeat_mode() noexcept {
    switch (repeat_mode_) {
        case RepeatMode::Off:
            repeat_mode_ = RepeatMode::All;
            break;
        case RepeatMode::All:
            repeat_mode_ = RepeatMode::One;
            break;
        case RepeatMode::One:
            repeat_mode_ = RepeatMode::Off;
            break;
    }
    return repeat_mode_;
}

const LibraryTrack* PlaybackQueue::next(bool user_initiated) {
    if (tracks_.empty() || play_order_.empty()) {
        return nullptr;
    }
    if (!has_current_) {
        order_pos_ = 0;
        has_current_ = true;
        return current_track();
    }
    if (!user_initiated && repeat_mode_ == RepeatMode::One) {
        return current_track();
    }
    if (order_pos_ + 1U < play_order_.size()) {
        ++order_pos_;
        return current_track();
    }
    if (repeat_mode_ == RepeatMode::All) {
        if (shuffle_ && play_order_.size() > 1U) {
            const std::size_t last_canonical = play_order_[order_pos_];
            std::iota(play_order_.begin(), play_order_.end(), 0U);
            std::shuffle(play_order_.begin(), play_order_.end(), rng_);
            if (play_order_[0] == last_canonical) {
                std::swap(play_order_[0], play_order_[1]);
            }
        }
        order_pos_ = 0;
        return current_track();
    }
    return nullptr;
}

const LibraryTrack* PlaybackQueue::previous() {
    if (tracks_.empty() || play_order_.empty()) {
        return nullptr;
    }
    if (!has_current_) {
        order_pos_ = 0;
        has_current_ = true;
        return current_track();
    }
    if (order_pos_ > 0U) {
        --order_pos_;
        return current_track();
    }
    if (repeat_mode_ == RepeatMode::All) {
        order_pos_ = play_order_.size() - 1U;
        return current_track();
    }
    return nullptr;
}

std::vector<std::pair<std::size_t, LibraryTrack>> PlaybackQueue::ordered_tracks() const {
    std::vector<std::pair<std::size_t, LibraryTrack>> out;
    out.reserve(play_order_.size());
    for (std::size_t pos = 0; pos < play_order_.size(); ++pos) {
        const std::size_t idx = play_order_[pos];
        if (idx < tracks_.size()) {
            out.emplace_back(pos, tracks_[idx]);
        }
    }
    return out;
}

void PlaybackQueue::rebuild_play_order(std::size_t pinned_canonical_idx) {
    const std::size_t n = tracks_.size();
    play_order_.resize(n);
    std::iota(play_order_.begin(), play_order_.end(), 0U);
    if (n == 0U) {
        order_pos_ = 0;
        return;
    }
    const std::size_t safe_pinned = std::min(pinned_canonical_idx, n - 1U);
    if (!shuffle_) {
        order_pos_ = safe_pinned;
        return;
    }
    std::swap(play_order_[0], play_order_[safe_pinned]);
    if (n > 2U) {
        std::shuffle(play_order_.begin() + 1, play_order_.end(), rng_);
    }
    order_pos_ = 0;
}

} // namespace desktop
