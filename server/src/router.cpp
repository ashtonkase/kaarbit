#include "server/router.hpp"

#include "server/crypto.hpp"

#include <boost/beast/http/field.hpp>
#include <boost/beast/http/status.hpp>
#include <boost/beast/http/verb.hpp>
#include <glaze/json.hpp>
#include <sodium.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace control_plane {

namespace asio = boost::asio;
namespace http = boost::beast::http;

namespace {

std::string_view strip_query(std::string_view target) noexcept {
    const std::size_t q = target.find('?');
    return (q == std::string_view::npos) ? target : target.substr(0, q);
}

void apply_admin_cors_if_needed(const HttpRequest& req, HttpResponse& res) {
    const std::string_view path = strip_query(req.target());
    if (path == "/admin" || path.starts_with("/admin/")) {
        res.set(http::field::access_control_allow_origin, "*");
        res.set(http::field::access_control_allow_headers, "Content-Type, X-Admin-Key");
        res.set(http::field::access_control_allow_methods, "GET, POST, OPTIONS");
    }
}

template <class T>
HttpResponse make_json_response(
    http::status status,
    const HttpRequest& req,
    const T& body_obj) {
    HttpResponse res{status, req.version()};
    res.set(http::field::server, "kaarbit-control-plane/0.1");
    res.set(http::field::content_type, "application/json");
    apply_admin_cors_if_needed(req, res);
    res.keep_alive(req.keep_alive());

    std::string serialized;
    (void)glz::write_json(body_obj, serialized);
    res.body() = std::move(serialized);
    res.prepare_payload();
    return res;
}

HttpResponse make_error_response(
    http::status status,
    const HttpRequest& req,
    std::string_view code,
    std::string_view detail) {
    return make_json_response(
        status,
        req,
        ErrorResponse{
            .error = std::string(code),
            .detail = std::string(detail),
        });
}

std::string_view find_header_value(const HttpRequest& req, std::string_view name) noexcept {
    const auto it = req.find(name);
    if (it == req.end()) {
        return {};
    }
    return it->value();
}

std::string_view extract_query_param(std::string_view target, std::string_view key) noexcept {
    const std::size_t q = target.find('?');
    if (q == std::string_view::npos) {
        return {};
    }
    std::string_view query = target.substr(q + 1U);
    while (!query.empty()) {
        const std::size_t amp = query.find('&');
        const std::string_view part = (amp == std::string_view::npos) ? query : query.substr(0, amp);
        const std::size_t eq = part.find('=');
        if (eq != std::string_view::npos && part.substr(0, eq) == key) {
            return part.substr(eq + 1U);
        }
        if (amp == std::string_view::npos) {
            break;
        }
        query.remove_prefix(amp + 1U);
    }
    return {};
}

std::string url_decode(std::string_view encoded) {
    auto hex_val = [](char c) noexcept -> int {
        if (c >= '0' && c <= '9') {
            return c - '0';
        }
        if (c >= 'a' && c <= 'f') {
            return 10 + (c - 'a');
        }
        if (c >= 'A' && c <= 'F') {
            return 10 + (c - 'A');
        }
        return -1;
    };

    std::string out;
    out.reserve(encoded.size());
    for (std::size_t i = 0; i < encoded.size(); ++i) {
        const char c = encoded[i];
        if (c == '+') {
            out.push_back(' ');
        } else if (c == '%' && i + 2U < encoded.size()) {
            const int hi = hex_val(encoded[i + 1U]);
            const int lo = hex_val(encoded[i + 2U]);
            if (hi >= 0 && lo >= 0) {
                out.push_back(static_cast<char>((hi << 4) | lo));
                i += 2U;
            } else {
                out.push_back(c);
            }
        } else {
            out.push_back(c);
        }
    }
    return out;
}

std::string to_upper_ascii(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (const char c : sv) {
        out.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(c))));
    }
    return out;
}

} // namespace

Router::Router(
    const ServerConfig& config,
    LedgerDb& ledger_db,
    std::shared_ptr<PresenceService> presence,
    std::shared_ptr<BanCache> ban_cache,
    const GeoIpService& geoip,
    std::chrono::steady_clock::time_point started_at)
    : config_(config),
      ledger_db_(ledger_db),
      presence_(std::move(presence)),
      ban_cache_(std::move(ban_cache)),
      geoip_(geoip),
      started_at_(started_at) {}

bool Router::verify_admin_key(const HttpRequest& req) const noexcept {
    if (config_.admin_key.empty()) {
        return false;
    }
    const std::string_view provided = find_header_value(req, "X-Admin-Key");
    if (provided.size() != config_.admin_key.size()) {
        return false;
    }
    return sodium_memcmp(provided.data(), config_.admin_key.data(), config_.admin_key.size()) == 0;
}

asio::awaitable<HttpResponse> Router::dispatch(
    const HttpRequest& req,
    std::string_view client_ip) {
    using HandlerFn = asio::awaitable<HttpResponse> (Router::*)(const HttpRequest&);
    struct RouteEntry {
        http::verb method;
        std::string_view path;
        HandlerFn handler;
    };

    // Static zero-allocation std::string_view dispatch table.
    static constexpr std::array<RouteEntry, 22> kRoutes = {{
        {http::verb::post, "/webhook/paddle", &Router::handle_paddle_webhook},
        {http::verb::get, "/stores/online", &Router::handle_stores_online},
        {http::verb::post, "/buy", &Router::handle_buy},
        {http::verb::post, "/redownload", &Router::handle_redownload},
        {http::verb::post, "/relay/claim", &Router::handle_relay_claim},
        {http::verb::get, "/wallet/balance", &Router::handle_wallet_balance},
        {http::verb::get, "/seller/sales", &Router::handle_seller_sales},
        {http::verb::get, "/buyer/invoices", &Router::handle_buyer_invoices},
        {http::verb::post, "/packs/publish", &Router::handle_publish_pack},
        {http::verb::post, "/trailer/pull", &Router::handle_trailer_pull},
        {http::verb::post, "/ratings", &Router::handle_create_rating},
        {http::verb::post, "/reports", &Router::handle_create_report},
        {http::verb::get, "/messages", &Router::handle_get_messages},
        {http::verb::get, "/admin", &Router::handle_admin_web_ui},
        {http::verb::get, "/admin/", &Router::handle_admin_web_ui},
        {http::verb::post, "/admin/ban-user", &Router::handle_admin_ban_user},
        {http::verb::post, "/admin/unban-user", &Router::handle_admin_unban_user},
        {http::verb::post, "/admin/ban-ip", &Router::handle_admin_ban_ip},
        {http::verb::post, "/admin/unban-ip", &Router::handle_admin_unban_ip},
        {http::verb::post, "/admin/message", &Router::handle_admin_message},
        {http::verb::get, "/admin/reports", &Router::handle_admin_reports},
        {http::verb::post, "/admin/reports/resolve", &Router::handle_admin_resolve_report},
    }};
    static constexpr RouteEntry kTelemetryRoute{http::verb::get, "/admin/telemetry", &Router::handle_admin_telemetry};

    const std::string_view path = strip_query(req.target());
    const http::verb method = req.method();

    if (method == http::verb::options && (path == "/admin" || path.starts_with("/admin/"))) {
        HttpResponse preflight{http::status::no_content, req.version()};
        preflight.set(http::field::server, "kaarbit-control-plane/0.1");
        apply_admin_cors_if_needed(req, preflight);
        preflight.keep_alive(req.keep_alive());
        preflight.prepare_payload();
        co_return preflight;
    }

    const bool is_admin_api = path.starts_with("/admin/");
    const bool is_authenticated_admin = is_admin_api && verify_admin_key(req);

    // Hard Ban Gate: block banned IPs/CIDRs and X-User-Id on all non-admin-API routes.
    if (ban_cache_ && !is_authenticated_admin) {
        std::string ban_reason;
        if (!client_ip.empty() && ban_cache_->is_ip_banned(client_ip, &ban_reason)) {
            co_return make_error_response(
                http::status::forbidden,
                req,
                "ip_banned",
                ban_reason.empty() ? "IP address is banned" : ban_reason);
        }
        const std::string_view user_hdr = find_header_value(req, "X-User-Id");
        if (!user_hdr.empty() && ban_cache_->is_user_banned(user_hdr, &ban_reason)) {
            co_return make_error_response(
                http::status::forbidden,
                req,
                "user_banned",
                ban_reason.empty() ? "User account is banned" : ban_reason);
        }
    }

    if (path == kTelemetryRoute.path) {
        if (method == kTelemetryRoute.method) {
            co_return co_await (this->*(kTelemetryRoute.handler))(req);
        }
        co_return make_error_response(
            http::status::method_not_allowed,
            req,
            "method_not_allowed",
            "HTTP method is not supported for this route");
    }

    bool path_matched = false;
    for (const auto& route : kRoutes) {
        if (route.path == path) {
            if (route.method == method) {
                co_return co_await (this->*(route.handler))(req);
            }
            path_matched = true;
        }
    }

    if (path_matched) {
        co_return make_error_response(
            http::status::method_not_allowed,
            req,
            "method_not_allowed",
            "HTTP method is not supported for this route");
    }

    co_return make_error_response(
        http::status::not_found,
        req,
        "not_found",
        "Unknown endpoint");
}

asio::awaitable<HttpResponse> Router::handle_paddle_webhook(const HttpRequest& req) {
    const std::string_view sig_header = find_header_value(req, "Paddle-Signature");
    if (!verify_paddle_signature(sig_header, config_.paddle_webhook_secret, req.body())) {
        co_return make_error_response(
            http::status::unauthorized,
            req,
            "invalid_signature",
            "Paddle-Signature HMAC-SHA256 verification failed");
    }

    PaddleWebhookRequest payload{};
    const auto parse_err = glz::read<glz::opts{.error_on_unknown_keys = false}>(payload, req.body());
    if (parse_err) {
        co_return make_error_response(
            http::status::bad_request,
            req,
            "invalid_json",
            "Malformed Paddle webhook JSON body");
    }

    const std::string fx_rate =
        payload.fx_rate_ngn.empty() ? config_.default_fx_rate_ngn : payload.fx_rate_ngn;

    const auto result = co_await ledger_db_.credit_wallet_from_paddle(
        payload.event_id,
        payload.buyer_id,
        payload.amount_cents,
        fx_rate);

    if (result.status == LedgerStatus::InvalidInput) {
        co_return make_error_response(
            http::status::bad_request, req, "invalid_input", result.error_message);
    }
    if (result.status != LedgerStatus::Ok) {
        co_return make_error_response(
            http::status::internal_server_error, req, "ledger_error", result.error_message);
    }

    co_return make_json_response(
        http::status::ok,
        req,
        PaddleWebhookResponse{
            .status = "credited",
            .journal_entry_id = result.journal_entry_id,
            .buyer_id = payload.buyer_id,
            .balance_cents = result.balance_cents,
            .idempotent_replay = result.idempotent_replay,
        });
}

asio::awaitable<HttpResponse> Router::handle_stores_online(const HttpRequest& req) {
    if (!presence_) {
        co_return make_error_response(
            http::status::service_unavailable,
            req,
            "presence_unavailable",
            "Presence service not initialized");
    }

    const std::string media_type_raw = url_decode(extract_query_param(req.target(), "media_type"));
    std::string media_type_norm = to_upper_ascii(media_type_raw);
    if (media_type_norm == "ALL") {
        media_type_norm.clear();
    }
    if (!media_type_norm.empty() && media_type_norm != "MUSIC" && media_type_norm != "MOVIE") {
        co_return make_error_response(
            http::status::bad_request,
            req,
            "invalid_input",
            "media_type query parameter must be MUSIC, MOVIE, or ALL");
    }

    std::string_view q_sv = extract_query_param(req.target(), "q");
    if (q_sv.empty()) {
        q_sv = extract_query_param(req.target(), "search");
    }
    const std::string search_decoded = url_decode(q_sv);

    const std::string sort_raw = url_decode(extract_query_param(req.target(), "sort"));
    const std::string sort_norm = to_upper_ascii(sort_raw);
    if (!sort_norm.empty() &&
        sort_norm != "TOP_RATED" &&
        sort_norm != "MOST_POPULAR" &&
        sort_norm != "NEWEST") {
        co_return make_error_response(
            http::status::bad_request,
            req,
            "invalid_input",
            "sort query parameter must be top_rated, most_popular, or newest");
    }

    const std::string trusted_raw = to_upper_ascii(url_decode(extract_query_param(req.target(), "trusted_only")));
    const bool trusted_only = (trusted_raw == "1" || trusted_raw == "TRUE");

    auto result = co_await presence_->list_online_stores(media_type_norm, search_decoded);
    if (!result.ok) {
        co_return make_error_response(
            http::status::service_unavailable,
            req,
            "redis_unavailable",
            result.error_message);
    }

    if (ban_cache_) {
        result.stores.erase(
            std::remove_if(result.stores.begin(), result.stores.end(), [&](const OnlineStoreInfo& st) {
                return ban_cache_->is_user_banned(st.seller_id) ||
                       ban_cache_->is_user_banned(st.peer_id);
            }),
            result.stores.end());
    }

    if (!result.stores.empty()) {
        std::vector<std::string> seller_ids;
        seller_ids.reserve(result.stores.size());
        for (const auto& st : result.stores) {
            seller_ids.push_back(st.seller_id);
        }
        const auto reps = co_await ledger_db_.get_sellers_reputation(std::move(seller_ids));
        for (std::size_t i = 0; i < result.stores.size() && i < reps.size(); ++i) {
            result.stores[i].reputation_tag = reps[i].reputation_tag;
            result.stores[i].avg_rating = reps[i].avg_rating;
            result.stores[i].rating_count = reps[i].rating_count;
            result.stores[i].verified_sales_count = reps[i].verified_sales_count;
        }
    }

    if (trusted_only) {
        result.stores.erase(
            std::remove_if(result.stores.begin(), result.stores.end(), [](const OnlineStoreInfo& st) {
                return st.reputation_tag != "Trusted";
            }),
            result.stores.end());
    }

    if (sort_norm == "TOP_RATED") {
        std::sort(result.stores.begin(), result.stores.end(), [](const OnlineStoreInfo& a, const OnlineStoreInfo& b) {
            if (a.avg_rating != b.avg_rating) {
                return a.avg_rating > b.avg_rating;
            }
            if (a.rating_count != b.rating_count) {
                return a.rating_count > b.rating_count;
            }
            if (a.verified_sales_count != b.verified_sales_count) {
                return a.verified_sales_count > b.verified_sales_count;
            }
            return a.newest_pack_unix > b.newest_pack_unix;
        });
    } else if (sort_norm == "MOST_POPULAR") {
        std::sort(result.stores.begin(), result.stores.end(), [](const OnlineStoreInfo& a, const OnlineStoreInfo& b) {
            if (a.verified_sales_count != b.verified_sales_count) {
                return a.verified_sales_count > b.verified_sales_count;
            }
            if (a.rating_count != b.rating_count) {
                return a.rating_count > b.rating_count;
            }
            if (a.avg_rating != b.avg_rating) {
                return a.avg_rating > b.avg_rating;
            }
            return a.newest_pack_unix > b.newest_pack_unix;
        });
    } else if (sort_norm == "NEWEST") {
        std::sort(result.stores.begin(), result.stores.end(), [](const OnlineStoreInfo& a, const OnlineStoreInfo& b) {
            if (a.newest_pack_unix != b.newest_pack_unix) {
                return a.newest_pack_unix > b.newest_pack_unix;
            }
            if (a.last_heartbeat_unix != b.last_heartbeat_unix) {
                return a.last_heartbeat_unix > b.last_heartbeat_unix;
            }
            return a.avg_rating > b.avg_rating;
        });
    }

    co_return make_json_response(
        http::status::ok,
        req,
        OnlineStoresResponse{
            .stores = result.stores,
        });
}

asio::awaitable<HttpResponse> Router::handle_buy(const HttpRequest& req) {
    BuyRequest payload{};
    const auto parse_err = glz::read<glz::opts{.error_on_unknown_keys = false}>(payload, req.body());
    if (parse_err) {
        co_return make_error_response(
            http::status::bad_request,
            req,
            "invalid_json",
            "Malformed /buy JSON body");
    }

    if (ban_cache_) {
        std::string reason;
        if (ban_cache_->is_user_banned(payload.buyer_id, &reason)) {
            co_return make_error_response(
                http::status::forbidden, req, "user_banned",
                reason.empty() ? "Buyer account is banned" : reason);
        }
        if (ban_cache_->is_user_banned(payload.seller_id, &reason)) {
            co_return make_error_response(
                http::status::forbidden, req, "user_banned",
                reason.empty() ? "Seller account is banned" : reason);
        }
    }

    if (ban_cache_) {
        std::string reason;
        if (ban_cache_->is_user_banned(payload.buyer_id, &reason)) {
            co_return make_error_response(
                http::status::forbidden, req, "user_banned",
                reason.empty() ? "Buyer account is banned" : reason);
        }
        if (ban_cache_->is_user_banned(payload.seller_id, &reason)) {
            co_return make_error_response(
                http::status::forbidden, req, "user_banned",
                reason.empty() ? "Seller account is banned" : reason);
        }
    }

    const std::string fx_rate =
        payload.fx_rate_ngn.empty() ? config_.default_fx_rate_ngn : payload.fx_rate_ngn;

    std::string pack_title = payload.pack_title;
    if (pack_title.empty() && presence_) {
        if (const auto looked_up = presence_->lookup_pack_title(payload.pack_id)) {
            pack_title = *looked_up;
        }
    }

    const auto result = co_await ledger_db_.purchase_pack(
        payload.buyer_id,
        payload.seller_id,
        payload.pack_id,
        payload.amount_cents,
        fx_rate,
        pack_title);

    switch (result.status) {
        case LedgerStatus::Ok:
            if (presence_) {
                presence_->notify_purchase_confirmed(
                    "purchase",
                    result.receipt.receipt_id,
                    result.receipt.buyer_id,
                    result.receipt.seller_id,
                    result.receipt.pack_id,
                    pack_title,
                    result.receipt.amount_cents,
                    1);
            }
            co_return make_json_response(
                http::status::ok,
                req,
                BuyResponse{
                    .receipt_token = result.receipt,
                    .buyer_balance_cents = result.buyer_balance_cents,
                    .seller_payable_cents = result.seller_payable_cents,
                    .platform_fee_cents = result.platform_fee_cents,
                });
        case LedgerStatus::InvalidInput:
            co_return make_error_response(
                http::status::bad_request, req, "invalid_input", result.error_message);
        case LedgerStatus::InsufficientFunds:
            co_return make_error_response(
                http::status::payment_required, req, "insufficient_funds", result.error_message);
        default:
            co_return make_error_response(
                http::status::internal_server_error, req, "ledger_error", result.error_message);
    }
}

asio::awaitable<HttpResponse> Router::handle_redownload(const HttpRequest& req) {
    RedownloadRequest payload{};
    const auto parse_err = glz::read<glz::opts{.error_on_unknown_keys = false}>(payload, req.body());
    if (parse_err) {
        co_return make_error_response(
            http::status::bad_request,
            req,
            "invalid_json",
            "Malformed /redownload JSON body");
    }

    if (ban_cache_) {
        std::string reason;
        if (ban_cache_->is_user_banned(payload.buyer_id, &reason)) {
            co_return make_error_response(
                http::status::forbidden, req, "user_banned",
                reason.empty() ? "User account is banned" : reason);
        }
    }

    const std::string fx_rate =
        payload.fx_rate_ngn.empty() ? config_.default_fx_rate_ngn : payload.fx_rate_ngn;

    const auto result = co_await ledger_db_.redownload_pack(
        payload.buyer_id,
        payload.pack_id,
        fx_rate);

    switch (result.status) {
        case LedgerStatus::Ok:
            if (presence_) {
                presence_->notify_purchase_confirmed(
                    "redownload",
                    result.receipt.receipt_id,
                    result.receipt.buyer_id,
                    result.receipt.seller_id,
                    result.receipt.pack_id,
                    result.pack_title,
                    result.fee_cents,
                    result.download_count);
            }
            co_return make_json_response(
                http::status::ok,
                req,
                RedownloadResponse{
                    .receipt_token = result.receipt,
                    .download_count = result.download_count,
                    .remaining_free_downloads = result.remaining_free_downloads,
                    .fee_cents = result.fee_cents,
                    .buyer_balance_cents = result.buyer_balance_cents,
                    .seller_payable_cents = result.seller_payable_cents,
                    .platform_fee_cents = result.platform_fee_cents,
                });
        case LedgerStatus::InvalidInput:
            co_return make_error_response(
                http::status::bad_request, req, "invalid_input", result.error_message);
        case LedgerStatus::NotFound:
            co_return make_error_response(
                http::status::not_found, req, "receipt_not_found", result.error_message);
        case LedgerStatus::InsufficientFunds:
            co_return make_error_response(
                http::status::payment_required, req, "insufficient_funds", result.error_message);
        default:
            co_return make_error_response(
                http::status::internal_server_error, req, "ledger_error", result.error_message);
    }
}

asio::awaitable<HttpResponse> Router::handle_relay_claim(const HttpRequest& req) {
    RelayClaimRequest payload{};
    const auto parse_err = glz::read<glz::opts{.error_on_unknown_keys = false}>(payload, req.body());
    if (parse_err) {
        co_return make_error_response(
            http::status::bad_request,
            req,
            "invalid_json",
            "Malformed /relay/claim JSON body");
    }

    if (ban_cache_) {
        std::string reason;
        if (ban_cache_->is_user_banned(payload.relay_user_id, &reason)) {
            co_return make_error_response(
                http::status::forbidden, req, "user_banned",
                reason.empty() ? "Relay account is banned" : reason);
        }
    }

    const std::string fx_rate =
        payload.fx_rate_ngn.empty() ? config_.default_fx_rate_ngn : payload.fx_rate_ngn;

    const auto result = co_await ledger_db_.claim_relay_reward(
        payload.receipt_id,
        payload.relay_user_id,
        fx_rate);

    switch (result.status) {
        case LedgerStatus::Ok:
            co_return make_json_response(
                http::status::ok,
                req,
                RelayClaimResponse{
                    .receipt_id = result.receipt_id,
                    .relay_user_id = result.relay_user_id,
                    .reward_cents = result.reward_cents,
                    .relay_balance_cents = result.relay_balance_cents,
                    .idempotent_replay = result.idempotent_replay,
                });
        case LedgerStatus::InvalidInput:
            co_return make_error_response(
                http::status::bad_request, req, "invalid_input", result.error_message);
        case LedgerStatus::NotFound:
            co_return make_error_response(
                http::status::not_found, req, "receipt_not_found", result.error_message);
        case LedgerStatus::AlreadyClaimed:
            co_return make_error_response(
                http::status::conflict, req, "already_claimed", result.error_message);
        default:
            co_return make_error_response(
                http::status::internal_server_error, req, "ledger_error", result.error_message);
    }
}

asio::awaitable<HttpResponse> Router::handle_wallet_balance(const HttpRequest& req) {
    const std::string_view user_id_sv = extract_query_param(req.target(), "user_id");
    if (user_id_sv.empty() || user_id_sv.size() > 64U) {
        co_return make_error_response(
            http::status::bad_request,
            req,
            "invalid_input",
            "Missing or invalid user_id query parameter");
    }

    const std::string user_id(user_id_sv);
    if (ban_cache_) {
        std::string reason;
        if (ban_cache_->is_user_banned(user_id, &reason)) {
            co_return make_error_response(
                http::status::forbidden, req, "user_banned",
                reason.empty() ? "User account is banned" : reason);
        }
    }
    const auto wallet = co_await ledger_db_.get_account_balance("USER_WALLET_" + user_id);
    if (!wallet.ok) {
        co_return make_error_response(
            http::status::internal_server_error, req, "ledger_error", wallet.error_message);
    }

    const auto payable = co_await ledger_db_.get_account_balance("CREATOR_PAYABLE_" + user_id);
    if (!payable.ok) {
        co_return make_error_response(
            http::status::internal_server_error, req, "ledger_error", payable.error_message);
    }

    const auto relay = co_await ledger_db_.get_relay_earnings(user_id);
    if (!relay.ok) {
        co_return make_error_response(
            http::status::internal_server_error, req, "ledger_error", relay.error_message);
    }

    co_return make_json_response(
        http::status::ok,
        req,
        WalletBalanceResponse{
            .user_id = user_id,
            .wallet_balance_cents = wallet.credit_balance_cents,
            .seller_payable_cents = payable.credit_balance_cents,
            .relay_earnings_cents = relay.credit_balance_cents,
        });
}

asio::awaitable<HttpResponse> Router::handle_seller_sales(const HttpRequest& req) {
    const std::string_view seller_id_sv = extract_query_param(req.target(), "seller_id");
    if (seller_id_sv.empty() || seller_id_sv.size() > 64U || !is_valid_uuid(seller_id_sv)) {
        co_return make_error_response(
            http::status::bad_request,
            req,
            "invalid_input",
            "Missing or invalid seller_id query parameter");
    }

    const std::string seller_id(seller_id_sv);
    if (ban_cache_) {
        std::string reason;
        if (ban_cache_->is_user_banned(seller_id, &reason)) {
            co_return make_error_response(
                http::status::forbidden, req, "user_banned",
                reason.empty() ? "User account is banned" : reason);
        }
    }
    const auto result = co_await ledger_db_.get_seller_sales(seller_id);
    if (result.status == LedgerStatus::InvalidInput) {
        co_return make_error_response(
            http::status::bad_request, req, "invalid_input", result.error_message);
    }
    if (result.status != LedgerStatus::Ok) {
        co_return make_error_response(
            http::status::internal_server_error, req, "ledger_error", result.error_message);
    }

    co_return make_json_response(
        http::status::ok,
        req,
        SellerSalesResponse{
            .seller_id = seller_id,
            .total_gross_cents = result.total_gross_cents,
            .total_seller_payable_cents = result.total_seller_payable_cents,
            .sales = result.sales,
        });
}

asio::awaitable<HttpResponse> Router::handle_buyer_invoices(const HttpRequest& req) {
    const std::string_view buyer_id_sv = extract_query_param(req.target(), "buyer_id");
    if (buyer_id_sv.empty() || buyer_id_sv.size() > 64U || !is_valid_uuid(buyer_id_sv)) {
        co_return make_error_response(
            http::status::bad_request,
            req,
            "invalid_input",
            "Missing or invalid buyer_id query parameter");
    }

    const std::string buyer_id(buyer_id_sv);
    if (ban_cache_) {
        std::string reason;
        if (ban_cache_->is_user_banned(buyer_id, &reason)) {
            co_return make_error_response(
                http::status::forbidden, req, "user_banned",
                reason.empty() ? "User account is banned" : reason);
        }
    }
    const auto result = co_await ledger_db_.get_buyer_invoices(buyer_id);
    if (result.status == LedgerStatus::InvalidInput) {
        co_return make_error_response(
            http::status::bad_request, req, "invalid_input", result.error_message);
    }
    if (result.status != LedgerStatus::Ok) {
        co_return make_error_response(
            http::status::internal_server_error, req, "ledger_error", result.error_message);
    }

    co_return make_json_response(
        http::status::ok,
        req,
        BuyerInvoicesResponse{
            .buyer_id = buyer_id,
            .total_spent_cents = result.total_spent_cents,
            .invoices = result.invoices,
        });
}

asio::awaitable<HttpResponse> Router::handle_publish_pack(const HttpRequest& req) {
    PublishPackRequest payload{};
    const auto parse_err = glz::read<glz::opts{.error_on_unknown_keys = false}>(payload, req.body());
    if (parse_err) {
        co_return make_error_response(
            http::status::bad_request,
            req,
            "invalid_json",
            "Malformed /packs/publish JSON body");
    }

    if (ban_cache_) {
        std::string reason;
        if (ban_cache_->is_user_banned(payload.seller_id, &reason)) {
            co_return make_error_response(
                http::status::forbidden, req, "user_banned",
                reason.empty() ? "Seller account is banned" : reason);
        }
    }

    const auto result = co_await ledger_db_.publish_pack_listing(PublishPackInput{
        .pack_id = std::move(payload.pack_id),
        .seller_id = std::move(payload.seller_id),
        .title = std::move(payload.title),
        .artist = std::move(payload.artist),
        .media_type = std::move(payload.media_type),
        .is_trailer = payload.is_trailer,
        .trailer_pack_id = std::move(payload.trailer_pack_id),
        .price_cents = payload.price_cents,
        .cover_art_b64 = std::move(payload.cover_art_b64),
        .has_inline_trailer = payload.has_inline_trailer,
        .trailer_title = std::move(payload.trailer_title),
    });

    if (result.status == LedgerStatus::InvalidInput) {
        const std::string_view code =
            (result.error_message.find("require a trailer") != std::string::npos)
                ? "trailer_required"
                : "invalid_input";
        co_return make_error_response(
            http::status::bad_request, req, code, result.error_message);
    }
    if (result.status != LedgerStatus::Ok) {
        co_return make_error_response(
            http::status::internal_server_error, req, "ledger_error", result.error_message);
    }

    co_return make_json_response(
        http::status::ok,
        req,
        PublishPackResponse{
            .status = "published",
            .pack_id = result.pack_id,
            .media_type = result.media_type,
            .is_trailer = result.is_trailer,
            .trailer_pack_id = result.trailer_pack_id,
        });
}

asio::awaitable<HttpResponse> Router::handle_trailer_pull(const HttpRequest& req) {
    TrailerPullRequest payload{};
    const auto parse_err = glz::read<glz::opts{.error_on_unknown_keys = false}>(payload, req.body());
    if (parse_err) {
        co_return make_error_response(
            http::status::bad_request,
            req,
            "invalid_json",
            "Malformed /trailer/pull JSON body");
    }

    if (ban_cache_) {
        std::string reason;
        if (ban_cache_->is_user_banned(payload.buyer_id, &reason)) {
            co_return make_error_response(
                http::status::forbidden, req, "user_banned",
                reason.empty() ? "Buyer account is banned" : reason);
        }
        if (ban_cache_->is_user_banned(payload.seller_id, &reason)) {
            co_return make_error_response(
                http::status::forbidden, req, "user_banned",
                reason.empty() ? "Seller account is banned" : reason);
        }
    }

    const std::string fx_rate =
        payload.fx_rate_ngn.empty() ? config_.default_fx_rate_ngn : payload.fx_rate_ngn;

    std::string pack_title = payload.pack_title;
    if (pack_title.empty() && presence_) {
        if (const auto looked_up = presence_->lookup_pack_title(payload.trailer_pack_id)) {
            pack_title = *looked_up;
        }
    }

    const auto result = co_await ledger_db_.pull_trailer(
        payload.buyer_id,
        payload.seller_id,
        payload.trailer_pack_id,
        fx_rate,
        pack_title);

    switch (result.status) {
        case LedgerStatus::Ok:
            if (presence_) {
                presence_->notify_purchase_confirmed(
                    "trailer",
                    result.receipt.receipt_id,
                    result.receipt.buyer_id,
                    result.receipt.seller_id,
                    result.receipt.pack_id,
                    result.pack_title,
                    result.fee_cents,
                    result.pull_count);
            }
            co_return make_json_response(
                http::status::ok,
                req,
                TrailerPullResponse{
                    .receipt_token = result.receipt,
                    .pull_count = result.pull_count,
                    .fee_cents = result.fee_cents,
                    .buyer_balance_cents = result.buyer_balance_cents,
                    .seller_payable_cents = result.seller_payable_cents,
                    .platform_fee_cents = result.platform_fee_cents,
                });
        case LedgerStatus::InvalidInput:
            co_return make_error_response(
                http::status::bad_request, req, "invalid_input", result.error_message);
        case LedgerStatus::InsufficientFunds:
            co_return make_error_response(
                http::status::payment_required, req, "insufficient_funds", result.error_message);
        default:
            co_return make_error_response(
                http::status::internal_server_error, req, "ledger_error", result.error_message);
    }
}

asio::awaitable<HttpResponse> Router::handle_create_rating(const HttpRequest& req) {
    CreateRatingRequest payload{};
    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(payload, req.body())) {
        co_return make_error_response(
            http::status::bad_request, req, "invalid_json", "Malformed /ratings JSON body");
    }
    if (ban_cache_) {
        std::string reason;
        if (ban_cache_->is_user_banned(payload.buyer_id, &reason)) {
            co_return make_error_response(
                http::status::forbidden, req, "user_banned",
                reason.empty() ? "User account is banned" : reason);
        }
    }

    const auto result = co_await ledger_db_.create_user_rating(
        payload.receipt_id, payload.buyer_id, payload.stars, payload.comment);
    switch (result.status) {
        case LedgerStatus::Ok:
            co_return make_json_response(
                http::status::ok,
                req,
                CreateRatingResponse{
                    .status = "rated",
                    .rating_id = result.rating_id,
                    .seller_id = result.seller_id,
                    .seller_reputation = result.seller_reputation,
                });
        case LedgerStatus::InvalidInput:
            co_return make_error_response(
                http::status::bad_request, req, "invalid_input", result.error_message);
        case LedgerStatus::NotFound:
            co_return make_error_response(
                http::status::not_found, req, "receipt_not_found", result.error_message);
        case LedgerStatus::Conflict:
        case LedgerStatus::AlreadyClaimed:
            co_return make_error_response(
                http::status::conflict, req, "already_rated", result.error_message);
        default:
            co_return make_error_response(
                http::status::internal_server_error, req, "ledger_error", result.error_message);
    }
}

asio::awaitable<HttpResponse> Router::handle_create_report(const HttpRequest& req) {
    CreateReportRequest payload{};
    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(payload, req.body())) {
        co_return make_error_response(
            http::status::bad_request, req, "invalid_json", "Malformed /reports JSON body");
    }
    if (ban_cache_) {
        std::string reason;
        if (ban_cache_->is_user_banned(payload.reporter_id, &reason)) {
            co_return make_error_response(
                http::status::forbidden, req, "user_banned",
                reason.empty() ? "User account is banned" : reason);
        }
    }

    const auto result = co_await ledger_db_.create_abuse_report(
        payload.reporter_id,
        payload.target_user_id,
        payload.pack_id,
        payload.receipt_id,
        payload.category,
        payload.details);
    switch (result.status) {
        case LedgerStatus::Ok:
            co_return make_json_response(
                http::status::ok,
                req,
                CreateReportResponse{
                    .status = "submitted",
                    .report_id = result.report_id,
                });
        case LedgerStatus::InvalidInput:
            co_return make_error_response(
                http::status::bad_request, req, "invalid_input", result.error_message);
        default:
            co_return make_error_response(
                http::status::internal_server_error, req, "ledger_error", result.error_message);
    }
}

asio::awaitable<HttpResponse> Router::handle_get_messages(const HttpRequest& req) {
    const std::string_view user_id_sv = extract_query_param(req.target(), "user_id");
    if (user_id_sv.empty() || !is_valid_uuid(user_id_sv)) {
        co_return make_error_response(
            http::status::bad_request, req, "invalid_input", "Missing or invalid user_id query parameter");
    }
    const std::string user_id(user_id_sv);
    if (ban_cache_) {
        std::string reason;
        if (ban_cache_->is_user_banned(user_id, &reason)) {
            co_return make_error_response(
                http::status::forbidden, req, "user_banned",
                reason.empty() ? "User account is banned" : reason);
        }
    }

    const auto result = co_await ledger_db_.get_user_messages(user_id);
    if (result.status == LedgerStatus::InvalidInput) {
        co_return make_error_response(
            http::status::bad_request, req, "invalid_input", result.error_message);
    }
    if (result.status != LedgerStatus::Ok) {
        co_return make_error_response(
            http::status::internal_server_error, req, "ledger_error", result.error_message);
    }

    co_return make_json_response(
        http::status::ok,
        req,
        UserMessagesResponse{
            .user_id = user_id,
            .messages = result.messages,
        });
}

asio::awaitable<HttpResponse> Router::handle_admin_web_ui(const HttpRequest& req) {
    std::vector<std::filesystem::path> candidates;
    if (!config_.admin_web_html_path.empty()) {
        candidates.emplace_back(config_.admin_web_html_path);
    }
    candidates.emplace_back("tools/admin_web/index.html");
    candidates.emplace_back("../tools/admin_web/index.html");
    candidates.emplace_back("../../tools/admin_web/index.html");
#ifdef KAARBIT_SOURCE_DIR
    candidates.emplace_back(std::filesystem::path(KAARBIT_SOURCE_DIR) / "tools/admin_web/index.html");
#endif

    for (const auto& p : candidates) {
        std::error_code ec;
        if (std::filesystem::is_regular_file(p, ec)) {
            std::ifstream in(p, std::ios::binary);
            if (in) {
                std::string html((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
                HttpResponse res{http::status::ok, req.version()};
                res.set(http::field::server, "kaarbit-control-plane/0.1");
                res.set(http::field::content_type, "text/html; charset=utf-8");
                apply_admin_cors_if_needed(req, res);
                res.keep_alive(req.keep_alive());
                res.body() = std::move(html);
                res.prepare_payload();
                co_return res;
            }
        }
    }

    co_return make_error_response(
        http::status::not_found, req, "not_found", "Admin web panel HTML not found");
}

asio::awaitable<HttpResponse> Router::handle_admin_ban_user(const HttpRequest& req) {
    if (config_.admin_key.empty()) {
        co_return make_error_response(
            http::status::service_unavailable, req, "admin_disabled", "KAARBIT_ADMIN_KEY is not configured");
    }
    if (!verify_admin_key(req)) {
        co_return make_error_response(
            http::status::unauthorized, req, "unauthorized", "Invalid or missing X-Admin-Key");
    }

    AdminBanUserRequest payload{};
    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(payload, req.body())) {
        co_return make_error_response(
            http::status::bad_request, req, "invalid_json", "Malformed /admin/ban-user JSON body");
    }

    const auto result = co_await ledger_db_.ban_user(
        payload.user_id, payload.reason, payload.duration_seconds);
    if (result.status == LedgerStatus::InvalidInput) {
        co_return make_error_response(
            http::status::bad_request, req, "invalid_input", result.error_message);
    }
    if (result.status != LedgerStatus::Ok) {
        co_return make_error_response(
            http::status::internal_server_error, req, "ledger_error", result.error_message);
    }

    if (ban_cache_) {
        ban_cache_->upsert_user_ban(UserBanEntry{
            .user_id = result.target,
            .reason = payload.reason,
            .expires_at_unix = result.expires_at_unix,
            .active = true,
        });
    }
    std::size_t disconnected = 0;
    if (presence_) {
        disconnected = co_await presence_->disconnect_user(result.target, payload.reason);
    }

    co_return make_json_response(
        http::status::ok,
        req,
        AdminBanResponse{
            .status = "banned",
            .target = result.target,
            .expires_at_unix = result.expires_at_unix,
            .disconnected_sessions = disconnected,
        });
}

asio::awaitable<HttpResponse> Router::handle_admin_unban_user(const HttpRequest& req) {
    if (config_.admin_key.empty()) {
        co_return make_error_response(
            http::status::service_unavailable, req, "admin_disabled", "KAARBIT_ADMIN_KEY is not configured");
    }
    if (!verify_admin_key(req)) {
        co_return make_error_response(
            http::status::unauthorized, req, "unauthorized", "Invalid or missing X-Admin-Key");
    }

    AdminUnbanUserRequest payload{};
    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(payload, req.body())) {
        co_return make_error_response(
            http::status::bad_request, req, "invalid_json", "Malformed /admin/unban-user JSON body");
    }

    const auto result = co_await ledger_db_.unban_user(payload.user_id);
    if (result.status == LedgerStatus::InvalidInput) {
        co_return make_error_response(
            http::status::bad_request, req, "invalid_input", result.error_message);
    }
    if (result.status != LedgerStatus::Ok) {
        co_return make_error_response(
            http::status::internal_server_error, req, "ledger_error", result.error_message);
    }

    if (ban_cache_) {
        ban_cache_->remove_user_ban(result.target);
    }

    co_return make_json_response(
        http::status::ok,
        req,
        AdminBanResponse{
            .status = "unbanned",
            .target = result.target,
        });
}

asio::awaitable<HttpResponse> Router::handle_admin_ban_ip(const HttpRequest& req) {
    if (config_.admin_key.empty()) {
        co_return make_error_response(
            http::status::service_unavailable, req, "admin_disabled", "KAARBIT_ADMIN_KEY is not configured");
    }
    if (!verify_admin_key(req)) {
        co_return make_error_response(
            http::status::unauthorized, req, "unauthorized", "Invalid or missing X-Admin-Key");
    }

    AdminBanIpRequest payload{};
    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(payload, req.body())) {
        co_return make_error_response(
            http::status::bad_request, req, "invalid_json", "Malformed /admin/ban-ip JSON body");
    }

    const auto result = co_await ledger_db_.ban_ip(
        payload.network, payload.reason, payload.duration_seconds);
    if (result.status == LedgerStatus::InvalidInput) {
        co_return make_error_response(
            http::status::bad_request, req, "invalid_input", result.error_message);
    }
    if (result.status != LedgerStatus::Ok) {
        co_return make_error_response(
            http::status::internal_server_error, req, "ledger_error", result.error_message);
    }

    std::size_t disconnected = 0;
    if (ban_cache_) {
        ban_cache_->upsert_ip_ban(IpBanEntry{
            .network = result.target,
            .reason = payload.reason,
            .expires_at_unix = result.expires_at_unix,
            .active = true,
        });
        if (presence_) {
            disconnected = co_await presence_->disconnect_banned_ips(*ban_cache_, payload.reason);
        }
    }

    co_return make_json_response(
        http::status::ok,
        req,
        AdminBanResponse{
            .status = "banned",
            .target = result.target,
            .expires_at_unix = result.expires_at_unix,
            .disconnected_sessions = disconnected,
        });
}

asio::awaitable<HttpResponse> Router::handle_admin_unban_ip(const HttpRequest& req) {
    if (config_.admin_key.empty()) {
        co_return make_error_response(
            http::status::service_unavailable, req, "admin_disabled", "KAARBIT_ADMIN_KEY is not configured");
    }
    if (!verify_admin_key(req)) {
        co_return make_error_response(
            http::status::unauthorized, req, "unauthorized", "Invalid or missing X-Admin-Key");
    }

    AdminUnbanIpRequest payload{};
    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(payload, req.body())) {
        co_return make_error_response(
            http::status::bad_request, req, "invalid_json", "Malformed /admin/unban-ip JSON body");
    }

    const auto result = co_await ledger_db_.unban_ip(payload.network);
    if (result.status == LedgerStatus::InvalidInput) {
        co_return make_error_response(
            http::status::bad_request, req, "invalid_input", result.error_message);
    }
    if (result.status != LedgerStatus::Ok) {
        co_return make_error_response(
            http::status::internal_server_error, req, "ledger_error", result.error_message);
    }

    if (ban_cache_) {
        ban_cache_->remove_ip_ban(result.target);
    }

    co_return make_json_response(
        http::status::ok,
        req,
        AdminBanResponse{
            .status = "unbanned",
            .target = result.target,
        });
}

asio::awaitable<HttpResponse> Router::handle_admin_message(const HttpRequest& req) {
    if (config_.admin_key.empty()) {
        co_return make_error_response(
            http::status::service_unavailable, req, "admin_disabled", "KAARBIT_ADMIN_KEY is not configured");
    }
    if (!verify_admin_key(req)) {
        co_return make_error_response(
            http::status::unauthorized, req, "unauthorized", "Invalid or missing X-Admin-Key");
    }

    AdminSendMessageRequest payload{};
    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(payload, req.body())) {
        co_return make_error_response(
            http::status::bad_request, req, "invalid_json", "Malformed /admin/message JSON body");
    }

    const auto result = co_await ledger_db_.create_admin_message(
        payload.target_user_id, payload.title, payload.body);
    if (result.status == LedgerStatus::InvalidInput) {
        co_return make_error_response(
            http::status::bad_request, req, "invalid_input", result.error_message);
    }
    if (result.status != LedgerStatus::Ok) {
        co_return make_error_response(
            http::status::internal_server_error, req, "ledger_error", result.error_message);
    }

    std::size_t delivered = 0;
    if (presence_) {
        delivered = presence_->push_admin_message(
            result.message.id,
            result.message.target_user_id,
            result.message.title,
            result.message.body,
            result.message.created_at_utc);
    }

    co_return make_json_response(
        http::status::ok,
        req,
        AdminSendMessageResponse{
            .status = "sent",
            .message = result.message,
            .delivered_live_sessions = delivered,
        });
}

asio::awaitable<HttpResponse> Router::handle_admin_reports(const HttpRequest& req) {
    if (config_.admin_key.empty()) {
        co_return make_error_response(
            http::status::service_unavailable, req, "admin_disabled", "KAARBIT_ADMIN_KEY is not configured");
    }
    if (!verify_admin_key(req)) {
        co_return make_error_response(
            http::status::unauthorized, req, "unauthorized", "Invalid or missing X-Admin-Key");
    }

    const std::string status_filter = url_decode(extract_query_param(req.target(), "status"));
    const auto result = co_await ledger_db_.list_abuse_reports(status_filter);
    if (result.status == LedgerStatus::InvalidInput) {
        co_return make_error_response(
            http::status::bad_request, req, "invalid_input", result.error_message);
    }
    if (result.status != LedgerStatus::Ok) {
        co_return make_error_response(
            http::status::internal_server_error, req, "ledger_error", result.error_message);
    }

    co_return make_json_response(
        http::status::ok,
        req,
        AdminReportsResponse{
            .reports = result.reports,
        });
}

asio::awaitable<HttpResponse> Router::handle_admin_resolve_report(const HttpRequest& req) {
    if (config_.admin_key.empty()) {
        co_return make_error_response(
            http::status::service_unavailable, req, "admin_disabled", "KAARBIT_ADMIN_KEY is not configured");
    }
    if (!verify_admin_key(req)) {
        co_return make_error_response(
            http::status::unauthorized, req, "unauthorized", "Invalid or missing X-Admin-Key");
    }

    AdminResolveReportRequest payload{};
    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(payload, req.body())) {
        co_return make_error_response(
            http::status::bad_request, req, "invalid_json", "Malformed /admin/reports/resolve JSON body");
    }

    const auto result = co_await ledger_db_.resolve_abuse_report(
        payload.report_id, payload.status, payload.resolution_note);
    switch (result.status) {
        case LedgerStatus::Ok:
            co_return make_json_response(
                http::status::ok,
                req,
                AdminResolveReportResponse{
                    .status = "updated",
                    .report_id = result.report_id,
                    .resolved_status = result.resolved_status,
                });
        case LedgerStatus::InvalidInput:
            co_return make_error_response(
                http::status::bad_request, req, "invalid_input", result.error_message);
        case LedgerStatus::NotFound:
            co_return make_error_response(
                http::status::not_found, req, "not_found", result.error_message);
        default:
            co_return make_error_response(
                http::status::internal_server_error, req, "ledger_error", result.error_message);
    }
}

asio::awaitable<HttpResponse> Router::handle_admin_telemetry(const HttpRequest& req) {
    if (config_.admin_key.empty()) {
        co_return make_error_response(
            http::status::service_unavailable, req, "admin_disabled", "KAARBIT_ADMIN_KEY is not configured");
    }
    if (!verify_admin_key(req)) {
        co_return make_error_response(
            http::status::unauthorized, req, "unauthorized", "Invalid or missing X-Admin-Key");
    }

    const auto db_stats = co_await ledger_db_.get_telemetry_stats();
    const std::string redis_status = presence_
        ? co_await presence_->check_redis_status()
        : std::string("unavailable");
    const NodeTelemetrySnapshot node_snap = presence_
        ? presence_->collect_node_telemetry(geoip_)
        : NodeTelemetrySnapshot{};

    const auto uptime = std::chrono::duration_cast<std::chrono::seconds>(
                            std::chrono::steady_clock::now() - started_at_)
                            .count();

    co_return make_json_response(
        http::status::ok,
        req,
        AdminTelemetryResponse{
            .status = "ok",
            .uptime_seconds = uptime,
            .pg_ok = db_stats.pg_ok,
            .pg_ping_ms = db_stats.pg_ping_ms,
            .redis_status = redis_status,
            .active_ws_connections = node_snap.active_ws_connections,
            .active_nodes = node_snap.active_nodes,
            .active_sellers = node_snap.active_sellers,
            .active_buyers = node_snap.active_buyers,
            .active_relays = node_snap.active_relays,
            .online_stores_count = node_snap.online_stores_count,
            .serializable_retry_count = ledger_db_.serializable_retry_count(),
            .geoip_loaded = geoip_.is_loaded(),
            .regional_breakdown = node_snap.regional_breakdown,
            .volume_24h_cents = db_stats.volume_24h_cents,
            .revenue_24h_cents = db_stats.revenue_24h_cents,
            .volume_all_time_cents = db_stats.volume_all_time_cents,
            .revenue_all_time_cents = db_stats.revenue_all_time_cents,
            .open_reports_count = db_stats.open_reports_count,
            .active_user_bans_count = db_stats.active_user_bans.size(),
            .active_ip_bans_count = db_stats.active_ip_bans.size(),
            .active_user_bans = db_stats.active_user_bans,
            .active_ip_bans = db_stats.active_ip_bans,
        });
}

} // namespace control_plane
