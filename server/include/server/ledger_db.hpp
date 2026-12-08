#pragma once

#include "server/ban_cache.hpp"
#include "server/crypto.hpp"

#include <boost/asio/any_io_executor.hpp>
#include <boost/asio/awaitable.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace control_plane {

enum class LedgerStatus {
    Ok,
    InvalidInput,
    InsufficientFunds,
    NotFound,
    AlreadyClaimed,
    Conflict,
    SessionInvalidated,
    DatabaseError,
};

struct UserRecord {
    std::string id;
    std::string display_name;
    std::string email;
    std::string created_at_utc;
};

struct UserMutationResult {
    LedgerStatus status{LedgerStatus::DatabaseError};
    std::string error_message;
    UserRecord user;
};

struct UserExistsResult {
    bool ok{false};
    bool exists{false};
    std::string error_message;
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
    std::string description;
    std::string cover_art_b64;
    bool has_inline_trailer{false};
    std::string trailer_title;
    std::vector<std::string> tags;
    std::string series_id;
    std::int32_t episode_number{0};
    std::string preview_track_rel_path;
    std::string file_name;
    std::uint32_t file_count{1};
    std::vector<std::string> track_names;
};

struct PublishPackResult {
    LedgerStatus status{LedgerStatus::DatabaseError};
    std::string error_message;
    std::string pack_id;
    std::string media_type;
    bool is_trailer{false};
    std::string trailer_pack_id;
    std::vector<std::string> tags;
    std::string series_id;
    std::int32_t episode_number{0};
    std::int32_t notifications_sent{0};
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

struct SellerReputationInfo {
    std::string seller_id;
    std::string reputation_tag{"New Seller"};
    double avg_rating{0.0};
    std::int32_t rating_count{0};
    std::int32_t open_report_count{0};
    std::int32_t verified_sales_count{0};
    bool is_banned{false};
};

struct CreateRatingResult {
    LedgerStatus status{LedgerStatus::DatabaseError};
    std::string error_message;
    std::string rating_id;
    std::string seller_id;
    SellerReputationInfo seller_reputation;
};

struct CreateReportResult {
    LedgerStatus status{LedgerStatus::DatabaseError};
    std::string error_message;
    std::string report_id;
};

struct AbuseReportRecord {
    std::string id;
    std::string reporter_id;
    std::string target_user_id;
    std::string pack_id;
    std::string receipt_id;
    std::string category;
    std::string details;
    std::string status;
    std::string resolution_note;
    std::string resolved_at_utc;
    std::string created_at_utc;
};

struct AdminReportsQueryResult {
    LedgerStatus status{LedgerStatus::DatabaseError};
    std::string error_message;
    std::vector<AbuseReportRecord> reports;
};

struct ResolveReportResult {
    LedgerStatus status{LedgerStatus::DatabaseError};
    std::string error_message;
    std::string report_id;
    std::string resolved_status;
};

struct AdminMessageRecord {
    std::string id;
    std::string target_user_id;
    bool is_broadcast{false};
    std::string title;
    std::string body;
    std::string created_at_utc;
};

struct CreateAdminMessageResult {
    LedgerStatus status{LedgerStatus::DatabaseError};
    std::string error_message;
    AdminMessageRecord message;
};

struct UserMessagesQueryResult {
    LedgerStatus status{LedgerStatus::DatabaseError};
    std::string error_message;
    std::vector<AdminMessageRecord> messages;
};

struct BanMutationResult {
    LedgerStatus status{LedgerStatus::DatabaseError};
    std::string error_message;
    std::string target;
    std::int64_t expires_at_unix{0};
};

struct ActiveIpBanRecord {
    std::string network;
    std::string reason;
    std::string expires_at_utc;
    std::int64_t expires_at_unix{0};
    std::string created_at_utc;
};

struct ActiveUserBanRecord {
    std::string user_id;
    std::string reason;
    std::string expires_at_utc;
    std::int64_t expires_at_unix{0};
    std::string created_at_utc;
};

struct LoadedBansResult {
    bool ok{false};
    std::string error_message;
    std::vector<IpBanEntry> ip_bans;
    std::vector<UserBanEntry> user_bans;
};

struct DbTelemetryStats {
    bool pg_ok{false};
    double pg_ping_ms{0.0};
    std::int64_t volume_24h_cents{0};
    std::int64_t revenue_24h_cents{0};
    std::int64_t volume_all_time_cents{0};
    std::int64_t revenue_all_time_cents{0};
    std::int64_t open_reports_count{0};
    std::vector<ActiveIpBanRecord> active_ip_bans;
    std::vector<ActiveUserBanRecord> active_user_bans;
    std::string error_message;
};

enum class LibraryFilter {
    Active,
    Archived,
    All,
};

struct OwnedPackRecord {
    std::string pack_id;
    std::string seller_id;
    std::string pack_title;
    std::string artist;
    std::string media_type{"MUSIC"};
    std::string source{"purchase"};
    bool is_creator{false};
    bool is_archived{false};
    std::string archived_at_utc;
    std::string created_at_utc;
    std::int32_t download_count{1};
    std::int32_t remaining_free_downloads{2};
    std::int64_t next_redownload_fee_cents{0};
    bool seeder_online{false};
    std::string seeder_role;
};

struct BuyerOwnedQueryResult {
    LedgerStatus status{LedgerStatus::DatabaseError};
    std::string error_message;
    std::vector<OwnedPackRecord> owned_packs;
};

struct LibraryMutationResult {
    LedgerStatus status{LedgerStatus::DatabaseError};
    std::string error_message;
    std::string user_id;
    std::string pack_id;
    std::string source{"purchase"};
    bool is_archived{false};
    std::string archived_at_utc;
};

struct CatalogPackRecord {
    std::string pack_id;
    std::string seller_id;
    std::string title;
    std::string artist;
    std::string media_type{"MUSIC"};
    bool is_trailer{false};
    std::string trailer_pack_id;
    std::int64_t price_cents{1000};
    std::string description;
    std::string preview_track_rel_path;
    std::string file_name;
    std::uint32_t file_count{1};
    std::vector<std::string> track_names;
    std::string cover_art_b64;
    std::vector<std::string> tags;
    std::string series_id;
    std::string series_title;
    std::int32_t episode_number{0};
    std::int64_t created_at_unix{0};
    bool is_owned{false};
    bool is_creator{false};
    bool is_archived{false};
    bool is_mounted{true};
    bool seeder_online{false};
};

struct CatalogPacksQueryResult {
    LedgerStatus status{LedgerStatus::DatabaseError};
    std::string error_message;
    std::vector<CatalogPackRecord> packs;
};

struct PackDiscoveryMetrics {
    std::string pack_id;
    std::vector<std::string> tags;
    std::int64_t created_at_unix{0};
    std::int64_t created_at_us{0};
    std::int32_t sales_7d{0};
    std::int32_t total_sales{0};
    double avg_rating{0.0};
    std::int32_t rating_count{0};
    double bayesian_rating{0.0};
    double trending_score{0.0};
    std::string series_id;
    std::string series_title;
    std::int32_t episode_number{0};
};

struct SeriesRecord {
    std::string id;
    std::string creator_id;
    std::string title;
    std::string description;
    std::string cover_url;
    std::string media_type{"MUSIC"};
    std::int32_t episode_count{0};
    std::int32_t follower_count{0};
    bool is_following{false};
    std::string created_at_utc;
    std::string latest_pack_id;
    std::string latest_pack_title;
};

struct CreateSeriesInput {
    std::string creator_id;
    std::string title;
    std::string description;
    std::string cover_url;
    std::string media_type{"MUSIC"};
};

struct CreateSeriesResult {
    LedgerStatus status{LedgerStatus::DatabaseError};
    std::string error_message;
    SeriesRecord series;
};

struct SeriesListResult {
    LedgerStatus status{LedgerStatus::DatabaseError};
    std::string error_message;
    std::vector<SeriesRecord> series;
};

struct SeriesFollowResult {
    LedgerStatus status{LedgerStatus::DatabaseError};
    std::string error_message;
    std::string series_id;
    std::string user_id;
    bool is_following{false};
    std::int32_t follower_count{0};
};

struct NotificationRecord {
    std::string id;
    std::string user_id;
    std::string series_id;
    std::string pack_id;
    std::string message;
    bool is_read{false};
    std::string created_at_utc;
};

struct NotificationsQueryResult {
    LedgerStatus status{LedgerStatus::DatabaseError};
    std::string error_message;
    std::int32_t unread_count{0};
    std::vector<NotificationRecord> notifications;
};

struct MarkNotificationsReadResult {
    LedgerStatus status{LedgerStatus::DatabaseError};
    std::string error_message;
    std::int32_t marked_count{0};
    std::int32_t unread_count{0};
};

inline double compute_bayesian_rating(double avg_rating, std::int32_t rating_count) noexcept {
    if (rating_count <= 0) {
        return 0.0;
    }
    constexpr double kPriorMeanC = 3.5;
    constexpr double kPriorWeightM = 5.0;
    const double v = static_cast<double>(rating_count);
    return ((v / (v + kPriorWeightM)) * avg_rating) +
           ((kPriorWeightM / (v + kPriorWeightM)) * kPriorMeanC);
}

inline double compute_trending_score(
    std::int32_t sales_7d,
    double avg_rating,
    std::int32_t rating_count) noexcept {
    return (static_cast<double>(sales_7d) * 10.0) +
           (avg_rating * 2.0) +
           (std::log(1.0 + static_cast<double>(std::max<std::int32_t>(0, rating_count))) * 3.0);
}

inline std::string compute_reputation_tag(
    bool is_banned,
    std::int32_t open_report_count,
    double avg_rating,
    std::int32_t rating_count) {
    if (is_banned) {
        return "Suspended";
    }
    if (open_report_count >= 2 || (rating_count >= 1 && avg_rating < 3.0)) {
        return "Caution";
    }
    if (rating_count >= 3 && avg_rating >= 4.0 && open_report_count == 0) {
        return "Trusted";
    }
    return "New Seller";
}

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

    boost::asio::awaitable<TopupResult> credit_wallet_from_paystack(
        std::string paystack_reference,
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

    bool ensure_schema_sync();

    boost::asio::awaitable<UserMutationResult> register_user(
        std::string user_id,
        std::string display_name,
        std::string email);

    boost::asio::awaitable<UserMutationResult> get_user(std::string user_id);

    boost::asio::awaitable<UserExistsResult> user_exists(std::string user_id);

    boost::asio::awaitable<bool> set_pack_mounted(
        std::string seller_id,
        std::string pack_id,
        bool mounted);

    boost::asio::awaitable<CatalogPacksQueryResult> list_mounted_packs_for_sellers(
        std::vector<std::string> seller_ids);

    boost::asio::awaitable<PublishPackResult> publish_pack_listing(PublishPackInput input);
    boost::asio::awaitable<std::optional<std::string>> get_pack_seller_id(std::string pack_id);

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

    boost::asio::awaitable<LoadedBansResult> load_active_bans();

    boost::asio::awaitable<BanMutationResult> ban_user(
        std::string user_id,
        std::string reason,
        std::int64_t duration_seconds = 0);

    boost::asio::awaitable<BanMutationResult> unban_user(std::string user_id);

    boost::asio::awaitable<BanMutationResult> ban_ip(
        std::string canonical_cidr,
        std::string reason,
        std::int64_t duration_seconds = 0);

    boost::asio::awaitable<BanMutationResult> unban_ip(std::string canonical_cidr);

    boost::asio::awaitable<CreateRatingResult> create_user_rating(
        std::string receipt_id,
        std::string buyer_id,
        std::int32_t stars,
        std::string comment);

    boost::asio::awaitable<SellerReputationInfo> get_seller_reputation(std::string seller_id);

    boost::asio::awaitable<std::vector<SellerReputationInfo>> get_sellers_reputation(
        std::vector<std::string> seller_ids);

    boost::asio::awaitable<CreateReportResult> create_abuse_report(
        std::string reporter_id,
        std::string target_user_id,
        std::string pack_id,
        std::string receipt_id,
        std::string category,
        std::string details);

    boost::asio::awaitable<AdminReportsQueryResult> list_abuse_reports(std::string status_filter = {});

    boost::asio::awaitable<ResolveReportResult> resolve_abuse_report(
        std::string report_id,
        std::string new_status,
        std::string resolution_note);

    boost::asio::awaitable<CreateAdminMessageResult> create_admin_message(
        std::string target_user_id,
        std::string title,
        std::string body);

    boost::asio::awaitable<UserMessagesQueryResult> get_user_messages(std::string user_id);

    boost::asio::awaitable<DbTelemetryStats> get_telemetry_stats();

    boost::asio::awaitable<BuyerOwnedQueryResult> get_buyer_owned_packs(std::string buyer_user_id);

    boost::asio::awaitable<BuyerOwnedQueryResult> get_user_library(
        std::string user_id,
        LibraryFilter filter = LibraryFilter::Active);

    boost::asio::awaitable<LibraryMutationResult> set_library_pack_archived(
        std::string user_id,
        std::string pack_id,
        bool archived);

    boost::asio::awaitable<CatalogPacksQueryResult> list_catalog_packs(
        std::string viewer_user_id = {},
        std::string media_type_filter = {},
        std::string search_query = {},
        std::string seller_filter = {},
        std::vector<std::string> required_tags = {});

    boost::asio::awaitable<std::unordered_map<std::string, PackDiscoveryMetrics>> get_pack_discovery_metrics(
        std::vector<std::string> pack_ids);

    boost::asio::awaitable<CreateSeriesResult> create_series(CreateSeriesInput input);

    boost::asio::awaitable<SeriesListResult> list_series(
        std::string viewer_user_id = {},
        std::string creator_filter = {},
        std::string media_type_filter = {});

    boost::asio::awaitable<SeriesFollowResult> set_series_follow(
        std::string series_id,
        std::string user_id,
        bool follow);

    boost::asio::awaitable<NotificationsQueryResult> get_user_notifications(
        std::string user_id,
        bool unread_only = false);

    boost::asio::awaitable<MarkNotificationsReadResult> mark_notifications_read(
        std::string user_id,
        std::string notification_id = {});

    std::span<const std::uint8_t, 32> ed25519_public_key() const noexcept {
        return ed25519_public_key_;
    }

    std::uint64_t serializable_retry_count() const noexcept {
        return serializable_retry_count_.load(std::memory_order_relaxed);
    }

private:
    boost::asio::awaitable<TopupResult> credit_wallet_topup(
        std::string clearing_account_code,
        std::string reference_id,
        std::string description,
        std::string buyer_user_id,
        std::int64_t amount_cents,
        std::string fx_rate_ngn);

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
