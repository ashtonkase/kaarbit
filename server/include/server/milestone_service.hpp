#pragma once

#include "server/config.hpp"
#include "server/ledger_db.hpp"
#include "server/ws_presence.hpp"

#include <boost/asio/any_io_executor.hpp>
#include <boost/asio/awaitable.hpp>

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace control_plane {

struct MilestoneDisplayCopy {
    std::string headline;
    std::string subtitle;
};

MilestoneDisplayCopy milestone_display_copy(
    const std::string& milestone_key,
    const std::string& metadata_json);

class MilestoneService {
public:
    MilestoneService(
        boost::asio::any_io_executor executor,
        const ServerConfig& config,
        LedgerDb& ledger_db,
        std::shared_ptr<PresenceService> presence);

    boost::asio::awaitable<std::vector<MilestoneRecord>> evaluate_after_purchase(
        const std::string& creator_id);

    boost::asio::awaitable<std::vector<MilestoneRecord>> evaluate_after_payout(
        const std::string& creator_id,
        const std::string& amount_display = {});

    boost::asio::awaitable<std::vector<MilestoneRecord>> evaluate_after_wishlist(
        const std::string& creator_id);

    boost::asio::awaitable<std::vector<MilestoneRecord>> evaluate_after_spotlight_recompute(
        const SpotlightRecomputeResult& recompute);

private:
    boost::asio::awaitable<void> unlock_and_notify(
        const std::string& creator_id,
        const std::string& milestone_key,
        const std::string& metadata_json,
        std::vector<MilestoneRecord>& out_unlocked);

    boost::asio::awaitable<void> evaluate_wishlist_and_revenue_tiers(
        const std::string& creator_id,
        const CreatorMilestoneStats& stats,
        std::vector<MilestoneRecord>& out_unlocked);

    boost::asio::any_io_executor executor_;
    const ServerConfig& config_;
    LedgerDb& ledger_db_;
    std::shared_ptr<PresenceService> presence_;
};

} // namespace control_plane
