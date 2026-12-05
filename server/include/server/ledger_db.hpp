#pragma once

#include "server/crypto.hpp"

#include <boost/asio/any_io_executor.hpp>
#include <boost/asio/awaitable.hpp>

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace control_plane {

enum class LedgerStatus {
    Ok,
    InvalidInput,
    InsufficientFunds,
    NotFound,
    AlreadyClaimed,
    DatabaseError,
};

struct TopupResult {
    LedgerStatus status{LedgerStatus::DatabaseError};
    std::string error_message;
    std::string journal_entry_id;
    std::int64_t balance_cents{0};
    bool idempotent_replay{false};
};

struct PurchaseResult {
    LedgerStatus status{LedgerStatus::DatabaseError};
    std::string error_message;
    SignedReceiptToken receipt;
    std::int64_t buyer_balance_cents{0};
    std::int64_t seller_payable_cents{0};
    std::int64_t platform_fee_cents{0};
};

struct RelayClaimResult {
    LedgerStatus status{LedgerStatus::DatabaseError};
    std::string error_message;
    std::string receipt_id;
    std::string relay_user_id;
    std::int64_t reward_cents{0};
    std::int64_t relay_balance_cents{0};
    bool idempotent_replay{false};
};

struct RedownloadResult {
    LedgerStatus status{LedgerStatus::DatabaseError};
    std::string error_message;
    SignedReceiptToken receipt;
    std::string pack_title;
    std::int32_t download_count{0};
    std::int32_t remaining_free_downloads{0};
    std::int64_t fee_cents{0};
    std::int64_t buyer_balance_cents{0};
    std::int64_t seller_payable_cents{0};
    std::int64_t platform_fee_cents{0};
};

struct PublishPackInput {
    std::string pack_id;
    std::string seller_id;
    std::string title;
    std::string artist;
    std::string media_type{"MUSIC"};
    bool is_trailer{false};
    std::string trailer_pack_id;
    std::int64_t price_cents{1000};
    std::string cover_art_b64;
    bool has_inline_trailer{false};
    std::string trailer_title;
};

struct PublishPackResult {
    LedgerStatus status{LedgerStatus::DatabaseError};
    std::string error_message;
    std::string pack_id;
    std::string media_type;
    bool is_trailer{false};
    std::string trailer_pack_id;
};

struct TrailerPullResult {
    LedgerStatus status{LedgerStatus::DatabaseError};
    std::string error_message;
    SignedReceiptToken receipt;
    std::string pack_title;
    std::int32_t pull_count{0};
    std::int64_t fee_cents{0};
    std::int64_t buyer_balance_cents{0};
    std::int64_t seller_payable_cents{0};
    std::int64_t platform_fee_cents{0};
};

struct SellerSaleRecord {
    std::string receipt_id;
    std::string event_type;
    std::string buyer_id;
    std::string pack_id;
    std::string pack_title;
    std::int64_t gross_amount_cents{0};
    std::int64_t seller_payable_cents{0};
    std::int64_t platform_fee_cents{0};
    std::int32_t download_count{1};
    std::string created_at_utc;
};

struct SellerSalesQueryResult {
    LedgerStatus status{LedgerStatus::DatabaseError};
    std::string error_message;
    std::int64_t total_gross_cents{0};
    std::int64_t total_seller_payable_cents{0};
    std::vector<SellerSaleRecord> sales;
};

struct BuyerInvoiceRecord {
    std::string receipt_id;
    std::string event_type;
    std::string seller_id;
    std::string pack_id;
    std::string pack_title;
    std::int64_t amount_cents{0};
    std::int32_t download_count{1};
    std::int32_t remaining_free_downloads{2};
    std::string created_at_utc;
};

struct BuyerInvoicesQueryResult {
    LedgerStatus status{LedgerStatus::DatabaseError};
    std::string error_message;
    std::int64_t total_spent_cents{0};
    std::vector<BuyerInvoiceRecord> invoices;
};

struct LedgerAuditSummary {
    bool ok{false};
    std::string error_message;
    std::int64_t global_sum_cents{0};
    std::int64_t unbalanced_journal_count{0};
};

struct AccountBalanceResult {
    bool ok{false};
    std::string error_message;
    // Raw SUM(amount_cents): positive = debit-heavy, negative = credit-heavy.
    std::int64_t raw_sum_cents{0};
    // Normal balance for credit-normal accounts (LIABILITY / REVENUE): -SUM(amount_cents).
    std::int64_t credit_balance_cents{0};
    // Normal balance for debit-normal accounts (ASSET / EXPENSE): +SUM(amount_cents).
    std::int64_t debit_balance_cents{0};
};

class AsyncPgConnection;

class LedgerDb {
public:
    LedgerDb(
        boost::asio::any_io_executor executor,
        std::string conninfo,
        std::array<std::uint8_t, 32> ed25519_public_key,
        std::array<std::uint8_t, 64> ed25519_secret_key);

    ~LedgerDb();

    LedgerDb(const LedgerDb&) = delete;
    LedgerDb& operator=(const LedgerDb&) = delete;

    boost::asio::awaitable<TopupResult> credit_wallet_from_paddle(
        std::string event_id,
        std::string buyer_user_id,
        std::int64_t amount_cents,
        std::string fx_rate_ngn);

    boost::asio::awaitable<PurchaseResult> purchase_pack(
        std::string buyer_user_id,
        std::string seller_user_id,
        std::string pack_id,
        std::int64_t amount_cents,
        std::string fx_rate_ngn,
        std::string pack_title = {});

    boost::asio::awaitable<RedownloadResult> redownload_pack(
        std::string buyer_user_id,
        std::string pack_id,
        std::string fx_rate_ngn);

    boost::asio::awaitable<PublishPackResult> publish_pack_listing(PublishPackInput input);

    boost::asio::awaitable<TrailerPullResult> pull_trailer(
        std::string buyer_user_id,
        std::string seller_user_id,
        std::string trailer_pack_id,
        std::string fx_rate_ngn,
        std::string pack_title = {});

    boost::asio::awaitable<SellerSalesQueryResult> get_seller_sales(std::string seller_user_id);

    boost::asio::awaitable<BuyerInvoicesQueryResult> get_buyer_invoices(std::string buyer_user_id);

    boost::asio::awaitable<RelayClaimResult> claim_relay_reward(
        std::string receipt_id,
        std::string relay_user_id,
        std::string fx_rate_ngn);

    boost::asio::awaitable<AccountBalanceResult> get_account_balance(std::string account_code);

    boost::asio::awaitable<AccountBalanceResult> get_relay_earnings(std::string user_id);

    boost::asio::awaitable<LedgerAuditSummary> audit_global_ledger();

    std::span<const std::uint8_t, 32> ed25519_public_key() const noexcept {
        return ed25519_public_key_;
    }

    std::uint64_t serializable_retry_count() const noexcept {
        return serializable_retry_count_.load(std::memory_order_relaxed);
    }

private:
    boost::asio::awaitable<std::unique_ptr<AsyncPgConnection>> acquire_connection();
    void release_connection(std::unique_ptr<AsyncPgConnection> conn) noexcept;

    boost::asio::any_io_executor executor_;
    std::string conninfo_;
    std::array<std::uint8_t, 32> ed25519_public_key_{};
    std::array<std::uint8_t, 64> ed25519_secret_key_{};

    std::mutex pool_mutex_;
    std::vector<std::unique_ptr<AsyncPgConnection>> idle_pool_;
    std::atomic<std::uint64_t> serializable_retry_count_{0};
};

} // namespace control_plane
