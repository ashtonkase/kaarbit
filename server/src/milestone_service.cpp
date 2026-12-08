#include "server/milestone_service.hpp"

#include "server/resend_client.hpp"

#include <boost/asio/co_spawn.hpp>
#include <boost/asio/detached.hpp>
#include <glaze/json.hpp>

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace control_plane {

namespace asio = boost::asio;

namespace milestone_detail {

struct MilestoneMetaPayload {
    int rank{0};
    std::string title;
    std::string pack_id;
    std::string category;
    int tracks_charting{0};
    std::string amount_display;
};

} // namespace milestone_detail

namespace {

using milestone_detail::MilestoneMetaPayload;

std::int64_t parse_fx_scaled_1e4(std::string_view rate) noexcept {
    if (rate.empty()) {
        return 16000000LL;
    }
    std::int64_t whole = 0;
    std::int64_t frac = 0;
    int frac_digits = 0;
    bool in_frac = false;
    for (const char c : rate) {
        if (c == '.') {
            if (in_frac) return 16000000LL;
            in_frac = true;
            continue;
        }
        if (c < '0' || c > '9') {
            return 16000000LL;
        }
        if (!in_frac) {
            whole = whole * 10 + (c - '0');
        } else if (frac_digits < 4) {
            frac = frac * 10 + (c - '0');
            ++frac_digits;
        }
    }
    while (frac_digits < 4) {
        frac *= 10;
        ++frac_digits;
    }
    return whole * 10000LL + frac;
}

std::string pad_rank(int rank) {
    if (rank <= 0) return "TOP";
    return rank < 10 ? ("#0" + std::to_string(rank)) : ("#" + std::to_string(rank));
}

} // namespace

MilestoneDisplayCopy milestone_display_copy(
    const std::string& milestone_key,
    const std::string& metadata_json) {
    MilestoneMetaPayload meta{};
    if (!metadata_json.empty()) {
        (void)glz::read<glz::opts{.error_on_unknown_keys = false}>(meta, metadata_json);
    }

    if (milestone_key == "RANK_ONE") {
        return MilestoneDisplayCopy{
            .headline = "YOU HIT #01 ON SPOTLIGHT",
            .subtitle = meta.title.empty()
                ? "Your release reached #01 Overall with Free KAARBIT Hosting active."
                : ("\"" + meta.title + "\" reached #01 Overall with Free KAARBIT Hosting active."),
        };
    }
    if (milestone_key == "SPOTLIGHT_DEBUT") {
        const std::string r = pad_rank(meta.rank);
        return MilestoneDisplayCopy{
            .headline = "YOU HIT " + r + " ON SPOTLIGHT",
            .subtitle = meta.title.empty()
                ? "Your release entered the live Spotlight Charts and unlocked Free KAARBIT Hosting."
                : ("\"" + meta.title + "\" entered Spotlight at " + r + " and unlocked Free KAARBIT Hosting."),
        };
    }
    if (milestone_key == "ALBUM_TAKEOVER") {
        const int cnt = meta.tracks_charting > 0 ? meta.tracks_charting : 3;
        return MilestoneDisplayCopy{
            .headline = std::to_string(cnt) + " TRACKS CHARTING NOW",
            .subtitle = "Multiple tracks from your album are dominating the Spotlight Charts simultaneously.",
        };
    }
    if (milestone_key == "FIRST_PAYOUT") {
        return MilestoneDisplayCopy{
            .headline = "FIRST PAYOUT SETTLED",
            .subtitle = meta.amount_display.empty()
                ? "Your first autonomous bank payout has settled."
                : ("Your first autonomous payout (" + meta.amount_display + ") has settled."),
        };
    }
    if (milestone_key == "FIRST_SALE") {
        return MilestoneDisplayCopy{
            .headline = "FIRST VERIFIED SALE",
            .subtitle = "Your first direct-from-creator purchase is confirmed on the ledger.",
        };
    }
    if (milestone_key == "WISHLIST_100" || milestone_key == "WISHLIST_500" || milestone_key == "WISHLIST_1000") {
        const std::string num = milestone_key.substr(9);
        return MilestoneDisplayCopy{
            .headline = num + "+ WISHLIST SURGE",
            .subtitle = "Listeners have wishlisted your catalog " + num + "+ times.",
        };
    }
    if (milestone_key == "REVENUE_TIER_1") {
        return MilestoneDisplayCopy{
            .headline = "\xE2\x82\xA6" "100,000 CREATOR MILESTONE",
            .subtitle = "You crossed \xE2\x82\xA6" "100,000 in verified creator earnings on KAARBIT.",
        };
    }
    if (milestone_key == "REVENUE_TIER_2") {
        return MilestoneDisplayCopy{
            .headline = "\xE2\x82\xA6" "1,000,000 CREATOR MILESTONE",
            .subtitle = "You crossed \xE2\x82\xA6" "1,000,000 in verified creator earnings on KAARBIT.",
        };
    }
    return MilestoneDisplayCopy{
        .headline = "MILESTONE UNLOCKED: " + milestone_key,
        .subtitle = "You unlocked a new creator milestone on KAARBIT.",
    };
}

MilestoneService::MilestoneService(
    asio::any_io_executor executor,
    const ServerConfig& config,
    LedgerDb& ledger_db,
    std::shared_ptr<PresenceService> presence)
    : executor_(std::move(executor)),
      config_(config),
      ledger_db_(ledger_db),
      presence_(std::move(presence)) {}

asio::awaitable<void> MilestoneService::unlock_and_notify(
    const std::string& creator_id,
    const std::string& milestone_key,
    const std::string& metadata_json,
    std::vector<MilestoneRecord>& out_unlocked) {
    const auto res = co_await ledger_db_.try_unlock_milestone(
        creator_id, milestone_key, metadata_json);
    if (res.status != LedgerStatus::Ok || !res.newly_unlocked) {
        co_return;
    }

    const MilestoneRecord rec = res.milestone;
    out_unlocked.push_back(rec);

    const MilestoneDisplayCopy copy =
        milestone_display_copy(rec.milestone_key, rec.metadata_json);
    if (presence_) {
        (void)presence_->notify_milestone_unlocked(
            rec.creator_id,
            rec.id,
            rec.milestone_key,
            copy.headline,
            copy.subtitle,
            rec.metadata_json,
            rec.unlocked_at_utc);
    }

    asio::co_spawn(
        executor_,
        [this, rec]() -> asio::awaitable<void> {
            const auto user_res = co_await ledger_db_.get_user(rec.creator_id);
            const std::string email =
                (user_res.status == LedgerStatus::Ok) ? user_res.user.email : std::string{};
            const std::string name =
                (user_res.status == LedgerStatus::Ok) ? user_res.user.display_name : std::string("Creator");
            const auto send_res = co_await send_milestone_email(
                executor_,
                config_,
                email,
                name,
                rec.milestone_key,
                rec.metadata_json);
            if (send_res.ok && !send_res.skipped) {
                (void)co_await ledger_db_.mark_milestone_emailed(rec.id);
            }
            co_return;
        },
        asio::detached);
    co_return;
}

asio::awaitable<void> MilestoneService::evaluate_wishlist_and_revenue_tiers(
    const std::string& creator_id,
    const CreatorMilestoneStats& stats,
    std::vector<MilestoneRecord>& out_unlocked) {
    if (!stats.ok) {
        co_return;
    }

    if (stats.total_wishlist_count >= 100) {
        co_await unlock_and_notify(creator_id, "WISHLIST_100", "{}", out_unlocked);
    }
    if (stats.total_wishlist_count >= 500) {
        co_await unlock_and_notify(creator_id, "WISHLIST_500", "{}", out_unlocked);
    }
    if (stats.total_wishlist_count >= 1000) {
        co_await unlock_and_notify(creator_id, "WISHLIST_1000", "{}", out_unlocked);
    }

    // Integer NGN kobo = amount_cents * fx_scaled_1e4 / 10000
    const std::int64_t fx_scaled = parse_fx_scaled_1e4(config_.default_fx_rate_ngn);
    const std::int64_t total_kobo = (stats.total_payable_cents * fx_scaled) / 10000LL;
    if (total_kobo >= 10000000LL) { // ₦100,000
        co_await unlock_and_notify(creator_id, "REVENUE_TIER_1", "{}", out_unlocked);
    }
    if (total_kobo >= 100000000LL) { // ₦1,000,000
        co_await unlock_and_notify(creator_id, "REVENUE_TIER_2", "{}", out_unlocked);
    }
    co_return;
}

asio::awaitable<std::vector<MilestoneRecord>> MilestoneService::evaluate_after_purchase(
    const std::string& creator_id) {
    std::vector<MilestoneRecord> unlocked;
    if (!is_valid_uuid(creator_id)) {
        co_return unlocked;
    }
    const auto stats = co_await ledger_db_.get_creator_milestone_stats(creator_id);
    if (!stats.ok) {
        co_return unlocked;
    }
    if (stats.verified_sales_count >= 1) {
        co_await unlock_and_notify(creator_id, "FIRST_SALE", "{}", unlocked);
    }
    co_await evaluate_wishlist_and_revenue_tiers(creator_id, stats, unlocked);
    co_return unlocked;
}

asio::awaitable<std::vector<MilestoneRecord>> MilestoneService::evaluate_after_payout(
    const std::string& creator_id,
    const std::string& amount_display) {
    std::vector<MilestoneRecord> unlocked;
    if (!is_valid_uuid(creator_id)) {
        co_return unlocked;
    }
    const auto stats = co_await ledger_db_.get_creator_milestone_stats(creator_id);
    if (stats.ok && stats.paid_payout_count >= 1) {
        std::string meta_json = "{}";
        if (!amount_display.empty()) {
            MilestoneMetaPayload meta{.amount_display = amount_display};
            (void)glz::write_json(meta, meta_json);
        }
        co_await unlock_and_notify(creator_id, "FIRST_PAYOUT", meta_json, unlocked);
    }
    co_return unlocked;
}

asio::awaitable<std::vector<MilestoneRecord>> MilestoneService::evaluate_after_wishlist(
    const std::string& creator_id) {
    std::vector<MilestoneRecord> unlocked;
    if (!is_valid_uuid(creator_id)) {
        co_return unlocked;
    }
    const auto stats = co_await ledger_db_.get_creator_milestone_stats(creator_id);
    co_await evaluate_wishlist_and_revenue_tiers(creator_id, stats, unlocked);
    co_return unlocked;
}

asio::awaitable<std::vector<MilestoneRecord>> MilestoneService::evaluate_after_spotlight_recompute(
    const SpotlightRecomputeResult& recompute) {
    std::vector<MilestoneRecord> unlocked;
    if (recompute.status != LedgerStatus::Ok) {
        co_return unlocked;
    }

    // Track simultaneous charting tracks per (artist_id, pack_id) for ALBUM_TAKEOVER.
    struct PackCountInfo {
        std::string artist_id;
        std::string pack_id;
        std::string title;
        int count{0};
    };
    std::unordered_map<std::string, PackCountInfo> album_counts;

    auto process_list = [&](const std::vector<SpotlightChartItemRecord>& items) -> asio::awaitable<void> {
        for (const auto& item : items) {
            MilestoneMetaPayload meta{
                .rank = item.rank,
                .title = item.title,
                .pack_id = item.pack_id,
                .category = item.category,
            };
            std::string meta_json;
            (void)glz::write_json(meta, meta_json);

            co_await unlock_and_notify(item.artist_id, "SPOTLIGHT_DEBUT", meta_json, unlocked);
            if (item.rank == 1) {
                co_await unlock_and_notify(item.artist_id, "RANK_ONE", meta_json, unlocked);
            }
            if (item.category == "song") {
                const std::string key = item.artist_id + "|" + item.pack_id;
                auto& entry = album_counts[key];
                entry.artist_id = item.artist_id;
                entry.pack_id = item.pack_id;
                entry.title = item.title;
                entry.count++;
            }
        }
        co_return;
    };

    co_await process_list(recompute.charting_songs);
    co_await process_list(recompute.charting_movies);

    for (const auto& [key, entry] : album_counts) {
        (void)key;
        if (entry.count >= 3) {
            MilestoneMetaPayload meta{
                .title = entry.title,
                .pack_id = entry.pack_id,
                .tracks_charting = entry.count,
            };
            std::string meta_json;
            (void)glz::write_json(meta, meta_json);
            co_await unlock_and_notify(entry.artist_id, "ALBUM_TAKEOVER", meta_json, unlocked);
        }
    }

    co_return unlocked;
}

} // namespace control_plane
