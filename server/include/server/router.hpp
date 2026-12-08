#pragma once

#include "server/ban_cache.hpp"
#include "server/config.hpp"
#include "server/crypto.hpp"
#include "server/geoip.hpp"
#include "server/ledger_db.hpp"
#include "server/milestone_service.hpp"
#include "server/payout_engine.hpp"
#include "server/ws_presence.hpp"

#include <boost/asio/awaitable.hpp>
#include <boost/beast/http/message.hpp>
#include <boost/beast/http/string_body.hpp>

#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace control_plane {

using HttpRequest = boost::beast::http::request<boost::beast::http::string_body>;
using HttpResponse = boost::beast::http::response<boost::beast::http::string_body>;

// Glaze-serializable API payloads (strictly integer cents; zero floats).
struct ErrorResponse {
    std::string error;
    std::string detail;
};

struct SessionInvalidatedResponse {
    std::string error{"session_invalidated"};
    std::string reason{"user_not_found"};
    std::string detail{"Session invalidated: user no longer exists"};
};

struct RegisterUserRequest {
    std::string user_id;
    std::string display_name;
    std::string email;
};

struct RegisterUserResponse {
    std::string status{"ok"};
    std::string user_id;
    std::string token;
    std::string display_name;
    std::string email;
};

struct MeResponse {
    std::string user_id;
    std::string display_name;
    std::string email;
    std::string created_at_utc;
};

struct StoreOpenHttpRequest {
    std::string store_id;
    std::string seller_id;
    std::string user_id;
    std::string peer_id;
    std::string store_name;
    std::string store_icon_b64;
};

struct StoreOpenHttpResponse {
    std::string status;
    std::string store_id;
    std::string seller_id;
    bool store_open{false};
};

struct PaddleWebhookRequest {
    std::string event_id;
    std::string event_type;
    std::string buyer_id;
    std::int64_t amount_cents{0};
    std::string fx_rate_ngn;
};

struct PaddleWebhookResponse {
    std::string status;
    std::string journal_entry_id;
    std::string buyer_id;
    std::int64_t balance_cents{0};
    bool idempotent_replay{false};
};

struct PaystackEventEnvelope {
    std::string event;
};

struct PaystackWebhookMetadata {
    std::string buyer_id;
};

struct PaystackWebhookData {
    std::string reference;
    std::int64_t amount{0};
    std::string currency;
    PaystackWebhookMetadata metadata{};
};

struct PaystackChargeSuccessRequest {
    std::string event;
    PaystackWebhookData data{};
};

struct PaystackWebhookResponse {
    std::string status;
    std::string event;
    std::string reference;
    std::string journal_entry_id;
    std::string buyer_id;
    std::int64_t credited_cents{0};
    std::int64_t balance_cents{0};
    std::string currency;
    std::string fx_rate_ngn;
    bool idempotent_replay{false};
};

struct OnlineStoresResponse {
    std::vector<OnlineStoreInfo> stores;
};

struct LiveStoreSummary {
    std::string store_id;
    std::string seller_id;
    std::string store_name;
    std::string avatar_url;
    std::string store_icon_b64;
    std::size_t online_pack_count{0};
    std::string peer_status{"online"};
    std::string reputation_tag{"New Seller"};
    double avg_rating{0.0};
    std::int32_t rating_count{0};
    std::int32_t verified_sales_count{0};
    std::optional<OnlinePackInfo> featured_pack;
    std::vector<OnlinePackInfo> packs;
};

struct LiveStoresResponse {
    std::vector<LiveStoreSummary> stores;
};

struct StoreDetailResponse {
    bool online{false};
    std::string store_id;
    std::string seller_id;
    std::string store_name;
    std::string avatar_url;
    std::string store_icon_b64;
    std::size_t online_pack_count{0};
    std::string peer_status{"offline"};
    std::string reputation_tag{"New Seller"};
    double avg_rating{0.0};
    std::int32_t rating_count{0};
    std::int32_t verified_sales_count{0};
    std::optional<OnlinePackInfo> featured_pack;
    std::vector<OnlinePackInfo> packs;
};

struct UnmountPackRequest {
    std::string seller_id;
    std::string user_id;
    std::string trailer_pack_id;
};

struct UnmountPackResponse {
    std::string status;
    std::string pack_id;
    std::string seller_id;
    bool store_open{false};
};

struct BuyerOwnedResponse {
    std::string buyer_id;
    std::vector<std::string> owned_pack_ids;
    std::vector<OwnedPackRecord> owned_packs;
};

struct CatalogPacksResponse {
    std::vector<CatalogPackRecord> packs;
};

struct LibraryResponse {
    std::string user_id;
    bool archived{false};
    std::vector<std::string> pack_ids;
    std::vector<OwnedPackRecord> items;
};

struct LibraryMutationRequest {
    std::string user_id;
    std::string buyer_id;
};

struct LibraryMutationResponse {
    std::string status;
    std::string user_id;
    std::string pack_id;
    std::string source;
    bool is_archived{false};
    std::string archived_at_utc;
};

struct DiscoveryPackItem {
    std::string store_id;
    std::string seller_id;
    std::string store_name;
    std::string reputation_tag{"New Seller"};
    double seller_avg_rating{0.0};
    std::int32_t seller_rating_count{0};
    std::int32_t seller_verified_sales_count{0};
    OnlinePackInfo pack;
};

struct DiscoveryResponse {
    std::string shelf;
    std::vector<std::string> active_tags;
    std::vector<std::string> available_tags;
    std::vector<DiscoveryPackItem> items;
    std::vector<OnlineStoreInfo> stores;
};

struct BuyRequest {
    std::string buyer_id;
    std::string seller_id;
    std::string pack_id;
    std::int64_t amount_cents{0};
    std::string fx_rate_ngn;
    std::string pack_title;
    std::int32_t track_index{0};
};

struct BuyResponse {
    SignedReceiptToken receipt_token;
    std::int64_t buyer_balance_cents{0};
    std::int64_t seller_payable_cents{0};
    std::int64_t platform_fee_cents{0};
};

struct RedownloadRequest {
    std::string buyer_id;
    std::string pack_id;
    std::string fx_rate_ngn;
};

struct RedownloadResponse {
    SignedReceiptToken receipt_token;
    std::int32_t download_count{0};
    std::int32_t remaining_free_downloads{0};
    std::int64_t fee_cents{0};
    std::int64_t buyer_balance_cents{0};
    std::int64_t seller_payable_cents{0};
    std::int64_t platform_fee_cents{0};
};

struct SellerSalesResponse {
    std::string seller_id;
    std::int64_t total_gross_cents{0};
    std::int64_t total_seller_payable_cents{0};
    std::vector<SellerSaleRecord> sales;
};

struct BuyerInvoicesResponse {
    std::string buyer_id;
    std::int64_t total_spent_cents{0};
    std::vector<BuyerInvoiceRecord> invoices;
};

struct PublishPackRequest {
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

struct UpdatePackRequest {
    std::string pack_id;
    std::string seller_id;
    std::string user_id;
    std::string title;
    std::string artist;
    std::string media_type{"MUSIC"};
    std::int64_t price_cents{1000};
    std::string description;
    std::string cover_art_b64;
    std::vector<std::string> tags;
    std::string trailer_pack_id;
    std::string old_trailer_pack_id;
    bool has_inline_trailer{false};
    std::string trailer_title;
    std::string preview_track_rel_path;
    std::string series_id;
    std::int32_t episode_number{0};
    std::string file_name;
    std::uint32_t file_count{1};
    std::vector<std::string> track_names;
};

struct UpdatePackResponse {
    std::string status{"updated"};
    std::string pack_id;
    std::string title;
    std::string artist;
    std::string media_type{"MUSIC"};
    std::int64_t price_cents{0};
    std::string description;
    std::string trailer_pack_id;
    std::string preview_track_rel_path;
    std::vector<std::string> tags;
    bool store_open{false};
};

struct PublishPackResponse {
    std::string status;
    std::string pack_id;
    std::string media_type;
    bool is_trailer{false};
    std::string trailer_pack_id;
    std::vector<std::string> tags;
    std::string series_id;
    std::int32_t episode_number{0};
    std::int32_t notifications_sent{0};
};

struct CreateSeriesRequest {
    std::string creator_id;
    std::string title;
    std::string description;
    std::string cover_url;
    std::string media_type{"MUSIC"};
};

struct CreateSeriesResponse {
    std::string status;
    SeriesRecord series;
};

struct SeriesListResponse {
    std::vector<SeriesRecord> series;
};

struct SeriesFollowRequest {
    std::string user_id;
};

struct SeriesFollowResponse {
    std::string status;
    std::string series_id;
    std::string user_id;
    bool is_following{false};
    std::int32_t follower_count{0};
};

struct NotificationsListResponse {
    std::string user_id;
    std::int32_t unread_count{0};
    std::vector<NotificationRecord> notifications;
};

struct MarkNotificationsReadRequest {
    std::string user_id;
    std::string notification_id;
};

struct MarkNotificationsReadResponse {
    std::string status;
    std::int32_t marked_count{0};
    std::int32_t unread_count{0};
};

struct TrailerPullRequest {
    std::string buyer_id;
    std::string seller_id;
    std::string trailer_pack_id;
    std::string fx_rate_ngn;
    std::string pack_title;
};

struct TrailerPullResponse {
    SignedReceiptToken receipt_token;
    std::int32_t pull_count{0};
    std::int64_t fee_cents{0};
    std::int64_t buyer_balance_cents{0};
    std::int64_t seller_payable_cents{0};
    std::int64_t platform_fee_cents{0};
};

struct RelayClaimRequest {
    std::string receipt_id;
    std::string relay_user_id;
    std::string fx_rate_ngn;
};

struct RelayClaimResponse {
    std::string receipt_id;
    std::string relay_user_id;
    std::int64_t reward_cents{0};
    std::int64_t relay_balance_cents{0};
    bool idempotent_replay{false};
};

struct WalletBalanceResponse {
    std::string user_id;
    std::int64_t wallet_balance_cents{0};
    std::int64_t seller_payable_cents{0};
    std::int64_t relay_earnings_cents{0};
};

struct CreateRatingRequest {
    std::string receipt_id;
    std::string buyer_id;
    std::int32_t stars{0};
    std::string comment;
};

struct CreateRatingResponse {
    std::string status;
    std::string rating_id;
    std::string seller_id;
    SellerReputationInfo seller_reputation;
};

struct CreateReportRequest {
    std::string reporter_id;
    std::string target_user_id;
    std::string pack_id;
    std::string receipt_id;
    std::string category;
    std::string details;
};

struct CreateReportResponse {
    std::string status;
    std::string report_id;
};

struct UserMessagesResponse {
    std::string user_id;
    std::vector<AdminMessageRecord> messages;
};

struct AdminBanUserRequest {
    std::string user_id;
    std::string reason;
    std::int64_t duration_seconds{0};
};

struct AdminUnbanUserRequest {
    std::string user_id;
};

struct AdminBanIpRequest {
    std::string network;
    std::string reason;
    std::int64_t duration_seconds{0};
};

struct AdminUnbanIpRequest {
    std::string network;
};

struct AdminBanResponse {
    std::string status;
    std::string target;
    std::int64_t expires_at_unix{0};
    std::size_t disconnected_sessions{0};
};

struct AdminSendMessageRequest {
    std::string target_user_id;
    std::string title;
    std::string body;
};

struct AdminSendMessageResponse {
    std::string status;
    AdminMessageRecord message;
    std::size_t delivered_live_sessions{0};
};

struct AdminReportsResponse {
    std::vector<AbuseReportRecord> reports;
};

struct AdminResolveReportRequest {
    std::string report_id;
    std::string status;
    std::string resolution_note;
};

struct AdminResolveReportResponse {
    std::string status;
    std::string report_id;
    std::string resolved_status;
};

struct PublicConfigResponse {
    std::string paystack_public_key;
    double fx_rate_ngn{1600.0};
    std::string client_download_url;
};

struct AdminTelemetryResponse {
    std::string status{"ok"};
    std::int64_t uptime_seconds{0};
    bool pg_ok{false};
    double pg_ping_ms{0.0};
    std::string redis_status;
    std::uint64_t active_ws_connections{0};
    std::uint64_t active_nodes{0};
    std::uint64_t active_sellers{0};
    std::uint64_t active_buyers{0};
    std::uint64_t active_relays{0};
    std::uint64_t online_stores_count{0};
    std::uint64_t serializable_retry_count{0};
    bool geoip_loaded{false};
    std::vector<RegionalNodeBreakdown> regional_breakdown;
    std::int64_t volume_24h_cents{0};
    std::int64_t revenue_24h_cents{0};
    std::int64_t volume_all_time_cents{0};
    std::int64_t revenue_all_time_cents{0};
    std::int64_t open_reports_count{0};
    std::size_t active_user_bans_count{0};
    std::size_t active_ip_bans_count{0};
    std::vector<ActiveUserBanRecord> active_user_bans;
    std::vector<ActiveIpBanRecord> active_ip_bans;
};

// --- Pass 19 Payloads ---

struct WishlistRequest {
    std::string user_id;
    std::string item_type{"song"};
    std::string pack_id;
    std::int32_t track_index{0};
};

struct WishlistResponse {
    std::string status{"ok"};
    bool wishlisted{false};
    std::int64_t wishlist_count{0};
    std::string pack_id;
    std::int32_t track_index{0};
};

struct UserWishlistsResponse {
    std::string user_id;
    std::vector<WishlistItemRecord> items;
};

struct PreviewCompleteRequest {
    std::string user_id;
    std::string item_type{"song"};
    std::string pack_id;
    std::int32_t track_index{0};
    std::int32_t duration_seconds{30};
};

struct SpotlightSignalResponse {
    std::string status{"ok"};
    bool recorded{false};
    bool deduplicated{false};
};

struct SpotlightChartResponse {
    std::string category{"song"};
    std::int32_t cap{20};
    std::vector<SpotlightChartItemRecord> items;
};

struct CreatorSpotlightStatusResponse {
    std::string creator_id;
    std::vector<CreatorSpotlightTrackStatus> items;
};

struct MilestoneApiItem {
    std::string id;
    std::string creator_id;
    std::string milestone_key;
    std::string headline;
    std::string subtitle;
    std::string metadata_json;
    std::string unlocked_at_utc;
};

struct UncelebratedMilestonesResponse {
    std::string creator_id;
    std::vector<MilestoneApiItem> milestones;
};

struct CelebrateMilestoneResponse {
    std::string status{"celebrated"};
    std::string milestone_id;
};

struct VerifyBankAccountRequest {
    std::string creator_id;
    std::string bank_code;
    std::string account_number;
};

struct VerifyBankAccountResponse {
    std::string status{"ok"};
    CreatorBankAccountRecord bank_account;
};

struct QueuePayoutRequest {
    std::string creator_id;
    std::int64_t amount_cents{0};
    std::int64_t amount_kobo{0};
    std::string currency{"NGN"};
};

struct QueuePayoutResponse {
    std::string status{"ok"};
    PayoutRecord payout;
};

struct PayoutsDashboardResponse {
    std::string creator_id;
    CreatorBankAccountRecord bank_account;
    std::int64_t payable_cents{0};
    std::int64_t payout_hold_cents{0};
    std::vector<PayoutRecord> payouts;
};

struct PaystackApproveTransferRequest {
    std::string reference;
    std::int64_t amount{0};
};

struct PaystackApproveTransferResponse {
    std::string status{"approved"};
    std::string reference;
};

struct PaystackTransferWebhookData {
    std::string reference;
    std::string transfer_code;
    std::string status;
    std::string reason;
    std::string gateway_response;
};

struct PaystackTransferWebhookRequest {
    std::string event;
    PaystackTransferWebhookData data{};
};

class Router {
public:
    Router(
        const ServerConfig& config,
        LedgerDb& ledger_db,
        std::shared_ptr<PresenceService> presence,
        std::shared_ptr<BanCache> ban_cache,
        const GeoIpService& geoip,
        std::chrono::steady_clock::time_point started_at,
        MilestoneService* milestone_service = nullptr,
        PayoutEngine* payout_engine = nullptr);

    boost::asio::awaitable<HttpResponse> dispatch(
        const HttpRequest& req,
        std::string_view client_ip = {});

private:
    boost::asio::awaitable<HttpResponse> dispatch_impl(
        const HttpRequest& req,
        std::string_view client_ip);
    void apply_cors_headers(HttpResponse& res) const;
    bool verify_admin_key(const HttpRequest& req) const noexcept;
    boost::asio::awaitable<std::optional<HttpResponse>> require_valid_user_session(
        const HttpRequest& req,
        const std::string& user_id);
    boost::asio::awaitable<HttpResponse> handle_register_user(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_get_me(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_store_open(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_store_close(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_public_config(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_store_web_ui(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_brand_icon(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_paddle_webhook(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_paystack_webhook(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_paystack_checkout(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_stores_online(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_stores_live(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_stores_discovery(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_store_packs(
        const HttpRequest& req,
        std::string_view store_or_seller_id);
    boost::asio::awaitable<HttpResponse> handle_buyer_owned(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_list_packs(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_unmount_pack(
        const HttpRequest& req,
        std::string_view pack_id);
    boost::asio::awaitable<HttpResponse> handle_get_library(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_library_archive_mutation(
        const HttpRequest& req,
        std::string_view pack_id,
        bool archive);
    boost::asio::awaitable<HttpResponse> handle_buy(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_redownload(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_relay_claim(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_wallet_balance(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_seller_sales(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_buyer_invoices(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_publish_pack(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_update_pack(
        const HttpRequest& req,
        std::string_view pack_id);
    boost::asio::awaitable<HttpResponse> handle_trailer_pull(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_create_rating(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_create_report(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_get_messages(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_create_series(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_list_series(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_series_follow(
        const HttpRequest& req,
        std::string_view series_id,
        bool follow);
    boost::asio::awaitable<HttpResponse> handle_get_notifications(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_mark_notifications_read(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_admin_web_ui(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_admin_ban_user(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_admin_unban_user(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_admin_ban_ip(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_admin_unban_ip(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_admin_message(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_admin_reports(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_admin_resolve_report(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_admin_telemetry(const HttpRequest& req);

    // --- Pass 19 Handlers ---
    boost::asio::awaitable<HttpResponse> handle_add_wishlist(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_remove_wishlist(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_list_wishlist(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_spotlight_preview_complete(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_get_spotlight(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_get_hosted_spotlight(
        const HttpRequest& req,
        std::string_view pack_id);
    boost::asio::awaitable<HttpResponse> handle_creator_spotlight_status(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_get_uncelebrated_milestones(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_celebrate_milestone(
        const HttpRequest& req,
        std::string_view milestone_id);
    boost::asio::awaitable<HttpResponse> handle_verify_bank_account(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_get_bank_account(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_queue_payout(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_list_payouts(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_paystack_approve_transfer(const HttpRequest& req);

    const ServerConfig& config_;
    LedgerDb& ledger_db_;
    std::shared_ptr<PresenceService> presence_;
    std::shared_ptr<BanCache> ban_cache_;
    const GeoIpService& geoip_;
    std::chrono::steady_clock::time_point started_at_;
    MilestoneService* milestone_service_{nullptr};
    PayoutEngine* payout_engine_{nullptr};
    std::string cors_origin_;
};

} // namespace control_plane
