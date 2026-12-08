#pragma once

#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace desktop {

struct PackMediaFile {
    std::string relative_path;
    std::uint64_t size_bytes{0};
};

struct PackManifest {
    std::string pack_id;
    std::string title;
    std::string artist;
    std::string media_type{"MUSIC"};
    bool is_trailer{false};
    std::string trailer_pack_id;
    std::string cover_art_b64;
    std::string store_name;
    std::string store_icon_b64;
    std::int64_t price_cents{1000};
    std::string description;
    std::vector<std::string> tags;
    std::vector<PackMediaFile> files;
    std::string preview_track_rel_path;
    std::string series_id;
    std::int32_t episode_number{0};
};

struct OnlinePackEntry {
    std::string pack_id;
    std::string title;
    std::string artist;
    std::string media_type{"MUSIC"};
    bool is_trailer{false};
    std::string trailer_pack_id;
    std::string cover_art_b64;
    std::int64_t price_cents{1000};
    std::string description;
    std::string preview_track_rel_path;
    std::string file_name;
    std::uint32_t file_count{1};
    std::vector<std::string> track_names;
    std::vector<std::string> tags;
    std::int64_t announced_at_unix{0};
    bool is_owned{false};
    bool is_creator{false};
    bool is_archived{false};
    bool seeder_online{true};
    std::int32_t remaining_free_downloads{0};
    std::int64_t next_redownload_fee_cents{0};
    std::int64_t created_at_unix{0};
    std::int64_t created_at_us{0};
    std::int32_t sales_7d{0};
    std::int32_t total_sales{0};
    double pack_avg_rating{0.0};
    std::int32_t pack_rating_count{0};
    double bayesian_rating{0.0};
    double trending_score{0.0};
    std::string series_id;
    std::string series_title;
    std::int32_t episode_number{0};
};

struct OnlineStoreEntry {
    std::string store_id;
    std::string seller_id;
    std::string peer_id;
    std::string store_name;
    std::string store_icon_b64;
    std::int64_t last_heartbeat_unix{0};
    std::string reputation_tag{"New Seller"};
    double avg_rating{0.0};
    std::int32_t rating_count{0};
    std::int32_t verified_sales_count{0};
    std::int64_t newest_pack_unix{0};
    double bayesian_rating{0.0};
    double trending_score{0.0};
    std::int32_t sales_7d{0};
    std::int64_t newest_created_us{0};
    std::vector<OnlinePackEntry> packs;
};

struct OnlineStoresApiResponse {
    std::vector<OnlineStoreEntry> stores;
};

struct OwnedPackEntry {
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

struct BuyerOwnedApiResponse {
    std::string buyer_id;
    std::vector<std::string> owned_pack_ids;
    std::vector<OwnedPackEntry> owned_packs;
};

struct LibraryApiResponse {
    std::string user_id;
    bool archived{false};
    std::vector<std::string> pack_ids;
    std::vector<OwnedPackEntry> items;
};

struct LibraryMutationApiRequest {
    std::string user_id;
    std::string buyer_id;
};

struct LibraryMutationApiResponse {
    std::string status;
    std::string user_id;
    std::string pack_id;
    std::string source;
    bool is_archived{false};
    std::string archived_at_utc;
};

struct DiscoveryPackEntry {
    std::string store_id;
    std::string seller_id;
    std::string store_name;
    std::string reputation_tag{"New Seller"};
    double seller_avg_rating{0.0};
    std::int32_t seller_rating_count{0};
    std::int32_t seller_verified_sales_count{0};
    OnlinePackEntry pack;
};

struct DiscoveryApiResponse {
    std::string shelf;
    std::vector<std::string> active_tags;
    std::vector<std::string> available_tags;
    std::vector<DiscoveryPackEntry> items;
    std::vector<OnlineStoreEntry> stores;
};

struct WalletBalanceInfo {
    std::string user_id;
    std::int64_t wallet_balance_cents{0};
    std::int64_t seller_payable_cents{0};
    std::int64_t relay_earnings_cents{0};
};

struct ReceiptTokenDto {
    std::string receipt_id;
    std::string buyer_id;
    std::string seller_id;
    std::string pack_id;
    std::int64_t amount_cents{0};
    std::int64_t issued_at_unix{0};
    std::string signature_hex;
    std::string public_key_hex;
};

struct BuyApiRequest {
    std::string buyer_id;
    std::string seller_id;
    std::string pack_id;
    std::int64_t amount_cents{0};
    std::string fx_rate_ngn{"1600.0000"};
    std::string pack_title;
};

struct BuyApiResponse {
    ReceiptTokenDto receipt_token;
    std::int64_t buyer_balance_cents{0};
    std::int64_t seller_payable_cents{0};
    std::int64_t platform_fee_cents{0};
};

struct RedownloadApiRequest {
    std::string buyer_id;
    std::string pack_id;
    std::string fx_rate_ngn{"1600.0000"};
};

struct RedownloadApiResponse {
    ReceiptTokenDto receipt_token;
    std::int32_t download_count{0};
    std::int32_t remaining_free_downloads{0};
    std::int64_t fee_cents{0};
    std::int64_t buyer_balance_cents{0};
    std::int64_t seller_payable_cents{0};
    std::int64_t platform_fee_cents{0};
};

struct SellerSaleEntry {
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

struct SellerSalesApiResponse {
    std::string seller_id;
    std::int64_t total_gross_cents{0};
    std::int64_t total_seller_payable_cents{0};
    std::vector<SellerSaleEntry> sales;
};

struct BuyerInvoiceEntry {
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

struct BuyerInvoicesApiResponse {
    std::string buyer_id;
    std::int64_t total_spent_cents{0};
    std::vector<BuyerInvoiceEntry> invoices;
};

struct PaddleTopupApiRequest {
    std::string event_id;
    std::string event_type{"transaction.completed"};
    std::string buyer_id;
    std::int64_t amount_cents{0};
    std::string fx_rate_ngn{"1600.0000"};
};

struct PaddleTopupApiResponse {
    std::string status;
    std::string journal_entry_id;
    std::string buyer_id;
    std::int64_t balance_cents{0};
    bool idempotent_replay{false};
};

struct ApiErrorPayload {
    std::string error;
    std::string reason;
    std::string detail;
};

struct PublishPackApiRequest {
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

struct UpdatePackApiRequest {
    std::string pack_id;
    std::string seller_id;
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

struct UpdatePackApiResponse {
    std::string status;
    std::string pack_id;
    std::string title;
    std::string artist;
    std::string media_type;
    std::int64_t price_cents{0};
    std::string description;
    std::string trailer_pack_id;
    std::string preview_track_rel_path;
    std::vector<std::string> tags;
    bool store_open{false};
};

struct PublishPackApiResponse {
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

struct SeriesEntry {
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

struct SeriesListApiResponse {
    std::vector<SeriesEntry> series;
};

struct CreateSeriesApiRequest {
    std::string creator_id;
    std::string title;
    std::string description;
    std::string cover_url;
    std::string media_type{"MUSIC"};
};

struct CreateSeriesApiResponse {
    std::string status;
    SeriesEntry series;
};

struct SeriesFollowApiRequest {
    std::string user_id;
};

struct SeriesFollowApiResponse {
    std::string status;
    std::string series_id;
    std::string user_id;
    bool is_following{false};
    std::int32_t follower_count{0};
};

struct DropNotificationEntry {
    std::string id;
    std::string user_id;
    std::string series_id;
    std::string pack_id;
    std::string message;
    bool is_read{false};
    std::string created_at_utc;
};

struct NotificationsListApiResponse {
    std::string user_id;
    std::int32_t unread_count{0};
    std::vector<DropNotificationEntry> notifications;
};

struct MarkNotificationsReadApiRequest {
    std::string user_id;
    std::string notification_id;
};

struct MarkNotificationsReadApiResponse {
    std::string status;
    std::int32_t marked_count{0};
    std::int32_t unread_count{0};
};

struct TrailerPullApiRequest {
    std::string buyer_id;
    std::string seller_id;
    std::string trailer_pack_id;
    std::string fx_rate_ngn{"1600.0000"};
    std::string pack_title;
};

struct TrailerPullApiResponse {
    ReceiptTokenDto receipt_token;
    std::int32_t pull_count{0};
    std::int64_t fee_cents{0};
    std::int64_t buyer_balance_cents{0};
    std::int64_t seller_payable_cents{0};
    std::int64_t platform_fee_cents{0};
};

struct SellerReputationDto {
    std::string seller_id;
    std::string reputation_tag{"New Seller"};
    double avg_rating{0.0};
    std::int32_t rating_count{0};
    std::int32_t open_report_count{0};
    std::int32_t verified_sales_count{0};
    bool is_banned{false};
};

struct CreateRatingApiRequest {
    std::string receipt_id;
    std::string buyer_id;
    std::int32_t stars{5};
    std::string comment;
};

struct CreateRatingApiResponse {
    std::string status;
    std::string rating_id;
    std::string seller_id;
    SellerReputationDto seller_reputation;
};

struct CreateReportApiRequest {
    std::string reporter_id;
    std::string target_user_id;
    std::string pack_id;
    std::string receipt_id;
    std::string category;
    std::string details;
};

struct CreateReportApiResponse {
    std::string status;
    std::string report_id;
};

struct AdminNoticeEntry {
    std::string id;
    std::string target_user_id;
    bool is_broadcast{false};
    std::string title;
    std::string body;
    std::string created_at_utc;
};

struct UserMessagesApiResponse {
    std::string user_id;
    std::vector<AdminNoticeEntry> messages;
};

struct MountedPackView {
    std::string pack_id;
    std::string title;
    std::string artist;
    std::string media_type{"MUSIC"};
    std::string trailer_pack_id;
    std::filesystem::path trailer_file_path;
    std::filesystem::path preview_file_path;
    std::filesystem::path cover_art_path;
    std::string cover_art_b64;
    std::int64_t price_cents{1000};
    std::string description;
    std::vector<std::string> tags;
    std::filesystem::path folder_path;
    std::vector<PackMediaFile> media_files;
    std::string preview_track_rel_path;
    std::string series_id;
    std::int32_t episode_number{0};
};

struct PersistedMountedPack {
    std::string pack_id;
    std::string title;
    std::string artist;
    std::string media_type{"MUSIC"};
    std::string trailer_pack_id;
    std::string trailer_file_path;
    std::string preview_file_path;
    std::string cover_art_path;
    std::string cover_art_b64;
    std::int64_t price_cents{1000};
    std::string description;
    std::vector<std::string> tags;
    std::string folder_path;
    std::vector<PackMediaFile> media_files;
    std::string preview_track_rel_path;
    std::string series_id;
    std::int32_t episode_number{0};
};

struct PersistedRelayConfig {
    bool enabled{false};
    std::uint32_t max_upload_kbps{2000};
    std::uint32_t max_cache_gb{5};
};

struct PersistedEqualizerConfig {
    bool enabled{true};
    std::string preset_name{"Flat"};
    std::array<float, 5> band_gains_db{0.0F, 0.0F, 0.0F, 0.0F, 0.0F};
};

struct PersistedLibraryEntry {
    std::string pack_id;
    std::string file_name;
    std::string relative_path;
    std::string pack_title;
    std::string artist;
    std::string full_path;
    std::uint64_t size_bytes{0};
};

struct PersistedProfileState {
    std::string profile_name{"default"};
    std::string server_http_url{"http://127.0.0.1:8080"};
    std::string user_id;
    std::string user_handle{"Creator"};
    std::string dev_paddle_secret{"dev_paddle_webhook_secret"};
    std::string paystack_email;
    std::string download_dir;
    std::string store_icon_path;
    std::string store_icon_b64;
    PersistedRelayConfig relay{};
    PersistedEqualizerConfig equalizer{};
    std::vector<PersistedMountedPack> mounted_packs;
    std::vector<PersistedLibraryEntry> local_library;
    std::vector<std::string> dismissed_notice_ids;
};

struct DuplicatePackWarning {
    std::string pack_id;
    std::string existing_folder;
    std::string duplicate_folder;
    std::string detail;
};

struct ToastNotification {
    std::uint64_t id{0};
    std::string event_type;
    std::string title;
    std::string message;
    std::chrono::steady_clock::time_point created_at{};
    float duration_seconds{6.0F};
};

struct PullProgressState {
    std::uint64_t job_id{0};
    bool active{false};
    std::string pack_id;
    std::uint32_t chunks_done{0};
    std::uint32_t chunks_total{0};
    std::uint64_t downloaded_bytes{0};
    std::uint64_t total_bytes{0};
    double percent{0.0};
    double speed_kbps{0.0};
    double speed_mbps{0.0};
    int status_code{0};
    std::string status_message;
    std::string final_path;
    bool succeeded{false};
    bool failed{false};
};

struct MountProgressState {
    bool active{false};
    bool cancelling{false};
    bool succeeded{false};
    bool failed{false};
    bool cancelled{false};
    std::string pack_id;
    std::string media_type;
    std::string stage_message;
    std::string error_message;
};

struct LibraryTrack {
    std::string pack_id;
    std::string file_name;
    std::string relative_path;
    std::string pack_title;
    std::string artist;
    std::filesystem::path full_path;
    std::uint64_t size_bytes{0};
    bool is_video{false};
};

struct OwnedPackStatus {
    bool is_owned{false};
    bool is_creator{false};
    bool is_archived{false};
    std::string source;
    bool local_copy_present{false};
    bool seeder_online{false};
    std::string seeder_role;
    std::int32_t download_count{0};
    std::int32_t remaining_free_downloads{0};
    std::int64_t next_redownload_fee_cents{0};
    std::vector<LibraryTrack> local_tracks;
};

struct WatermarkCheckResult {
    bool checked{false};
    bool verified{false};
    std::string file_path;
    std::string receipt_id;
    std::string detail;
};

struct RelayStats {
    bool enabled{false};
    std::uint32_t max_upload_kbps{2000};
    std::uint32_t max_cache_gb{5};
    std::size_t cached_blobs{0};
    std::uint64_t cached_bytes{0};
};

inline std::string format_usd_cents(std::int64_t cents) {
    const bool negative = cents < 0;
    const std::uint64_t abs_cents = negative
        ? static_cast<std::uint64_t>(-(cents + 1)) + 1ULL
        : static_cast<std::uint64_t>(cents);
    const std::uint64_t dollars = abs_cents / 100ULL;
    const std::uint64_t rem = abs_cents % 100ULL;
    std::string out;
    out.reserve(16);
    if (negative) {
        out.push_back('-');
    }
    out.push_back('$');
    out.append(std::to_string(dollars));
    out.push_back('.');
    if (rem < 10ULL) {
        out.push_back('0');
    }
    out.append(std::to_string(rem));
    return out;
}

} // namespace desktop
