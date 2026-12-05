#pragma once

#include "server/config.hpp"
#include "server/crypto.hpp"
#include "server/ledger_db.hpp"
#include "server/ws_presence.hpp"

#include <boost/asio/awaitable.hpp>
#include <boost/beast/http/message.hpp>
#include <boost/beast/http/string_body.hpp>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace control_plane {

using HttpRequest = boost::beast::http::request<boost::beast::http::string_body>;
using HttpResponse = boost::beast::http::response<boost::beast::http::string_body>;

// Glaze-serializable API payloads (strictly integer cents; zero floats).
struct ErrorResponse {
    std::string error;
    std::string detail;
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

struct OnlineStoresResponse {
    std::vector<OnlineStoreInfo> stores;
};

struct BuyRequest {
    std::string buyer_id;
    std::string seller_id;
    std::string pack_id;
    std::int64_t amount_cents{0};
    std::string fx_rate_ngn;
    std::string pack_title;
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
    std::string cover_art_b64;
    bool has_inline_trailer{false};
    std::string trailer_title;
};

struct PublishPackResponse {
    std::string status;
    std::string pack_id;
    std::string media_type;
    bool is_trailer{false};
    std::string trailer_pack_id;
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

class Router {
public:
    Router(
        const ServerConfig& config,
        LedgerDb& ledger_db,
        std::shared_ptr<PresenceService> presence);

    boost::asio::awaitable<HttpResponse> dispatch(const HttpRequest& req);

private:
    boost::asio::awaitable<HttpResponse> handle_paddle_webhook(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_stores_online(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_buy(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_redownload(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_relay_claim(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_wallet_balance(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_seller_sales(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_buyer_invoices(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_publish_pack(const HttpRequest& req);
    boost::asio::awaitable<HttpResponse> handle_trailer_pull(const HttpRequest& req);

    const ServerConfig& config_;
    LedgerDb& ledger_db_;
    std::shared_ptr<PresenceService> presence_;
};

} // namespace control_plane
