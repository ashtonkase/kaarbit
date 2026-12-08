#pragma once

#include "server/config.hpp"
#include "server/ledger_db.hpp"
#include "server/milestone_service.hpp"
#include "server/ws_presence.hpp"

#include <boost/asio/any_io_executor.hpp>
#include <boost/asio/awaitable.hpp>
#include <boost/asio/steady_timer.hpp>

#include <atomic>
#include <memory>
#include <string>

namespace control_plane {

struct VerifyBankAccountResult {
    LedgerStatus status{LedgerStatus::DatabaseError};
    std::string error_message;
    CreatorBankAccountRecord account;
};

class PayoutEngine {
public:
    PayoutEngine(
        boost::asio::any_io_executor executor,
        const ServerConfig& config,
        LedgerDb& ledger_db,
        std::shared_ptr<PresenceService> presence,
        MilestoneService& milestone_service);

    void start();
    void stop();

    boost::asio::awaitable<VerifyBankAccountResult> verify_and_save_bank_account(
        const std::string& creator_id,
        const std::string& bank_code,
        const std::string& account_number);

    boost::asio::awaitable<bool> process_one_queued_payout();

    boost::asio::awaitable<std::int32_t> recover_stuck_submitting_payouts();

    boost::asio::awaitable<std::int32_t> reconcile_stale_pending_payouts();

    boost::asio::awaitable<PayoutMutationResult> handle_transfer_webhook(
        const std::string& event_type,
        const std::string& reference,
        const std::string& transfer_code,
        const std::string& reason,
        bool is_invalid_account = false);

private:
    enum class VerifyOutcome {
        NotFound404,
        Success,
        Pending,
        Failed,
        Reversed,
        Error,
    };

    struct PaystackVerifyResult {
        VerifyOutcome outcome{VerifyOutcome::Error};
        std::string transfer_code;
        std::string reason;
        bool is_invalid_account{false};
    };

    boost::asio::awaitable<void> submit_payout_record(const PayoutRecord& payout);
    boost::asio::awaitable<PaystackVerifyResult> verify_transfer_with_paystack(
        const std::string& reference);

    boost::asio::awaitable<void> worker_loop();
    boost::asio::awaitable<void> reconcile_loop();

    std::string paystack_base_url() const;

    boost::asio::any_io_executor executor_;
    const ServerConfig& config_;
    LedgerDb& ledger_db_;
    std::shared_ptr<PresenceService> presence_;
    MilestoneService& milestone_service_;

    std::atomic<bool> running_{false};
    boost::asio::steady_timer worker_timer_;
    boost::asio::steady_timer reconcile_timer_;
};

} // namespace control_plane
