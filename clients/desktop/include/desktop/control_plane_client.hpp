#pragma once

#include "desktop/models.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace desktop {

struct ParsedEndpoint {
    std::string host{"127.0.0.1"};
    std::string port{"8080"};
    std::string base_path;
    bool valid{false};
};

class ControlPlaneClient {
public:
    explicit ControlPlaneClient(std::string base_http_url = "http://127.0.0.1:8080");

    void set_base_url(std::string base_http_url);
    std::string base_url() const { return base_http_url_; }
    std::string derive_ws_url() const;

    bool fetch_online_stores(
        std::vector<OnlineStoreEntry>& out_stores,
        std::string& out_error,
        const std::string& media_type = {},
        const std::string& search_query = {},
        const std::string& sort = {},
        bool trusted_only = false,
        const std::string& buyer_id = {},
        const std::vector<std::string>& tags = {}) const;

    bool fetch_discovery(
        DiscoveryApiResponse& out_discovery,
        std::string& out_error,
        const std::string& shelf = {},
        const std::string& media_type = {},
        const std::string& search_query = {},
        bool trusted_only = false,
        const std::string& buyer_id = {},
        const std::vector<std::string>& tags = {}) const;

    bool fetch_buyer_owned(
        const std::string& buyer_id,
        BuyerOwnedApiResponse& out_owned,
        std::string& out_error) const;

    bool fetch_library(
        const std::string& user_id,
        bool archived,
        LibraryApiResponse& out_library,
        std::string& out_error) const;

    bool delete_library_pack(
        const std::string& user_id,
        const std::string& pack_id,
        LibraryMutationApiResponse& out_response,
        std::string& out_error) const;

    bool restore_library_pack(
        const std::string& user_id,
        const std::string& pack_id,
        LibraryMutationApiResponse& out_response,
        std::string& out_error) const;

    bool publish_pack(
        const PublishPackApiRequest& req,
        PublishPackApiResponse& out_response,
        std::string& out_error) const;

    bool register_user(
        const std::string& user_id,
        const std::string& display_name,
        const std::string& email,
        std::string& out_error) const;

    bool open_store(
        const std::string& store_id,
        const std::string& seller_id,
        const std::string& store_name,
        const std::string& store_icon_b64,
        std::string& out_error) const;

    bool close_store(
        const std::string& store_id,
        const std::string& seller_id,
        std::string& out_error) const;

    bool update_pack(
        const UpdatePackApiRequest& req,
        UpdatePackApiResponse& out_response,
        std::string& out_error) const;

    bool unmount_pack(
        const std::string& seller_id,
        const std::string& pack_id,
        const std::string& trailer_pack_id,
        std::string& out_error) const;

    bool pull_trailer(
        const TrailerPullApiRequest& req,
        TrailerPullApiResponse& out_response,
        std::string& out_receipt_json,
        std::string& out_error) const;

    bool fetch_wallet_balance(
        const std::string& user_id,
        WalletBalanceInfo& out_balance,
        std::string& out_error) const;

    bool buy_pack(
        const BuyApiRequest& req,
        BuyApiResponse& out_response,
        std::string& out_receipt_json,
        std::string& out_error) const;

    bool redownload_pack(
        const RedownloadApiRequest& req,
        RedownloadApiResponse& out_response,
        std::string& out_receipt_json,
        std::string& out_error) const;

    bool fetch_seller_sales(
        const std::string& seller_id,
        SellerSalesApiResponse& out_sales,
        std::string& out_error) const;

    bool fetch_buyer_invoices(
        const std::string& buyer_id,
        BuyerInvoicesApiResponse& out_invoices,
        std::string& out_error) const;

    bool simulate_paddle_topup(
        const std::string& webhook_secret,
        const std::string& event_id,
        const std::string& buyer_id,
        std::int64_t amount_cents,
        std::int64_t& out_balance_cents,
        std::string& out_error) const;

    bool submit_rating(
        const CreateRatingApiRequest& req,
        CreateRatingApiResponse& out_response,
        std::string& out_error) const;

    bool submit_abuse_report(
        const CreateReportApiRequest& req,
        CreateReportApiResponse& out_response,
        std::string& out_error) const;

    bool fetch_user_messages(
        const std::string& user_id,
        UserMessagesApiResponse& out_messages,
        std::string& out_error) const;

    bool fetch_series(
        std::vector<SeriesEntry>& out_series,
        std::string& out_error,
        const std::string& viewer_user_id = {},
        const std::string& creator_id = {},
        const std::string& media_type = {}) const;

    bool create_series(
        const CreateSeriesApiRequest& req,
        CreateSeriesApiResponse& out_response,
        std::string& out_error) const;

    bool set_series_follow(
        const std::string& series_id,
        const std::string& user_id,
        bool follow,
        SeriesFollowApiResponse& out_response,
        std::string& out_error) const;

    bool fetch_notifications(
        const std::string& user_id,
        NotificationsListApiResponse& out_notifications,
        std::string& out_error,
        bool unread_only = false) const;

    bool mark_notifications_read(
        const std::string& user_id,
        const std::string& notification_id,
        MarkNotificationsReadApiResponse& out_response,
        std::string& out_error) const;

    static ParsedEndpoint parse_http_url(const std::string& url);

private:
    bool send_http(
        const std::string& method,
        const std::string& target,
        const std::string& body,
        const std::string& paddle_signature,
        int& out_status_code,
        std::string& out_response_body,
        std::string& out_error,
        const std::string& user_id_header = {}) const;

    std::string base_http_url_;
    ParsedEndpoint endpoint_;
};

} // namespace desktop
