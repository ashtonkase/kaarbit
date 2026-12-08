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
#include <charconv>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace control_plane {

namespace asio = boost::asio;
namespace http = boost::beast::http;

namespace {

std::string get_env_or_empty(const char* name) {
#if defined(_MSC_VER)
    char* raw = nullptr;
    std::size_t len = 0;
    if (_dupenv_s(&raw, &len, name) == 0 && raw != nullptr) {
        std::string value(raw);
        std::free(raw);
        return value;
    }
    return {};
#else
    if (const char* raw = std::getenv(name); raw != nullptr) {
        return std::string(raw);
    }
    return {};
#endif
}

std::string_view strip_query(std::string_view target) noexcept {
    const std::size_t q = target.find('?');
    return (q == std::string_view::npos) ? target : target.substr(0, q);
}

template <class T>
HttpResponse make_json_response(
    http::status status,
    const HttpRequest& req,
    const T& body_obj) {
    HttpResponse res{status, req.version()};
    res.set(http::field::server, "kaarbit-control-plane/0.1");
    res.set(http::field::content_type, "application/json");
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

HttpResponse make_session_invalidated_response(
    const HttpRequest& req,
    std::string_view reason = "user_not_found",
    std::string_view detail = "Session invalidated: user no longer exists") {
    return make_json_response(
        http::status::unauthorized,
        req,
        SessionInvalidatedResponse{
            .error = "session_invalidated",
            .reason = std::string(reason),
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

std::string to_lower_ascii(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (const char c : sv) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return out;
}

std::string_view trim_ascii(std::string_view sv) noexcept {
    while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t' || sv.front() == '\r' || sv.front() == '\n')) {
        sv.remove_prefix(1);
    }
    while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t' || sv.back() == '\r' || sv.back() == '\n')) {
        sv.remove_suffix(1);
    }
    return sv;
}

std::optional<std::int64_t> parse_fx_rate_scaled_1e4(std::string_view text) noexcept {
    const std::string_view s = trim_ascii(text);
    if (s.empty() || s.size() > 24U) {
        return std::nullopt;
    }

    std::int64_t int_part = 0;
    std::int64_t frac_part = 0;
    int frac_digits = 0;
    bool seen_dot = false;
    bool seen_digit = false;

    for (const char c : s) {
        if (c >= '0' && c <= '9') {
            seen_digit = true;
            const std::int64_t digit = static_cast<std::int64_t>(c - '0');
            if (!seen_dot) {
                if (int_part > (std::numeric_limits<std::int64_t>::max() / 100000LL)) {
                    return std::nullopt;
                }
                int_part = (int_part * 10LL) + digit;
            } else if (frac_digits < 4) {
                frac_part = (frac_part * 10LL) + digit;
                ++frac_digits;
            }
        } else if (c == '.' && !seen_dot) {
            seen_dot = true;
        } else {
            return std::nullopt;
        }
    }

    if (!seen_digit) {
        return std::nullopt;
    }
    while (frac_digits < 4) {
        frac_part *= 10LL;
        ++frac_digits;
    }
    const std::int64_t scaled = (int_part * 10000LL) + frac_part;
    return (scaled > 0LL) ? std::optional<std::int64_t>{scaled} : std::nullopt;
}

std::int64_t usd_cents_to_ngn_kobo(std::int64_t usd_cents, std::int64_t fx_scaled_1e4) noexcept {
    const std::int64_t q = usd_cents / 10000LL;
    const std::int64_t r = usd_cents % 10000LL;
    const std::int64_t rem_prod = r * fx_scaled_1e4;
    const std::int64_t rem_kobo =
        (rem_prod >= 0LL) ? ((rem_prod + 5000LL) / 10000LL) : ((rem_prod - 5000LL) / 10000LL);
    return (q * fx_scaled_1e4) + rem_kobo;
}

std::int64_t ngn_kobo_to_usd_cents(std::int64_t ngn_kobo, std::int64_t fx_scaled_1e4) noexcept {
    if (ngn_kobo <= 0LL || fx_scaled_1e4 <= 0LL) {
        return 0LL;
    }
    const std::int64_t q = ngn_kobo / fx_scaled_1e4;
    const std::int64_t r = ngn_kobo % fx_scaled_1e4;
    const std::int64_t rem_cents = ((r * 10000LL) + (fx_scaled_1e4 / 2LL)) / fx_scaled_1e4;
    return (q * 10000LL) + rem_cents;
}

std::string format_minor_commas(std::int64_t minor_units) {
    const bool neg = minor_units < 0LL;
    const std::uint64_t abs_val = neg
        ? (static_cast<std::uint64_t>(-(minor_units + 1LL)) + 1ULL)
        : static_cast<std::uint64_t>(minor_units);
    const std::string major = std::to_string(abs_val / 100ULL);
    const std::uint64_t minor = abs_val % 100ULL;

    std::string out;
    out.reserve(major.size() + 8U);
    if (neg) {
        out.push_back('-');
    }
    for (std::size_t i = 0; i < major.size(); ++i) {
        if (i > 0U && ((major.size() - i) % 3U) == 0U) {
            out.push_back(',');
        }
        out.push_back(major[i]);
    }
    out.push_back('.');
    if (minor < 10ULL) {
        out.push_back('0');
    }
    out.append(std::to_string(minor));
    return out;
}

std::string html_escape(std::string_view sv) {
    std::string out;
    out.reserve(sv.size() + 8U);
    for (const char c : sv) {
        switch (c) {
            case '&': out.append("&amp;"); break;
            case '<': out.append("&lt;"); break;
            case '>': out.append("&gt;"); break;
            case '"': out.append("&quot;"); break;
            case '\'': out.append("&#39;"); break;
            default: out.push_back(c); break;
        }
    }
    return out;
}

std::string js_string_escape(std::string_view sv) {
    std::string out;
    out.reserve(sv.size() + 8U);
    for (const char c : sv) {
        switch (c) {
            case '\\': out.append("\\\\"); break;
            case '\'': out.append("\\'"); break;
            case '"': out.append("\\\""); break;
            case '<': out.append("\\u003c"); break;
            case '>': out.append("\\u003e"); break;
            case '&': out.append("\\u0026"); break;
            case '\n': out.append("\\n"); break;
            case '\r': out.append("\\r"); break;
            default: out.push_back(c); break;
        }
    }
    return out;
}

std::vector<std::string> extract_all_tag_filters(std::string_view target) {
    std::vector<std::string> tags;
    std::vector<std::string> seen_lower;
    const std::size_t q = target.find('?');
    if (q == std::string_view::npos) {
        return tags;
    }

    auto add_tag = [&](std::string_view raw_sv) {
        const std::string decoded = url_decode(raw_sv);
        const std::string_view trimmed = trim_ascii(decoded);
        if (trimmed.empty()) {
            return;
        }
        const std::string lower = to_lower_ascii(trimmed);
        if (std::find(seen_lower.begin(), seen_lower.end(), lower) == seen_lower.end()) {
            seen_lower.push_back(lower);
            tags.emplace_back(trimmed);
        }
    };

    std::string_view query = target.substr(q + 1U);
    while (!query.empty()) {
        const std::size_t amp = query.find('&');
        const std::string_view part = (amp == std::string_view::npos) ? query : query.substr(0, amp);
        const std::size_t eq = part.find('=');
        if (eq != std::string_view::npos) {
            const std::string_view k = part.substr(0, eq);
            std::string_view v = part.substr(eq + 1U);
            if (k == "tag" || k == "tags") {
                while (!v.empty()) {
                    const std::size_t comma = v.find(',');
                    const std::string_view token = (comma == std::string_view::npos) ? v : v.substr(0, comma);
                    add_tag(token);
                    if (comma == std::string_view::npos) {
                        break;
                    }
                    v.remove_prefix(comma + 1U);
                }
            }
        }
        if (amp == std::string_view::npos) {
            break;
        }
        query.remove_prefix(amp + 1U);
    }
    return tags;
}

bool pack_matches_all_tags(
    const std::vector<std::string>& pack_tags,
    const std::vector<std::string>& required_tags) {
    for (const auto& req_t : required_tags) {
        const std::string req_lower = to_lower_ascii(req_t);
        bool found = false;
        for (const auto& pt : pack_tags) {
            if (to_lower_ascii(pt) == req_lower) {
                found = true;
                break;
            }
        }
        if (!found) {
            return false;
        }
    }
    return true;
}

std::string extract_request_user_id(
    const HttpRequest& req,
    std::string_view body_user_id = {}) {
    const std::string_view body_trimmed = trim_ascii(body_user_id);
    if (!body_trimmed.empty()) {
        return std::string(body_trimmed);
    }
    const std::string q_uid = url_decode(extract_query_param(req.target(), "user_id"));
    if (!trim_ascii(q_uid).empty()) {
        return std::string(trim_ascii(q_uid));
    }
    const std::string q_bid = url_decode(extract_query_param(req.target(), "buyer_id"));
    if (!trim_ascii(q_bid).empty()) {
        return std::string(trim_ascii(q_bid));
    }
    const std::string_view hdr_uid = trim_ascii(find_header_value(req, "X-User-Id"));
    if (!hdr_uid.empty()) {
        return std::string(hdr_uid);
    }
    const std::string_view auth = trim_ascii(find_header_value(req, "Authorization"));
    if (auth.size() > 7U && to_lower_ascii(auth.substr(0, 7)) == "bearer ") {
        const std::string_view token = trim_ascii(auth.substr(7));
        if (!token.empty()) {
            return std::string(token);
        }
    }
    return {};
}

} // namespace

Router::Router(
    const ServerConfig& config,
    LedgerDb& ledger_db,
    std::shared_ptr<PresenceService> presence,
    std::shared_ptr<BanCache> ban_cache,
    const GeoIpService& geoip,
    std::chrono::steady_clock::time_point started_at,
    MilestoneService* milestone_service,
    PayoutEngine* payout_engine)
    : config_(config),
      ledger_db_(ledger_db),
      presence_(std::move(presence)),
      ban_cache_(std::move(ban_cache)),
      geoip_(geoip),
      started_at_(started_at),
      milestone_service_(milestone_service),
      payout_engine_(payout_engine) {
    if (!config_.cors_origin.empty()) {
        cors_origin_ = config_.cors_origin;
    } else {
        std::string env_origin = get_env_or_empty("KAARBIT_CORS_ORIGIN");
        cors_origin_ = env_origin.empty() ? std::string("*") : std::move(env_origin);
    }
}

void Router::apply_cors_headers(HttpResponse& res) const {
    res.set(http::field::access_control_allow_origin, cors_origin_);
    res.set(http::field::access_control_allow_methods, "GET, POST, PUT, DELETE, OPTIONS");
    res.set(http::field::access_control_allow_headers, "Content-Type, Authorization, X-Admin-Key, X-User-Id");
    if (cors_origin_ != "*") {
        res.set(http::field::vary, "Origin");
    }
}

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
    HttpResponse res = co_await dispatch_impl(req, client_ip);
    apply_cors_headers(res);
    co_return res;
}

asio::awaitable<HttpResponse> Router::dispatch_impl(
    const HttpRequest& req,
    std::string_view client_ip) {
    using HandlerFn = asio::awaitable<HttpResponse> (Router::*)(const HttpRequest&);
    struct RouteEntry {
        http::verb method;
        std::string_view path;
        HandlerFn handler;
    };

    // Static zero-allocation std::string_view dispatch table.
    static constexpr std::array<RouteEntry, 59> kRoutes = {{
        {http::verb::get, "/", &Router::handle_store_web_ui},
        {http::verb::get, "/store", &Router::handle_store_web_ui},
        {http::verb::get, "/store/", &Router::handle_store_web_ui},
        {http::verb::get, "/kaarbit-icon.png", &Router::handle_brand_icon},
        {http::verb::get, "/api/config/public", &Router::handle_public_config},
        {http::verb::post, "/auth/register", &Router::handle_register_user},
        {http::verb::post, "/users/register", &Router::handle_register_user},
        {http::verb::get, "/me", &Router::handle_get_me},
        {http::verb::post, "/stores/open", &Router::handle_store_open},
        {http::verb::post, "/stores/close", &Router::handle_store_close},
        {http::verb::post, "/webhook/paddle", &Router::handle_paddle_webhook},
        {http::verb::post, "/webhook/paystack", &Router::handle_paystack_webhook},
        {http::verb::post, "/webhooks/paystack", &Router::handle_paystack_webhook},
        {http::verb::post, "/internal/paystack/approve-transfer", &Router::handle_paystack_approve_transfer},
        {http::verb::post, "/wishlist", &Router::handle_add_wishlist},
        {http::verb::delete_, "/wishlist", &Router::handle_remove_wishlist},
        {http::verb::get, "/wishlist", &Router::handle_list_wishlist},
        {http::verb::post, "/spotlight/preview-complete", &Router::handle_spotlight_preview_complete},
        {http::verb::post, "/spotlight/signal", &Router::handle_spotlight_preview_complete},
        {http::verb::get, "/spotlight", &Router::handle_get_spotlight},
        {http::verb::get, "/creator/spotlight-status", &Router::handle_creator_spotlight_status},
        {http::verb::get, "/creator/milestones/uncelebrated", &Router::handle_get_uncelebrated_milestones},
        {http::verb::post, "/payouts/bank-account", &Router::handle_verify_bank_account},
        {http::verb::get, "/payouts/bank-account", &Router::handle_get_bank_account},
        {http::verb::post, "/payouts/request", &Router::handle_queue_payout},
        {http::verb::get, "/payouts", &Router::handle_list_payouts},
        {http::verb::get, "/checkout/paystack", &Router::handle_paystack_checkout},
        {http::verb::get, "/stores/online", &Router::handle_stores_online},
        {http::verb::get, "/stores/live", &Router::handle_stores_live},
        {http::verb::get, "/stores/discovery", &Router::handle_stores_discovery},
        {http::verb::get, "/catalog", &Router::handle_stores_discovery},
        {http::verb::get, "/buyer/owned", &Router::handle_buyer_owned},
        {http::verb::get, "/library", &Router::handle_get_library},
        {http::verb::get, "/packs", &Router::handle_list_packs},
        {http::verb::post, "/packs", &Router::handle_publish_pack},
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
        {http::verb::post, "/series", &Router::handle_create_series},
        {http::verb::get, "/series", &Router::handle_list_series},
        {http::verb::get, "/notifications", &Router::handle_get_notifications},
        {http::verb::post, "/notifications/read", &Router::handle_mark_notifications_read},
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

    if (method == http::verb::options) {
        HttpResponse preflight{http::status::no_content, req.version()};
        preflight.set(http::field::server, "kaarbit-control-plane/0.1");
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

    if (path.starts_with("/series/")) {
        const std::string_view rest = path.substr(std::string_view("/series/").size());
        const std::size_t slash = rest.find('/');
        if (slash != std::string_view::npos) {
            const std::string_view series_id = rest.substr(0, slash);
            const std::string_view action = rest.substr(slash + 1U);
            if (!series_id.empty() && (action == "follow" || action == "unfollow")) {
                if (method == http::verb::post) {
                    co_return co_await handle_series_follow(req, series_id, action == "follow");
                }
                co_return make_error_response(
                    http::status::method_not_allowed,
                    req,
                    "method_not_allowed",
                    "HTTP method is not supported for this route");
            }
        }
    }

    if (path.starts_with("/library/")) {
        const std::string_view rest = path.substr(std::string_view("/library/").size());
        const std::size_t slash = rest.find('/');
        if (slash != std::string_view::npos) {
            const std::string_view pack_id = rest.substr(0, slash);
            const std::string_view action = rest.substr(slash + 1U);
            if (!pack_id.empty() && (action == "delete" || action == "restore")) {
                if (method == http::verb::post) {
                    co_return co_await handle_library_archive_mutation(req, pack_id, action == "delete");
                }
                co_return make_error_response(
                    http::status::method_not_allowed,
                    req,
                    "method_not_allowed",
                    "HTTP method is not supported for this route");
            }
        }
    }

    if (path.starts_with("/packs/")) {
        const std::string_view rest = path.substr(std::string_view("/packs/").size());
        const std::size_t slash = rest.find('/');
        if (slash == std::string_view::npos && !rest.empty() && rest != "publish") {
            if (method == http::verb::put) {
                co_return co_await handle_update_pack(req, rest);
            }
            co_return make_error_response(
                http::status::method_not_allowed,
                req,
                "method_not_allowed",
                "HTTP method is not supported for this route");
        }
        if (slash != std::string_view::npos) {
            const std::string_view pack_id = rest.substr(0, slash);
            const std::string_view action = rest.substr(slash + 1U);
            if (!pack_id.empty() && action == "unmount") {
                if (method == http::verb::post) {
                    co_return co_await handle_unmount_pack(req, pack_id);
                }
                co_return make_error_response(
                    http::status::method_not_allowed,
                    req,
                    "method_not_allowed",
                    "HTTP method is not supported for this route");
            }
        }
    }

    if (path.starts_with("/stores/")) {
        const std::string_view rest = path.substr(std::string_view("/stores/").size());
        const std::size_t slash = rest.find('/');
        if (slash == std::string_view::npos && !rest.empty()) {
            if (method == http::verb::get) {
                co_return co_await handle_store_packs(req, rest);
            }
            co_return make_error_response(
                http::status::method_not_allowed,
                req,
                "method_not_allowed",
                "HTTP method is not supported for this route");
        }
        if (slash != std::string_view::npos) {
            const std::string_view store_or_seller = rest.substr(0, slash);
            const std::string_view action = rest.substr(slash + 1U);
            if (!store_or_seller.empty() && action == "packs") {
                if (method == http::verb::get) {
                    co_return co_await handle_store_packs(req, store_or_seller);
                }
                co_return make_error_response(
                    http::status::method_not_allowed,
                    req,
                    "method_not_allowed",
                    "HTTP method is not supported for this route");
            }
        }
    }

    if (path.starts_with("/spotlight/hosted/")) {
        const std::string_view pack_id = path.substr(std::string_view("/spotlight/hosted/").size());
        if (!pack_id.empty()) {
            if (method == http::verb::get) {
                co_return co_await handle_get_hosted_spotlight(req, pack_id);
            }
            co_return make_error_response(
                http::status::method_not_allowed,
                req,
                "method_not_allowed",
                "HTTP method is not supported for this route");
        }
    }

    if (path.starts_with("/creator/milestones/")) {
        const std::string_view rest = path.substr(std::string_view("/creator/milestones/").size());
        const std::size_t slash = rest.find('/');
        if (slash != std::string_view::npos) {
            const std::string_view milestone_id = rest.substr(0, slash);
            const std::string_view action = rest.substr(slash + 1U);
            if (!milestone_id.empty() && action == "celebrate") {
                if (method == http::verb::post) {
                    co_return co_await handle_celebrate_milestone(req, milestone_id);
                }
                co_return make_error_response(
                    http::status::method_not_allowed,
                    req,
                    "method_not_allowed",
                    "HTTP method is not supported for this route");
            }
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

asio::awaitable<std::optional<HttpResponse>> Router::require_valid_user_session(
    const HttpRequest& req,
    const std::string& user_id) {
    if (user_id.empty()) {
        co_return make_error_response(
            http::status::unauthorized,
            req,
            "unauthorized",
            "Authentication required (provide X-User-Id or Authorization Bearer)");
    }
    if (!is_valid_uuid(user_id)) {
        co_return make_error_response(
            http::status::bad_request,
            req,
            "invalid_input",
            "user_id must be a valid UUID");
    }
    const auto chk = co_await ledger_db_.user_exists(user_id);
    if (!chk.ok) {
        co_return make_error_response(
            http::status::internal_server_error,
            req,
            "ledger_error",
            chk.error_message);
    }
    if (!chk.exists) {
        co_return make_session_invalidated_response(req);
    }
    co_return std::nullopt;
}

asio::awaitable<HttpResponse> Router::handle_register_user(const HttpRequest& req) {
    RegisterUserRequest payload{};
    if (!req.body().empty()) {
        if (glz::read<glz::opts{.error_on_unknown_keys = false}>(payload, req.body())) {
            co_return make_error_response(
                http::status::bad_request,
                req,
                "invalid_json",
                "Malformed /auth/register JSON body");
        }
    }
    if (payload.user_id.empty()) {
        payload.user_id = extract_request_user_id(req);
    }
    const auto result = co_await ledger_db_.register_user(
        std::move(payload.user_id),
        std::move(payload.display_name),
        std::move(payload.email));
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
        RegisterUserResponse{
            .status = "ok",
            .user_id = result.user.id,
            .token = result.user.id,
            .display_name = result.user.display_name,
            .email = result.user.email,
        });
}

asio::awaitable<HttpResponse> Router::handle_get_me(const HttpRequest& req) {
    const std::string user_id = extract_request_user_id(req);
    if (user_id.empty()) {
        co_return make_error_response(
            http::status::unauthorized,
            req,
            "unauthorized",
            "Authentication required (provide X-User-Id or Authorization Bearer)");
    }
    if (!is_valid_uuid(user_id)) {
        co_return make_error_response(
            http::status::bad_request, req, "invalid_input", "Invalid user_id UUID");
    }
    if (ban_cache_) {
        std::string reason;
        if (ban_cache_->is_user_banned(user_id, &reason)) {
            co_return make_error_response(
                http::status::forbidden,
                req,
                "user_banned",
                reason.empty() ? "User account is banned" : reason);
        }
    }
    const auto result = co_await ledger_db_.get_user(user_id);
    if (result.status == LedgerStatus::SessionInvalidated) {
        co_return make_session_invalidated_response(req);
    }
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
        MeResponse{
            .user_id = result.user.id,
            .display_name = result.user.display_name,
            .email = result.user.email,
            .created_at_utc = result.user.created_at_utc,
        });
}

asio::awaitable<HttpResponse> Router::handle_store_open(const HttpRequest& req) {
    StoreOpenHttpRequest payload{};
    if (!req.body().empty()) {
        if (glz::read<glz::opts{.error_on_unknown_keys = false}>(payload, req.body())) {
            co_return make_error_response(
                http::status::bad_request,
                req,
                "invalid_json",
                "Malformed /stores/open JSON body");
        }
    }
    const std::string body_uid = !payload.seller_id.empty()
        ? payload.seller_id
        : (!payload.user_id.empty() ? payload.user_id : payload.store_id);
    const std::string seller_id = extract_request_user_id(req, body_uid);
    if (auto err_res = co_await require_valid_user_session(req, seller_id)) {
        co_return std::move(*err_res);
    }
    if (ban_cache_) {
        std::string reason;
        if (ban_cache_->is_user_banned(seller_id, &reason)) {
            co_return make_error_response(
                http::status::forbidden,
                req,
                "user_banned",
                reason.empty() ? "Seller account is banned" : reason);
        }
    }
    if (!presence_) {
        co_return make_error_response(
            http::status::service_unavailable,
            req,
            "presence_unavailable",
            "Presence service not initialized");
    }

    const std::string store_id = payload.store_id.empty() ? seller_id : payload.store_id;
    const std::string peer_id = payload.peer_id.empty() ? seller_id : payload.peer_id;
    std::string store_name = payload.store_name;
    if (store_name.empty()) {
        const auto user_res = co_await ledger_db_.get_user(seller_id);
        if (user_res.status == LedgerStatus::Ok && !user_res.user.display_name.empty()) {
            store_name = user_res.user.display_name;
        }
    }

    (void)co_await presence_->refresh_store_heartbeat(
        store_id, seller_id, peer_id, store_name, payload.store_icon_b64);

    // Announce all mounted PostgreSQL packs for this seller so live discovery & WS listeners update immediately.
    const auto db_packs = co_await ledger_db_.list_mounted_packs_for_sellers({seller_id});
    if (db_packs.status == LedgerStatus::Ok) {
        const auto now_unix = std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        for (const auto& pk : db_packs.packs) {
            presence_->announce_pack(
                pk.pack_id,
                peer_id,
                "seller",
                OnlinePackInfo{
                    .pack_id = pk.pack_id,
                    .seller_id = seller_id,
                    .title = pk.title,
                    .artist = pk.artist,
                    .media_type = pk.media_type,
                    .is_trailer = pk.is_trailer,
                    .trailer_pack_id = pk.trailer_pack_id,
                    .cover_art_b64 = pk.cover_art_b64,
                    .price_cents = pk.price_cents,
                    .description = pk.description,
                    .preview_track_rel_path = pk.preview_track_rel_path,
                    .file_name = pk.file_name,
                    .file_count = pk.file_count > 0U ? pk.file_count : 1U,
                    .track_names = pk.track_names,
                    .tags = pk.tags,
                    .announced_at_unix = pk.created_at_unix > 0 ? pk.created_at_unix : now_unix,
                    .seeder_online = true,
                    .series_id = pk.series_id,
                    .series_title = pk.series_title,
                    .episode_number = pk.episode_number,
                },
                seller_id,
                store_id);
        }
    }

    co_return make_json_response(
        http::status::ok,
        req,
        StoreOpenHttpResponse{
            .status = "open",
            .store_id = store_id,
            .seller_id = seller_id,
            .store_open = true,
        });
}

asio::awaitable<HttpResponse> Router::handle_store_close(const HttpRequest& req) {
    StoreOpenHttpRequest payload{};
    if (!req.body().empty()) {
        if (glz::read<glz::opts{.error_on_unknown_keys = false}>(payload, req.body())) {
            co_return make_error_response(
                http::status::bad_request,
                req,
                "invalid_json",
                "Malformed /stores/close JSON body");
        }
    }
    const std::string body_uid = !payload.seller_id.empty()
        ? payload.seller_id
        : (!payload.user_id.empty() ? payload.user_id : payload.store_id);
    const std::string seller_id = extract_request_user_id(req, body_uid);
    if (seller_id.empty()) {
        co_return make_error_response(
            http::status::unauthorized,
            req,
            "unauthorized",
            "Authentication required");
    }
    const std::string store_id = payload.store_id.empty() ? seller_id : payload.store_id;
    if (presence_) {
        (void)co_await presence_->remove_store_online(store_id);
        presence_->remove_peer_announcements(seller_id, "seller");
    }
    co_return make_json_response(
        http::status::ok,
        req,
        StoreOpenHttpResponse{
            .status = "closed",
            .store_id = store_id,
            .seller_id = seller_id,
            .store_open = false,
        });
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

asio::awaitable<HttpResponse> Router::handle_paystack_webhook(const HttpRequest& req) {
    std::string_view sig_header = find_header_value(req, "Paystack-Signature");
    if (sig_header.empty()) {
        sig_header = find_header_value(req, "x-paystack-signature");
    }
    if (!verify_paystack_signature(sig_header, config_.paystack_secret_key, req.body())) {
        co_return make_error_response(
            http::status::unauthorized,
            req,
            "invalid_signature",
            "Paystack-Signature HMAC-SHA512 verification failed");
    }

    // Enforce 300s replay window when a webhook timestamp header is provided.
    std::string_view ts_header = find_header_value(req, "X-Paystack-Timestamp");
    if (ts_header.empty()) {
        ts_header = find_header_value(req, "X-Webhook-Timestamp");
    }
    if (!ts_header.empty()) {
        const std::string_view ts_sv = trim_ascii(ts_header);
        std::int64_t ts_val = 0;
        const auto [ptr, ec] = std::from_chars(ts_sv.data(), ts_sv.data() + ts_sv.size(), ts_val);
        const std::int64_t now_unix = std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        if (ec != std::errc{} || ptr != ts_sv.data() + ts_sv.size() || std::abs(now_unix - ts_val) > 300LL) {
            co_return make_error_response(
                http::status::bad_request,
                req,
                "stale_webhook",
                "Paystack webhook timestamp is outside the 300s replay window");
        }
    }

    PaystackEventEnvelope envelope{};
    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(envelope, req.body())) {
        co_return make_error_response(
            http::status::bad_request,
            req,
            "invalid_json",
            "Malformed Paystack webhook JSON body");
    }

    if (envelope.event == "transfer.success" ||
        envelope.event == "transfer.failed" ||
        envelope.event == "transfer.reversed") {
        PaystackTransferWebhookRequest tr{};
        if (glz::read<glz::opts{.error_on_unknown_keys = false}>(tr, req.body()) ||
            tr.data.reference.empty()) {
            co_return make_error_response(
                http::status::bad_request,
                req,
                "invalid_json",
                "Malformed Paystack transfer webhook payload");
        }
        const std::string reason = !tr.data.gateway_response.empty()
            ? tr.data.gateway_response
            : tr.data.reason;
        std::string status_label = "ignored";
        if (payout_engine_ != nullptr) {
            const auto tr_res = co_await payout_engine_->handle_transfer_webhook(
                envelope.event,
                tr.data.reference,
                tr.data.transfer_code,
                reason,
                false);
            if (tr_res.status != LedgerStatus::NotFound) {
                status_label = "processed";
            }
        }
        co_return make_json_response(
            http::status::ok,
            req,
            PaystackWebhookResponse{
                .status = status_label,
                .event = envelope.event,
                .reference = tr.data.reference,
            });
    }

    if (envelope.event != "charge.success") {
        co_return make_json_response(
            http::status::ok,
            req,
            PaystackWebhookResponse{
                .status = "ignored",
                .event = envelope.event,
            });
    }

    PaystackChargeSuccessRequest payload{};
    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(payload, req.body())) {
        co_return make_error_response(
            http::status::bad_request,
            req,
            "invalid_json",
            "Malformed Paystack charge.success payload");
    }

    if (payload.data.reference.empty() || payload.data.reference.size() > 100U ||
        !is_valid_uuid(payload.data.metadata.buyer_id) || payload.data.amount <= 0LL) {
        co_return make_error_response(
            http::status::bad_request,
            req,
            "invalid_input",
            "Paystack charge.success requires valid reference, metadata.buyer_id UUID, and positive amount");
    }

    std::string fx_rate = config_.default_fx_rate_ngn;
    auto fx_scaled = parse_fx_rate_scaled_1e4(fx_rate);
    if (!fx_scaled) {
        fx_rate = "1600.0000";
        fx_scaled = parse_fx_rate_scaled_1e4(fx_rate);
    }

    const std::string currency = to_upper_ascii(payload.data.currency);
    std::int64_t usd_cents = 0LL;
    if (currency == "NGN") {
        usd_cents = ngn_kobo_to_usd_cents(payload.data.amount, *fx_scaled);
        if (usd_cents <= 0LL) {
            co_return make_error_response(
                http::status::bad_request,
                req,
                "invalid_input",
                "NGN kobo amount converts to 0 USD cents");
        }
    } else if (currency == "USD") {
        usd_cents = payload.data.amount;
    } else {
        co_return make_error_response(
            http::status::bad_request,
            req,
            "unsupported_currency",
            "Paystack currency must be NGN or USD");
    }

    const auto result = co_await ledger_db_.credit_wallet_from_paystack(
        payload.data.reference,
        payload.data.metadata.buyer_id,
        usd_cents,
        fx_rate);

    if (result.status == LedgerStatus::InvalidInput) {
        co_return make_error_response(
            http::status::bad_request, req, "invalid_input", result.error_message);
    }
    if (result.status != LedgerStatus::Ok) {
        co_return make_error_response(
            http::status::internal_server_error, req, "ledger_error", result.error_message);
    }

    if (!result.idempotent_replay && presence_) {
        (void)presence_->notify_wallet_credited(
            payload.data.metadata.buyer_id,
            "paystack",
            payload.data.reference,
            usd_cents,
            result.balance_cents,
            currency,
            payload.data.amount);
    }

    co_return make_json_response(
        http::status::ok,
        req,
        PaystackWebhookResponse{
            .status = "credited",
            .event = payload.event,
            .reference = payload.data.reference,
            .journal_entry_id = result.journal_entry_id,
            .buyer_id = payload.data.metadata.buyer_id,
            .credited_cents = usd_cents,
            .balance_cents = result.balance_cents,
            .currency = currency,
            .fx_rate_ngn = fx_rate,
            .idempotent_replay = result.idempotent_replay,
        });
}

asio::awaitable<HttpResponse> Router::handle_paystack_checkout(const HttpRequest& req) {
    const std::string buyer_id = url_decode(extract_query_param(req.target(), "buyer_id"));
    if (!is_valid_uuid(buyer_id)) {
        co_return make_error_response(
            http::status::bad_request,
            req,
            "invalid_input",
            "buyer_id query parameter must be a valid UUID");
    }

    const std::string tier_raw = url_decode(extract_query_param(req.target(), "tier"));
    int tier_usd = 0;
    {
        const auto [ptr, ec] = std::from_chars(
            tier_raw.data(), tier_raw.data() + tier_raw.size(), tier_usd);
        if (ec != std::errc{} || ptr != tier_raw.data() + tier_raw.size() ||
            (tier_usd != 5 && tier_usd != 10 && tier_usd != 25 && tier_usd != 50)) {
            co_return make_error_response(
                http::status::bad_request,
                req,
                "invalid_input",
                "tier query parameter must be 5, 10, 25, or 50");
        }
    }

    if (config_.paystack_public_key.empty()) {
        co_return make_error_response(
            http::status::service_unavailable,
            req,
            "paystack_not_configured",
            "KAARBIT_PAYSTACK_PUBLIC_KEY is not configured on the server");
    }

    std::string email = std::string(trim_ascii(url_decode(extract_query_param(req.target(), "email"))));
    if (email.empty() || email.find('@') == std::string::npos || email.size() > 120U) {
        email = "buyer@kaarbit.local";
    }

    std::string fx_rate = config_.default_fx_rate_ngn;
    auto fx_scaled = parse_fx_rate_scaled_1e4(fx_rate);
    if (!fx_scaled) {
        fx_rate = "1600.0000";
        fx_scaled = parse_fx_rate_scaled_1e4(fx_rate);
    }

    const std::int64_t usd_cents = static_cast<std::int64_t>(tier_usd) * 100LL;
    const std::int64_t amount_kobo = usd_cents_to_ngn_kobo(usd_cents, *fx_scaled);
    const std::string ngn_display = format_minor_commas(amount_kobo);
    const std::string tier_str = std::to_string(tier_usd);
    const std::string kobo_str = std::to_string(amount_kobo);

    const std::string html =
        "<!DOCTYPE html>\n"
        "<html lang=\"en\">\n"
        "<head>\n"
        "<meta charset=\"utf-8\">\n"
        "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">\n"
        "<title>KAARBIT Wallet Top-Up (Paystack)</title>\n"
        "<style>\n"
        "body{margin:0;background:#0d1117;color:#e6edf3;font-family:-apple-system,BlinkMacSystemFont,'Segoe UI',Roboto,sans-serif;display:flex;align-items:center;justify-content:center;min-height:100vh;padding:24px;}\n"
        ".card{background:#161b22;border:1px solid #30363d;border-radius:12px;max-width:440px;width:100%;padding:28px;box-shadow:0 12px 32px rgba(0,0,0,0.45);}\n"
        "h1{margin:0 0 6px;font-size:20px;color:#fff;}\n"
        ".sub{margin:0 0 20px;font-size:13px;color:#8b949e;}\n"
        ".row{display:flex;justify-content:space-between;padding:8px 0;border-bottom:1px solid #21262d;font-size:14px;}\n"
        ".row strong{color:#fff;}\n"
        ".mono{font-family:ui-monospace,SFMono-Regular,Consolas,monospace;font-size:12px;color:#79c0ff;word-break:break-all;}\n"
        ".btn{margin-top:20px;width:100%;padding:12px 16px;border:0;border-radius:8px;background:#238636;color:#fff;font-size:15px;font-weight:600;cursor:pointer;}\n"
        ".btn:hover{background:#2ea043;}\n"
        ".status{margin-top:14px;font-size:13px;color:#8b949e;min-height:20px;}\n"
        ".ok{color:#3fb950;}\n"
        "</style>\n"
        "</head>\n"
        "<body>\n"
        "<div class=\"card\">\n"
        "<h1>KAARBIT Wallet Top-Up</h1>\n"
        "<p class=\"sub\">Secured by Paystack (Bank Transfer, USSD, Verve, Visa/Mastercard)</p>\n"
        "<div class=\"row\"><span>Credit Tier</span><strong>$" + tier_str + ".00 USD</strong></div>\n"
        "<div class=\"row\"><span>Amount Due</span><strong>&#8358;" + ngn_display + " NGN</strong></div>\n"
        "<div class=\"row\"><span>FX Rate</span><span>1 USD = &#8358;" + html_escape(fx_rate) + "</span></div>\n"
        "<div class=\"row\"><span>Email</span><span>" + html_escape(email) + "</span></div>\n"
        "<div class=\"row\"><span>Buyer ID</span><span class=\"mono\">" + html_escape(buyer_id) + "</span></div>\n"
        "<button id=\"payBtn\" class=\"btn\" type=\"button\">Pay &#8358;" + ngn_display + " with Paystack</button>\n"
        "<div id=\"status\" class=\"status\">Initializing Paystack checkout...</div>\n"
        "</div>\n"
        "<script src=\"https://js.paystack.co/v1/inline.js\"></script>\n"
        "<script>\n"
        "(function(){\n"
        "  var statusEl = document.getElementById('status');\n"
        "  function openPaystack(){\n"
        "    if (typeof PaystackPop === 'undefined') {\n"
        "      statusEl.textContent = 'Failed to load Paystack Inline script. Check internet access.';\n"
        "      return;\n"
        "    }\n"
        "    statusEl.textContent = 'Opening Paystack payment modal...';\n"
        "    var handler = PaystackPop.setup({\n"
        "      key: '" + js_string_escape(config_.paystack_public_key) + "',\n"
        "      email: '" + js_string_escape(email) + "',\n"
        "      amount: " + kobo_str + ",\n"
        "      currency: 'NGN',\n"
        "      channels: ['card', 'bank', 'ussd', 'bank_transfer'],\n"
        "      metadata: { buyer_id: '" + js_string_escape(buyer_id) + "' },\n"
        "      callback: function(response){\n"
        "        statusEl.className = 'status ok';\n"
        "        statusEl.textContent = 'Payment complete (ref: ' + response.reference + '). Your desktop wallet will update automatically.';\n"
        "      },\n"
        "      onClose: function(){\n"
        "        statusEl.textContent = 'Checkout closed. Click the button above to reopen Paystack.';\n"
        "      }\n"
        "    });\n"
        "    handler.openIframe();\n"
        "  }\n"
        "  document.getElementById('payBtn').addEventListener('click', openPaystack);\n"
        "  window.addEventListener('load', openPaystack);\n"
        "})();\n"
        "</script>\n"
        "</body>\n"
        "</html>\n";

    HttpResponse res{http::status::ok, req.version()};
    res.set(http::field::server, "kaarbit-control-plane/0.1");
    res.set(http::field::content_type, "text/html; charset=utf-8");
    res.set(http::field::cache_control, "no-store");
    res.keep_alive(req.keep_alive());
    res.body() = std::move(html);
    res.prepare_payload();
    co_return res;
}

namespace {

struct StoreDiscoveryQueryResult {
    bool ok{true};
    HttpResponse error_response;
    std::string shelf_norm;
    std::vector<std::string> active_tags;
    std::vector<std::string> available_tags;
    std::vector<OnlineStoreInfo> stores;
    std::vector<DiscoveryPackItem> items;
};

asio::awaitable<StoreDiscoveryQueryResult> build_discovery_query(
    const HttpRequest& req,
    PresenceService* presence,
    LedgerDb& ledger_db,
    const BanCache* ban_cache,
    std::string_view seller_override = {}) {
    StoreDiscoveryQueryResult out{};
    if (!presence) {
        out.ok = false;
        out.error_response = make_error_response(
            http::status::service_unavailable,
            req,
            "presence_unavailable",
            "Presence service not initialized");
        co_return out;
    }

    const std::string media_type_raw = url_decode(extract_query_param(req.target(), "media_type"));
    std::string media_type_norm = to_upper_ascii(media_type_raw);
    if (media_type_norm == "ALL") {
        media_type_norm.clear();
    }
    if (!media_type_norm.empty() && media_type_norm != "MUSIC" && media_type_norm != "MOVIE") {
        out.ok = false;
        out.error_response = make_error_response(
            http::status::bad_request,
            req,
            "invalid_input",
            "media_type query parameter must be MUSIC, MOVIE, or ALL");
        co_return out;
    }

    std::string_view q_sv = extract_query_param(req.target(), "q");
    if (q_sv.empty()) {
        q_sv = extract_query_param(req.target(), "search");
    }
    const std::string search_decoded = url_decode(q_sv);

    std::string_view sort_sv = extract_query_param(req.target(), "shelf");
    if (sort_sv.empty()) {
        sort_sv = extract_query_param(req.target(), "sort");
    }
    std::string sort_norm = to_upper_ascii(url_decode(sort_sv));
    if (sort_norm == "ALL" || sort_norm == "BROWSE_ALL") {
        sort_norm.clear();
    }
    if (!sort_norm.empty() &&
        sort_norm != "TRENDING" &&
        sort_norm != "TOP_RATED" &&
        sort_norm != "MOST_POPULAR" &&
        sort_norm != "NEWEST" &&
        sort_norm != "NEW_UPCOMING") {
        out.ok = false;
        out.error_response = make_error_response(
            http::status::bad_request,
            req,
            "invalid_input",
            "sort/shelf query parameter must be trending, top_rated, new_upcoming, newest, most_popular, or all");
        co_return out;
    }
    out.shelf_norm = sort_norm;

    const std::string trusted_raw = to_upper_ascii(url_decode(extract_query_param(req.target(), "trusted_only")));
    const bool trusted_only = (trusted_raw == "1" || trusted_raw == "TRUE");

    const std::string buyer_id_raw = extract_request_user_id(req);
    std::string seller_filter = !seller_override.empty()
        ? url_decode(seller_override)
        : url_decode(extract_query_param(req.target(), "seller_id"));
    if (seller_filter.empty()) {
        seller_filter = url_decode(extract_query_param(req.target(), "store_id"));
    }
    const std::string seller_filter_lower = to_lower_ascii(trim_ascii(seller_filter));
    out.active_tags = extract_all_tag_filters(req.target());

    auto result = co_await presence->list_online_stores({}, {});
    if (!result.ok) {
        out.ok = false;
        out.error_response = make_error_response(
            http::status::service_unavailable,
            req,
            "redis_unavailable",
            result.error_message);
        co_return out;
    }

    if (!seller_filter_lower.empty()) {
        result.stores.erase(
            std::remove_if(result.stores.begin(), result.stores.end(), [&](const OnlineStoreInfo& st) {
                return to_lower_ascii(st.store_id) != seller_filter_lower &&
                       to_lower_ascii(st.seller_id) != seller_filter_lower &&
                       to_lower_ascii(st.peer_id) != seller_filter_lower;
            }),
            result.stores.end());
    }

    if (ban_cache) {
        result.stores.erase(
            std::remove_if(result.stores.begin(), result.stores.end(), [&](const OnlineStoreInfo& st) {
                return ban_cache->is_user_banned(st.seller_id) ||
                       ban_cache->is_user_banned(st.peer_id);
            }),
            result.stores.end());
    }

    // Hydrate each live store with any mounted PostgreSQL pack_listings rows that
    // may not have been echoed over WS announce_pack yet (e.g. HTTP-only publish or
    // server restart / --disable-redis).
    if (!result.stores.empty()) {
        std::vector<std::string> live_seller_ids;
        live_seller_ids.reserve(result.stores.size());
        for (const auto& st : result.stores) {
            if (!st.seller_id.empty()) {
                live_seller_ids.push_back(st.seller_id);
            }
        }
        const auto db_mounted = co_await ledger_db.list_mounted_packs_for_sellers(std::move(live_seller_ids));
        if (db_mounted.status == LedgerStatus::Ok && !db_mounted.packs.empty()) {
            for (auto& st : result.stores) {
                const std::string st_seller_low = to_lower_ascii(st.seller_id);
                const std::string st_store_low = to_lower_ascii(st.store_id);
                std::unordered_set<std::string> present_pack_ids;
                present_pack_ids.reserve(st.packs.size());
                for (const auto& existing_pk : st.packs) {
                    if (!existing_pk.pack_id.empty()) {
                        present_pack_ids.insert(to_lower_ascii(existing_pk.pack_id));
                    }
                }
                for (const auto& db_pk : db_mounted.packs) {
                    const std::string db_seller_low = to_lower_ascii(db_pk.seller_id);
                    if (db_seller_low != st_seller_low && db_seller_low != st_store_low) {
                        continue;
                    }
                    const std::string db_pid_low = to_lower_ascii(db_pk.pack_id);
                    if (present_pack_ids.contains(db_pid_low)) {
                        continue;
                    }
                    present_pack_ids.insert(db_pid_low);
                    st.packs.push_back(OnlinePackInfo{
                        .pack_id = db_pk.pack_id,
                        .seller_id = db_pk.seller_id,
                        .title = db_pk.title,
                        .artist = db_pk.artist,
                        .media_type = db_pk.media_type,
                        .is_trailer = db_pk.is_trailer,
                        .trailer_pack_id = db_pk.trailer_pack_id,
                        .cover_art_b64 = db_pk.cover_art_b64,
                        .price_cents = db_pk.price_cents,
                        .description = db_pk.description,
                        .preview_track_rel_path = db_pk.preview_track_rel_path,
                        .file_name = db_pk.file_name,
                        .file_count = db_pk.file_count > 0U ? db_pk.file_count : 1U,
                        .track_names = db_pk.track_names,
                        .tags = db_pk.tags,
                        .announced_at_unix = db_pk.created_at_unix,
                        .seeder_online = true,
                        .created_at_unix = db_pk.created_at_unix,
                        .created_at_us = db_pk.created_at_unix * 1000000LL,
                        .series_id = db_pk.series_id,
                        .series_title = db_pk.series_title,
                        .episode_number = db_pk.episode_number,
                    });
                }
            }
        }
    }

    if (!media_type_norm.empty() || !search_decoded.empty()) {
        const std::string q_low = to_lower_ascii(search_decoded);
        for (auto& st : result.stores) {
            st.packs.erase(
                std::remove_if(st.packs.begin(), st.packs.end(), [&](const OnlinePackInfo& pk) {
                    if (!media_type_norm.empty() && to_upper_ascii(pk.media_type) != media_type_norm) {
                        return true;
                    }
                    if (!q_low.empty()) {
                        bool hit = to_lower_ascii(pk.title).find(q_low) != std::string::npos ||
                                   to_lower_ascii(pk.artist).find(q_low) != std::string::npos ||
                                   to_lower_ascii(pk.media_type).find(q_low) != std::string::npos ||
                                   to_lower_ascii(st.store_name).find(q_low) != std::string::npos ||
                                   to_lower_ascii(st.store_id).find(q_low) != std::string::npos;
                        if (!hit) {
                            for (const auto& tg : pk.tags) {
                                if (to_lower_ascii(tg).find(q_low) != std::string::npos) {
                                    hit = true;
                                    break;
                                }
                            }
                        }
                        if (!hit) {
                            return true;
                        }
                    }
                    return false;
                }),
                st.packs.end());
        }
        result.stores.erase(
            std::remove_if(result.stores.begin(), result.stores.end(), [](const OnlineStoreInfo& st) {
                return st.packs.empty();
            }),
            result.stores.end());
    }

    if (!result.stores.empty()) {
        std::vector<std::string> seller_ids;
        seller_ids.reserve(result.stores.size());
        for (const auto& st : result.stores) {
            seller_ids.push_back(st.seller_id);
        }
        const auto reps = co_await ledger_db.get_sellers_reputation(std::move(seller_ids));
        for (std::size_t i = 0; i < result.stores.size() && i < reps.size(); ++i) {
            result.stores[i].reputation_tag = reps[i].reputation_tag;
            result.stores[i].avg_rating = reps[i].avg_rating;
            result.stores[i].rating_count = reps[i].rating_count;
            result.stores[i].verified_sales_count = reps[i].verified_sales_count;
            result.stores[i].bayesian_rating = compute_bayesian_rating(reps[i].avg_rating, reps[i].rating_count);
        }
    }

    if (trusted_only) {
        result.stores.erase(
            std::remove_if(result.stores.begin(), result.stores.end(), [](const OnlineStoreInfo& st) {
                return st.reputation_tag != "Trusted";
            }),
            result.stores.end());
    }

    std::unordered_map<std::string, OwnedPackRecord> owned_map;
    const bool has_valid_viewer = !buyer_id_raw.empty() && is_valid_uuid(buyer_id_raw);
    if (has_valid_viewer) {
        const auto owned_res = co_await ledger_db.get_user_library(buyer_id_raw, LibraryFilter::All);
        if (owned_res.status == LedgerStatus::Ok) {
            for (const auto& rec : owned_res.owned_packs) {
                owned_map.emplace(rec.pack_id, rec);
            }
        }
    }

    std::vector<std::string> all_pack_ids;
    for (const auto& st : result.stores) {
        for (const auto& pk : st.packs) {
            all_pack_ids.push_back(pk.pack_id);
        }
    }
    const auto metrics_map = co_await ledger_db.get_pack_discovery_metrics(std::move(all_pack_ids));

    std::vector<std::string> seen_avail_tags_lower;
    for (auto& st : result.stores) {
        double max_pack_bayesian = st.bayesian_rating;
        double max_pack_trending = 0.0;
        std::int32_t sum_sales_7d = 0;
        std::int64_t max_created_us = st.newest_pack_unix * 1000000LL;
        bool saw_pack_metrics = false;

        for (auto& pk : st.packs) {
            pk.created_at_unix = pk.announced_at_unix;
            pk.created_at_us = pk.announced_at_unix * 1000000LL;

            if (const auto mit = metrics_map.find(pk.pack_id); mit != metrics_map.end()) {
                saw_pack_metrics = true;
                const auto& m = mit->second;
                if (!m.tags.empty()) {
                    pk.tags = m.tags;
                }
                if (m.created_at_unix > 0) {
                    pk.created_at_unix = m.created_at_unix;
                    pk.created_at_us = m.created_at_us;
                }
                pk.sales_7d = m.sales_7d;
                pk.total_sales = m.total_sales;
                pk.pack_avg_rating = m.avg_rating;
                pk.pack_rating_count = m.rating_count;
                pk.bayesian_rating = m.bayesian_rating;
                pk.trending_score = m.trending_score;
                pk.series_id = m.series_id;
                pk.series_title = m.series_title;
                pk.episode_number = m.episode_number;

                max_pack_bayesian = std::max(max_pack_bayesian, pk.bayesian_rating);
                max_pack_trending = std::max(max_pack_trending, pk.trending_score);
                sum_sales_7d += pk.sales_7d;
                max_created_us = std::max(max_created_us, pk.created_at_us);
            }

            if (const auto oit = owned_map.find(pk.pack_id); oit != owned_map.end()) {
                pk.is_owned = true;
                pk.is_creator = oit->second.is_creator ||
                                (has_valid_viewer && to_lower_ascii(st.seller_id) == to_lower_ascii(buyer_id_raw));
                pk.is_archived = oit->second.is_archived;
                pk.remaining_free_downloads = oit->second.remaining_free_downloads;
                pk.next_redownload_fee_cents = oit->second.next_redownload_fee_cents;
            } else if (has_valid_viewer && to_lower_ascii(st.seller_id) == to_lower_ascii(buyer_id_raw)) {
                pk.is_owned = true;
                pk.is_creator = true;
                pk.is_archived = false;
            }
            pk.seeder_online = true;

            for (const auto& tg : pk.tags) {
                const std::string low = to_lower_ascii(tg);
                if (std::find(seen_avail_tags_lower.begin(), seen_avail_tags_lower.end(), low) ==
                    seen_avail_tags_lower.end()) {
                    seen_avail_tags_lower.push_back(low);
                    out.available_tags.push_back(tg);
                }
            }
        }

        st.bayesian_rating = max_pack_bayesian;
        st.sales_7d = sum_sales_7d;
        st.newest_created_us = max_created_us;
        st.trending_score = saw_pack_metrics
            ? max_pack_trending
            : compute_trending_score(st.verified_sales_count, st.avg_rating, st.rating_count);
    }

    if (!out.active_tags.empty()) {
        for (auto& st : result.stores) {
            st.packs.erase(
                std::remove_if(st.packs.begin(), st.packs.end(), [&](const OnlinePackInfo& pk) {
                    return !pack_matches_all_tags(pk.tags, out.active_tags);
                }),
                st.packs.end());
        }
        result.stores.erase(
            std::remove_if(result.stores.begin(), result.stores.end(), [](const OnlineStoreInfo& st) {
                return st.packs.empty();
            }),
            result.stores.end());
    }

    auto pack_comparator = [&](const OnlinePackInfo& a, const OnlinePackInfo& b) {
        if (sort_norm == "TRENDING") {
            if (a.trending_score != b.trending_score) {
                return a.trending_score > b.trending_score;
            }
            if (a.sales_7d != b.sales_7d) {
                return a.sales_7d > b.sales_7d;
            }
            if (a.bayesian_rating != b.bayesian_rating) {
                return a.bayesian_rating > b.bayesian_rating;
            }
            return a.created_at_us > b.created_at_us;
        }
        if (sort_norm == "TOP_RATED") {
            if (a.bayesian_rating != b.bayesian_rating) {
                return a.bayesian_rating > b.bayesian_rating;
            }
            if (a.pack_rating_count != b.pack_rating_count) {
                return a.pack_rating_count > b.pack_rating_count;
            }
            if (a.pack_avg_rating != b.pack_avg_rating) {
                return a.pack_avg_rating > b.pack_avg_rating;
            }
            return a.total_sales > b.total_sales;
        }
        if (sort_norm == "NEWEST" || sort_norm == "NEW_UPCOMING") {
            if (a.created_at_us != b.created_at_us) {
                return a.created_at_us > b.created_at_us;
            }
            return a.announced_at_unix > b.announced_at_unix;
        }
        if (sort_norm == "MOST_POPULAR") {
            if (a.total_sales != b.total_sales) {
                return a.total_sales > b.total_sales;
            }
            return a.pack_rating_count > b.pack_rating_count;
        }
        return a.created_at_us > b.created_at_us;
    };

    for (auto& st : result.stores) {
        std::sort(st.packs.begin(), st.packs.end(), pack_comparator);
        for (const auto& pk : st.packs) {
            out.items.push_back(DiscoveryPackItem{
                .store_id = st.store_id,
                .seller_id = st.seller_id,
                .store_name = st.store_name,
                .reputation_tag = st.reputation_tag,
                .seller_avg_rating = st.avg_rating,
                .seller_rating_count = st.rating_count,
                .seller_verified_sales_count = st.verified_sales_count,
                .pack = pk,
            });
        }
    }

    std::sort(out.items.begin(), out.items.end(), [&](const DiscoveryPackItem& a, const DiscoveryPackItem& b) {
        if (sort_norm == "TOP_RATED") {
            const double ba = (a.pack.pack_rating_count > 0)
                ? a.pack.bayesian_rating
                : compute_bayesian_rating(a.seller_avg_rating, a.seller_rating_count);
            const double bb = (b.pack.pack_rating_count > 0)
                ? b.pack.bayesian_rating
                : compute_bayesian_rating(b.seller_avg_rating, b.seller_rating_count);
            if (ba != bb) {
                return ba > bb;
            }
        }
        return pack_comparator(a.pack, b.pack);
    });

    if (sort_norm == "TRENDING") {
        std::sort(result.stores.begin(), result.stores.end(), [](const OnlineStoreInfo& a, const OnlineStoreInfo& b) {
            if (a.trending_score != b.trending_score) {
                return a.trending_score > b.trending_score;
            }
            if (a.sales_7d != b.sales_7d) {
                return a.sales_7d > b.sales_7d;
            }
            if (a.bayesian_rating != b.bayesian_rating) {
                return a.bayesian_rating > b.bayesian_rating;
            }
            return a.newest_created_us > b.newest_created_us;
        });
    } else if (sort_norm == "TOP_RATED") {
        std::sort(result.stores.begin(), result.stores.end(), [](const OnlineStoreInfo& a, const OnlineStoreInfo& b) {
            if (a.bayesian_rating != b.bayesian_rating) {
                return a.bayesian_rating > b.bayesian_rating;
            }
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
    } else if (sort_norm == "NEWEST" || sort_norm == "NEW_UPCOMING") {
        std::sort(result.stores.begin(), result.stores.end(), [](const OnlineStoreInfo& a, const OnlineStoreInfo& b) {
            if (a.newest_created_us != b.newest_created_us) {
                return a.newest_created_us > b.newest_created_us;
            }
            if (a.newest_pack_unix != b.newest_pack_unix) {
                return a.newest_pack_unix > b.newest_pack_unix;
            }
            if (a.last_heartbeat_unix != b.last_heartbeat_unix) {
                return a.last_heartbeat_unix > b.last_heartbeat_unix;
            }
            return a.avg_rating > b.avg_rating;
        });
    }

    out.stores = std::move(result.stores);
    co_return out;
}

} // namespace

asio::awaitable<HttpResponse> Router::handle_stores_online(const HttpRequest& req) {
    auto res = co_await build_discovery_query(req, presence_.get(), ledger_db_, ban_cache_.get());
    if (!res.ok) {
        co_return std::move(res.error_response);
    }
    co_return make_json_response(
        http::status::ok,
        req,
        OnlineStoresResponse{
            .stores = std::move(res.stores),
        });
}

asio::awaitable<HttpResponse> Router::handle_stores_live(const HttpRequest& req) {
    auto res = co_await build_discovery_query(req, presence_.get(), ledger_db_, ban_cache_.get());
    if (!res.ok) {
        co_return std::move(res.error_response);
    }

    std::vector<LiveStoreSummary> live_stores;
    live_stores.reserve(res.stores.size());
    for (auto& st : res.stores) {
        std::optional<OnlinePackInfo> featured;
        if (!st.packs.empty()) {
            featured = st.packs.front();
        }
        std::string avatar;
        if (!st.store_icon_b64.empty()) {
            avatar = "data:image/png;base64," + st.store_icon_b64;
        }
        live_stores.push_back(LiveStoreSummary{
            .store_id = st.store_id,
            .seller_id = st.seller_id,
            .store_name = st.store_name.empty() ? std::string("Creator Store") : st.store_name,
            .avatar_url = std::move(avatar),
            .store_icon_b64 = st.store_icon_b64,
            .online_pack_count = st.packs.size(),
            .peer_status = "online",
            .reputation_tag = st.reputation_tag,
            .avg_rating = st.avg_rating,
            .rating_count = st.rating_count,
            .verified_sales_count = st.verified_sales_count,
            .featured_pack = std::move(featured),
            .packs = std::move(st.packs),
        });
    }

    co_return make_json_response(
        http::status::ok,
        req,
        LiveStoresResponse{
            .stores = std::move(live_stores),
        });
}

asio::awaitable<HttpResponse> Router::handle_stores_discovery(const HttpRequest& req) {
    auto res = co_await build_discovery_query(req, presence_.get(), ledger_db_, ban_cache_.get());
    if (!res.ok) {
        co_return std::move(res.error_response);
    }
    co_return make_json_response(
        http::status::ok,
        req,
        DiscoveryResponse{
            .shelf = res.shelf_norm.empty() ? std::string("ALL") : res.shelf_norm,
            .active_tags = std::move(res.active_tags),
            .available_tags = std::move(res.available_tags),
            .items = std::move(res.items),
            .stores = std::move(res.stores),
        });
}

asio::awaitable<HttpResponse> Router::handle_store_packs(
    const HttpRequest& req,
    std::string_view store_or_seller_id) {
    const std::string decoded_id = url_decode(store_or_seller_id);
    if (decoded_id.empty()) {
        co_return make_error_response(
            http::status::bad_request,
            req,
            "invalid_input",
            "Store or seller ID cannot be empty");
    }

    auto res = co_await build_discovery_query(
        req, presence_.get(), ledger_db_, ban_cache_.get(), decoded_id);
    if (!res.ok) {
        co_return std::move(res.error_response);
    }

    if (res.stores.empty()) {
        co_return make_json_response(
            http::status::ok,
            req,
            StoreDetailResponse{
                .online = false,
                .store_id = decoded_id,
                .seller_id = decoded_id,
                .store_name = "Creator Store",
                .online_pack_count = 0,
                .peer_status = "offline",
            });
    }

    auto& st = res.stores.front();
    std::optional<OnlinePackInfo> featured;
    if (!st.packs.empty()) {
        featured = st.packs.front();
    }
    std::string avatar;
    if (!st.store_icon_b64.empty()) {
        avatar = "data:image/png;base64," + st.store_icon_b64;
    }

    co_return make_json_response(
        http::status::ok,
        req,
        StoreDetailResponse{
            .online = true,
            .store_id = st.store_id,
            .seller_id = st.seller_id,
            .store_name = st.store_name.empty() ? std::string("Creator Store") : st.store_name,
            .avatar_url = std::move(avatar),
            .store_icon_b64 = st.store_icon_b64,
            .online_pack_count = st.packs.size(),
            .peer_status = "online",
            .reputation_tag = st.reputation_tag,
            .avg_rating = st.avg_rating,
            .rating_count = st.rating_count,
            .verified_sales_count = st.verified_sales_count,
            .featured_pack = std::move(featured),
            .packs = std::move(st.packs),
        });
}

asio::awaitable<HttpResponse> Router::handle_buyer_owned(const HttpRequest& req) {
    const std::string buyer_id = url_decode(extract_query_param(req.target(), "buyer_id"));
    if (buyer_id.empty()) {
        co_return make_error_response(
            http::status::bad_request, req, "invalid_input", "buyer_id query parameter is required");
    }
    if (auto err_res = co_await require_valid_user_session(req, buyer_id)) {
        co_return std::move(*err_res);
    }

    if (ban_cache_) {
        std::string reason;
        if (ban_cache_->is_user_banned(buyer_id, &reason)) {
            co_return make_error_response(
                http::status::forbidden,
                req,
                "user_banned",
                reason.empty() ? "User account is banned" : reason);
        }
    }

    const std::string archived_raw = to_upper_ascii(url_decode(extract_query_param(req.target(), "archived")));
    const bool archived_only = (archived_raw == "1" || archived_raw == "TRUE");

    auto result = co_await ledger_db_.get_user_library(
        buyer_id,
        archived_only ? LibraryFilter::Archived : LibraryFilter::Active);
    if (result.status == LedgerStatus::InvalidInput) {
        co_return make_error_response(
            http::status::bad_request, req, "invalid_input", result.error_message);
    }
    if (result.status != LedgerStatus::Ok) {
        co_return make_error_response(
            http::status::internal_server_error, req, "ledger_error", result.error_message);
    }

    std::vector<std::string> owned_ids;
    owned_ids.reserve(result.owned_packs.size());
    for (auto& rec : result.owned_packs) {
        owned_ids.push_back(rec.pack_id);
        if (presence_) {
            if (const auto seeder = presence_->find_seeder(rec.pack_id, rec.seller_id)) {
                rec.seeder_online = true;
                rec.seeder_role = seeder->role;
            }
        }
    }

    co_return make_json_response(
        http::status::ok,
        req,
        BuyerOwnedResponse{
            .buyer_id = buyer_id,
            .owned_pack_ids = std::move(owned_ids),
            .owned_packs = std::move(result.owned_packs),
        });
}

asio::awaitable<HttpResponse> Router::handle_list_packs(const HttpRequest& req) {
    const std::string viewer_id = extract_request_user_id(req);
    const std::string media_type = url_decode(extract_query_param(req.target(), "media_type"));
    std::string_view q_sv = extract_query_param(req.target(), "q");
    if (q_sv.empty()) {
        q_sv = extract_query_param(req.target(), "search");
    }
    const std::string search_query = url_decode(q_sv);
    const std::string seller_filter = url_decode(extract_query_param(req.target(), "seller_id"));
    std::vector<std::string> tags = extract_all_tag_filters(req.target());

    auto result = co_await ledger_db_.list_catalog_packs(
        viewer_id,
        media_type,
        search_query,
        seller_filter,
        std::move(tags));
    if (result.status == LedgerStatus::InvalidInput) {
        co_return make_error_response(
            http::status::bad_request, req, "invalid_input", result.error_message);
    }
    if (result.status != LedgerStatus::Ok) {
        co_return make_error_response(
            http::status::internal_server_error, req, "ledger_error", result.error_message);
    }

    if (presence_) {
        for (auto& pk : result.packs) {
            if (presence_->find_seeder(pk.pack_id, pk.seller_id)) {
                pk.seeder_online = true;
            }
        }
    }

    co_return make_json_response(
        http::status::ok,
        req,
        CatalogPacksResponse{
            .packs = std::move(result.packs),
        });
}

asio::awaitable<HttpResponse> Router::handle_get_library(const HttpRequest& req) {
    const std::string user_id = extract_request_user_id(req);
    if (auto err_res = co_await require_valid_user_session(req, user_id)) {
        co_return std::move(*err_res);
    }

    if (ban_cache_) {
        std::string reason;
        if (ban_cache_->is_user_banned(user_id, &reason)) {
            co_return make_error_response(
                http::status::forbidden,
                req,
                "user_banned",
                reason.empty() ? "User account is banned" : reason);
        }
    }

    const std::string archived_raw = to_upper_ascii(url_decode(extract_query_param(req.target(), "archived")));
    const bool archived_only = (archived_raw == "1" || archived_raw == "TRUE");

    auto result = co_await ledger_db_.get_user_library(
        user_id,
        archived_only ? LibraryFilter::Archived : LibraryFilter::Active);
    if (result.status == LedgerStatus::InvalidInput) {
        co_return make_error_response(
            http::status::bad_request, req, "invalid_input", result.error_message);
    }
    if (result.status != LedgerStatus::Ok) {
        co_return make_error_response(
            http::status::internal_server_error, req, "ledger_error", result.error_message);
    }

    std::vector<std::string> pack_ids;
    pack_ids.reserve(result.owned_packs.size());
    for (auto& rec : result.owned_packs) {
        pack_ids.push_back(rec.pack_id);
        if (presence_) {
            if (const auto seeder = presence_->find_seeder(rec.pack_id, rec.seller_id)) {
                rec.seeder_online = true;
                rec.seeder_role = seeder->role;
            }
        }
    }

    co_return make_json_response(
        http::status::ok,
        req,
        LibraryResponse{
            .user_id = user_id,
            .archived = archived_only,
            .pack_ids = std::move(pack_ids),
            .items = std::move(result.owned_packs),
        });
}

asio::awaitable<HttpResponse> Router::handle_library_archive_mutation(
    const HttpRequest& req,
    std::string_view pack_id,
    bool archive) {
    LibraryMutationRequest payload{};
    if (!req.body().empty()) {
        if (glz::read<glz::opts{.error_on_unknown_keys = false}>(payload, req.body())) {
            co_return make_error_response(
                http::status::bad_request,
                req,
                "invalid_json",
                "Malformed library mutation JSON body");
        }
    }
    const std::string body_uid = !payload.user_id.empty() ? payload.user_id : payload.buyer_id;
    const std::string user_id = extract_request_user_id(req, body_uid);
    if (auto err_res = co_await require_valid_user_session(req, user_id)) {
        co_return std::move(*err_res);
    }
    if (!is_valid_uuid(pack_id)) {
        co_return make_error_response(
            http::status::bad_request,
            req,
            "invalid_input",
            "user_id and pack_id must be valid UUIDs");
    }

    if (ban_cache_) {
        std::string reason;
        if (ban_cache_->is_user_banned(user_id, &reason)) {
            co_return make_error_response(
                http::status::forbidden,
                req,
                "user_banned",
                reason.empty() ? "User account is banned" : reason);
        }
    }

    if (archive && presence_ &&
        presence_->is_pack_mounted_by_seller(std::string(pack_id), user_id)) {
        co_return make_error_response(
            http::status::conflict,
            req,
            "pack_mounted",
            "Unmount this pack in Publish Pack before removing it from your library.");
    }

    const auto result = co_await ledger_db_.set_library_pack_archived(
        user_id,
        std::string(pack_id),
        archive);
    switch (result.status) {
        case LedgerStatus::Ok:
            co_return make_json_response(
                http::status::ok,
                req,
                LibraryMutationResponse{
                    .status = archive ? "archived" : "restored",
                    .user_id = result.user_id,
                    .pack_id = result.pack_id,
                    .source = result.source,
                    .is_archived = result.is_archived,
                    .archived_at_utc = result.archived_at_utc,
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
    if (auto err_res = co_await require_valid_user_session(req, payload.buyer_id)) {
        co_return std::move(*err_res);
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
            {
                const auto sig_res = co_await ledger_db_.record_spotlight_signal(
                    "purchase",
                    payload.buyer_id,
                    payload.pack_id,
                    std::max<std::int32_t>(0, payload.track_index),
                    10);
                (void)sig_res;
                const auto recompute = co_await ledger_db_.recompute_spotlight_charts(
                    config_.kaarbit_hosted_dir,
                    config_.spotlight_top_songs,
                    config_.spotlight_top_movies,
                    config_.spotlight_grace_seconds);
                if (milestone_service_ != nullptr) {
                    (void)co_await milestone_service_->evaluate_after_purchase(payload.seller_id);
                    (void)co_await milestone_service_->evaluate_after_spotlight_recompute(recompute);
                }
                if (presence_) {
                    (void)presence_->broadcast_spotlight_updated("all");
                }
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
        case LedgerStatus::Conflict:
            co_return make_error_response(
                http::status::conflict, req, "already_owned", result.error_message);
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
    if (auto err_res = co_await require_valid_user_session(req, payload.buyer_id)) {
        co_return std::move(*err_res);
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
    if (auto err_res = co_await require_valid_user_session(req, payload.relay_user_id)) {
        co_return std::move(*err_res);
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
    if (auto err_res = co_await require_valid_user_session(req, user_id)) {
        co_return std::move(*err_res);
    }
    if (auto err_res = co_await require_valid_user_session(req, user_id)) {
        co_return std::move(*err_res);
    }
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
    if (auto err_res = co_await require_valid_user_session(req, seller_id)) {
        co_return std::move(*err_res);
    }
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
    if (auto err_res = co_await require_valid_user_session(req, buyer_id)) {
        co_return std::move(*err_res);
    }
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

    if (payload.seller_id.empty()) {
        payload.seller_id = extract_request_user_id(req);
    }
    if (auto err_res = co_await require_valid_user_session(req, payload.seller_id)) {
        co_return std::move(*err_res);
    }

    if (ban_cache_) {
        std::string reason;
        if (ban_cache_->is_user_banned(payload.seller_id, &reason)) {
            co_return make_error_response(
                http::status::forbidden, req, "user_banned",
                reason.empty() ? "Seller account is banned" : reason);
        }
    }

    const std::string seller_id_copy = payload.seller_id;
    const std::string title_copy = payload.title;
    const std::string artist_copy = payload.artist;
    const std::string description_copy = payload.description;
    const std::string preview_track_copy = payload.preview_track_rel_path;
    const std::string cover_art_copy = payload.cover_art_b64;
    const std::string trailer_title_copy = payload.trailer_title;
    const bool has_inline_trailer_copy = payload.has_inline_trailer;
    const std::int64_t price_cents_copy = payload.price_cents;
    const std::string file_name_copy = payload.file_name;
    const std::uint32_t file_count_copy = payload.file_count > 0U
        ? payload.file_count
        : (!payload.track_names.empty() ? static_cast<std::uint32_t>(payload.track_names.size()) : 1U);
    std::vector<std::string> track_names_copy = std::move(payload.track_names);

    const auto result = co_await ledger_db_.publish_pack_listing(PublishPackInput{
        .pack_id = std::move(payload.pack_id),
        .seller_id = std::move(payload.seller_id),
        .title = std::move(payload.title),
        .artist = std::move(payload.artist),
        .media_type = std::move(payload.media_type),
        .is_trailer = payload.is_trailer,
        .trailer_pack_id = std::move(payload.trailer_pack_id),
        .price_cents = payload.price_cents,
        .description = description_copy,
        .cover_art_b64 = std::move(payload.cover_art_b64),
        .has_inline_trailer = payload.has_inline_trailer,
        .trailer_title = std::move(payload.trailer_title),
        .tags = std::move(payload.tags),
        .series_id = std::move(payload.series_id),
        .episode_number = payload.episode_number,
        .preview_track_rel_path = preview_track_copy,
        .file_name = file_name_copy,
        .file_count = file_count_copy,
        .track_names = track_names_copy,
    });

    if (result.status == LedgerStatus::SessionInvalidated) {
        co_return make_session_invalidated_response(req);
    }
    if (result.status == LedgerStatus::InvalidInput) {
        std::string_view code = "invalid_input";
        if (result.error_message.find("require a trailer") != std::string::npos) {
            code = "trailer_required";
        } else if (result.error_message.find("tag") != std::string::npos) {
            code = "tags_required";
        }
        co_return make_error_response(
            http::status::bad_request, req, code, result.error_message);
    }
    if (result.status != LedgerStatus::Ok) {
        co_return make_error_response(
            http::status::internal_server_error, req, "ledger_error", result.error_message);
    }

    // If the seller's store is already LIVE in the active store registry, immediately mark the
    // newly published pack online and broadcast pack_mounted / store_updated to all clients.
    if (presence_ && !seller_id_copy.empty()) {
        if (const auto live_store = presence_->resolve_live_store_identity(seller_id_copy)) {
            const auto now_unix = std::chrono::duration_cast<std::chrono::seconds>(
                std::chrono::system_clock::now().time_since_epoch()).count();
            const std::string effective_peer = !live_store->peer_id.empty()
                ? live_store->peer_id
                : seller_id_copy;
            const std::string effective_seller = !live_store->seller_id.empty()
                ? live_store->seller_id
                : seller_id_copy;
            const std::string effective_store = !live_store->store_id.empty()
                ? live_store->store_id
                : effective_seller;
            if (!result.is_trailer && has_inline_trailer_copy && !result.trailer_pack_id.empty()) {
                const std::string tr_title = trailer_title_copy.empty()
                    ? (title_copy + (result.media_type == "MOVIE" ? " (Trailer)" : " (30s Preview)"))
                    : trailer_title_copy;
                presence_->announce_pack(
                    result.trailer_pack_id,
                    effective_peer,
                    "seller",
                    OnlinePackInfo{
                        .pack_id = result.trailer_pack_id,
                        .seller_id = effective_seller,
                        .title = tr_title,
                        .artist = artist_copy,
                        .media_type = result.media_type,
                        .is_trailer = true,
                        .cover_art_b64 = cover_art_copy,
                        .price_cents = 0,
                        .file_name = preview_track_copy.empty() ? file_name_copy : preview_track_copy,
                        .file_count = 1U,
                        .tags = result.tags,
                        .announced_at_unix = now_unix,
                        .seeder_online = true,
                    },
                    effective_seller,
                    effective_store);
            }
            presence_->announce_pack(
                result.pack_id,
                effective_peer,
                "seller",
                OnlinePackInfo{
                    .pack_id = result.pack_id,
                    .seller_id = effective_seller,
                    .title = title_copy,
                    .artist = artist_copy,
                    .media_type = result.media_type,
                    .is_trailer = result.is_trailer,
                    .trailer_pack_id = result.trailer_pack_id,
                    .cover_art_b64 = cover_art_copy,
                    .price_cents = price_cents_copy,
                    .description = description_copy,
                    .preview_track_rel_path = preview_track_copy,
                    .file_name = file_name_copy,
                    .file_count = file_count_copy,
                    .track_names = std::move(track_names_copy),
                    .tags = result.tags,
                    .announced_at_unix = now_unix,
                    .seeder_online = true,
                    .series_id = result.series_id,
                    .episode_number = result.episode_number,
                },
                effective_seller,
                effective_store);
        }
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
            .tags = result.tags,
            .series_id = result.series_id,
            .episode_number = result.episode_number,
            .notifications_sent = result.notifications_sent,
        });
}

asio::awaitable<HttpResponse> Router::handle_update_pack(
    const HttpRequest& req,
    std::string_view pack_id_sv) {
    UpdatePackRequest payload{};
    const auto parse_err = glz::read<glz::opts{.error_on_unknown_keys = false}>(payload, req.body());
    if (parse_err) {
        co_return make_error_response(
            http::status::bad_request,
            req,
            "invalid_json",
            "Malformed PUT /packs/:id JSON body");
    }

    const std::string pack_id = url_decode(pack_id_sv);
    const std::string body_uid = !payload.seller_id.empty() ? payload.seller_id : payload.user_id;
    const std::string seller_id = extract_request_user_id(req, body_uid);
    if (auto err_res = co_await require_valid_user_session(req, seller_id)) {
        co_return std::move(*err_res);
    }
    if (!is_valid_uuid(pack_id)) {
        co_return make_error_response(
            http::status::bad_request,
            req,
            "invalid_input",
            "seller_id and pack_id must be valid UUIDs");
    }

    if (ban_cache_) {
        std::string reason;
        if (ban_cache_->is_user_banned(seller_id, &reason)) {
            co_return make_error_response(
                http::status::forbidden,
                req,
                "user_banned",
                reason.empty() ? "Seller account is banned" : reason);
        }
    }

    const auto existing_owner = co_await ledger_db_.get_pack_seller_id(pack_id);
    if (existing_owner && !existing_owner->empty() && *existing_owner != seller_id) {
        co_return make_error_response(
            http::status::forbidden,
            req,
            "forbidden",
            "Only the pack creator can update this pack");
    }

    const std::string title_copy = payload.title;
    const std::string artist_copy = payload.artist;
    const std::string description_copy = payload.description;
    const std::string preview_track_copy = payload.preview_track_rel_path;
    const std::string cover_art_copy = payload.cover_art_b64;
    const std::string trailer_title_copy = payload.trailer_title;
    const std::string old_trailer_copy = payload.old_trailer_pack_id;
    const bool has_inline_trailer_copy = payload.has_inline_trailer;
    const std::int64_t price_cents_copy = payload.price_cents;
    const std::string file_name_copy = payload.file_name;
    const std::uint32_t file_count_copy = payload.file_count > 0U
        ? payload.file_count
        : (!payload.track_names.empty() ? static_cast<std::uint32_t>(payload.track_names.size()) : 1U);
    std::vector<std::string> track_names_copy = std::move(payload.track_names);

    const auto result = co_await ledger_db_.publish_pack_listing(PublishPackInput{
        .pack_id = pack_id,
        .seller_id = seller_id,
        .title = std::move(payload.title),
        .artist = std::move(payload.artist),
        .media_type = std::move(payload.media_type),
        .is_trailer = false,
        .trailer_pack_id = std::move(payload.trailer_pack_id),
        .price_cents = payload.price_cents,
        .description = description_copy,
        .cover_art_b64 = std::move(payload.cover_art_b64),
        .has_inline_trailer = has_inline_trailer_copy,
        .trailer_title = trailer_title_copy,
        .tags = std::move(payload.tags),
        .series_id = std::move(payload.series_id),
        .episode_number = payload.episode_number,
        .preview_track_rel_path = preview_track_copy,
        .file_name = file_name_copy,
        .file_count = file_count_copy,
        .track_names = track_names_copy,
    });

    if (result.status == LedgerStatus::SessionInvalidated) {
        co_return make_session_invalidated_response(req);
    }
    if (result.status == LedgerStatus::InvalidInput) {
        std::string_view code = "invalid_input";
        if (result.error_message.find("require a trailer") != std::string::npos) {
            code = "trailer_required";
        } else if (result.error_message.find("tag") != std::string::npos) {
            code = "tags_required";
        }
        co_return make_error_response(
            http::status::bad_request, req, code, result.error_message);
    }
    if (result.status != LedgerStatus::Ok) {
        co_return make_error_response(
            http::status::internal_server_error, req, "ledger_error", result.error_message);
    }

    (void)co_await ledger_db_.set_pack_mounted(seller_id, std::string(pack_id), false);

    bool store_still_open = false;
    if (presence_) {
        if (const auto live_store = presence_->resolve_live_store_identity(seller_id)) {
            store_still_open = true;
            const auto now_unix = std::chrono::duration_cast<std::chrono::seconds>(
                std::chrono::system_clock::now().time_since_epoch()).count();
            const std::string effective_peer = !live_store->peer_id.empty()
                ? live_store->peer_id
                : seller_id;
            const std::string effective_seller = !live_store->seller_id.empty()
                ? live_store->seller_id
                : seller_id;
            const std::string effective_store = !live_store->store_id.empty()
                ? live_store->store_id
                : effective_seller;

            if (!old_trailer_copy.empty() && old_trailer_copy != result.trailer_pack_id) {
                presence_->unannounce_pack(old_trailer_copy, effective_peer, "seller");
            }
            if (!result.trailer_pack_id.empty() && has_inline_trailer_copy) {
                const std::string tr_title = trailer_title_copy.empty()
                    ? (title_copy + (result.media_type == "MOVIE" ? " (Trailer)" : " (30s Preview)"))
                    : trailer_title_copy;
                presence_->announce_pack(
                    result.trailer_pack_id,
                    effective_peer,
                    "seller",
                    OnlinePackInfo{
                        .pack_id = result.trailer_pack_id,
                        .seller_id = effective_seller,
                        .title = tr_title,
                        .artist = artist_copy,
                        .media_type = result.media_type,
                        .is_trailer = true,
                        .cover_art_b64 = cover_art_copy,
                        .price_cents = 0,
                        .file_name = preview_track_copy.empty() ? file_name_copy : preview_track_copy,
                        .file_count = 1U,
                        .tags = result.tags,
                        .announced_at_unix = now_unix,
                        .seeder_online = true,
                    },
                    effective_seller,
                    effective_store,
                    true);
            }
            presence_->announce_pack(
                result.pack_id,
                effective_peer,
                "seller",
                OnlinePackInfo{
                    .pack_id = result.pack_id,
                    .seller_id = effective_seller,
                    .title = title_copy,
                    .artist = artist_copy,
                    .media_type = result.media_type,
                    .is_trailer = false,
                    .trailer_pack_id = result.trailer_pack_id,
                    .cover_art_b64 = cover_art_copy,
                    .price_cents = price_cents_copy,
                    .description = description_copy,
                    .preview_track_rel_path = preview_track_copy,
                    .file_name = file_name_copy,
                    .file_count = file_count_copy,
                    .track_names = std::move(track_names_copy),
                    .tags = result.tags,
                    .announced_at_unix = now_unix,
                    .seeder_online = true,
                    .series_id = result.series_id,
                    .episode_number = result.episode_number,
                },
                effective_seller,
                effective_store,
                true);
        }
    }

    co_return make_json_response(
        http::status::ok,
        req,
        UpdatePackResponse{
            .status = "updated",
            .pack_id = result.pack_id,
            .title = title_copy,
            .artist = artist_copy,
            .media_type = result.media_type,
            .price_cents = price_cents_copy,
            .description = description_copy,
            .trailer_pack_id = result.trailer_pack_id,
            .preview_track_rel_path = preview_track_copy,
            .tags = result.tags,
            .store_open = store_still_open,
        });
}

asio::awaitable<HttpResponse> Router::handle_unmount_pack(
    const HttpRequest& req,
    std::string_view pack_id) {
    UnmountPackRequest payload{};
    if (!req.body().empty()) {
        if (glz::read<glz::opts{.error_on_unknown_keys = false}>(payload, req.body())) {
            co_return make_error_response(
                http::status::bad_request,
                req,
                "invalid_json",
                "Malformed /packs/:id/unmount JSON body");
        }
    }

    const std::string body_uid = !payload.seller_id.empty() ? payload.seller_id : payload.user_id;
    const std::string seller_id = extract_request_user_id(req, body_uid);
    if (auto err_res = co_await require_valid_user_session(req, seller_id)) {
        co_return std::move(*err_res);
    }
    if (!is_valid_uuid(pack_id)) {
        co_return make_error_response(
            http::status::bad_request,
            req,
            "invalid_input",
            "seller_id and pack_id must be valid UUIDs");
    }

    if (ban_cache_) {
        std::string reason;
        if (ban_cache_->is_user_banned(seller_id, &reason)) {
            co_return make_error_response(
                http::status::forbidden,
                req,
                "user_banned",
                reason.empty() ? "Seller account is banned" : reason);
        }
    }

    (void)co_await ledger_db_.set_pack_mounted(seller_id, std::string(pack_id), false);

    bool store_still_open = false;
    if (presence_) {
        presence_->unannounce_pack(std::string(pack_id), seller_id, "seller");
        if (!payload.trailer_pack_id.empty() && is_valid_uuid(payload.trailer_pack_id)) {
            presence_->unannounce_pack(payload.trailer_pack_id, seller_id, "seller");
        }
        store_still_open = presence_->is_store_online(seller_id);
    }

    co_return make_json_response(
        http::status::ok,
        req,
        UnmountPackResponse{
            .status = "unmounted",
            .pack_id = std::string(pack_id),
            .seller_id = seller_id,
            .store_open = store_still_open,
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
    if (auto err_res = co_await require_valid_user_session(req, payload.buyer_id)) {
        co_return std::move(*err_res);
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
        case LedgerStatus::Conflict:
            co_return make_error_response(
                http::status::conflict, req, "already_owned", result.error_message);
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
    if (auto err_res = co_await require_valid_user_session(req, payload.buyer_id)) {
        co_return std::move(*err_res);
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
    if (auto err_res = co_await require_valid_user_session(req, payload.reporter_id)) {
        co_return std::move(*err_res);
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
    if (auto err_res = co_await require_valid_user_session(req, user_id)) {
        co_return std::move(*err_res);
    }
    if (auto err_res = co_await require_valid_user_session(req, user_id)) {
        co_return std::move(*err_res);
    }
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

asio::awaitable<HttpResponse> Router::handle_create_series(const HttpRequest& req) {
    CreateSeriesRequest payload{};
    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(payload, req.body())) {
        co_return make_error_response(
            http::status::bad_request, req, "invalid_json", "Malformed /series JSON body");
    }
    if (payload.creator_id.empty()) {
        const std::string_view hdr_uid = find_header_value(req, "X-User-Id");
        if (!hdr_uid.empty()) {
            payload.creator_id = std::string(hdr_uid);
        }
    }
    if (auto err_res = co_await require_valid_user_session(req, payload.creator_id)) {
        co_return std::move(*err_res);
    }
    if (ban_cache_) {
        std::string reason;
        if (ban_cache_->is_user_banned(payload.creator_id, &reason)) {
            co_return make_error_response(
                http::status::forbidden, req, "user_banned",
                reason.empty() ? "User account is banned" : reason);
        }
    }

    const auto result = co_await ledger_db_.create_series(CreateSeriesInput{
        .creator_id = std::move(payload.creator_id),
        .title = std::move(payload.title),
        .description = std::move(payload.description),
        .cover_url = std::move(payload.cover_url),
        .media_type = std::move(payload.media_type),
    });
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
        CreateSeriesResponse{
            .status = "created",
            .series = result.series,
        });
}

asio::awaitable<HttpResponse> Router::handle_list_series(const HttpRequest& req) {
    std::string viewer_id = url_decode(extract_query_param(req.target(), "user_id"));
    if (viewer_id.empty()) {
        viewer_id = url_decode(extract_query_param(req.target(), "buyer_id"));
    }
    if (viewer_id.empty()) {
        const std::string_view hdr_uid = find_header_value(req, "X-User-Id");
        if (!hdr_uid.empty()) {
            viewer_id = std::string(hdr_uid);
        }
    }
    const std::string creator_filter = url_decode(extract_query_param(req.target(), "creator_id"));
    const std::string media_filter = url_decode(extract_query_param(req.target(), "media_type"));

    const auto result = co_await ledger_db_.list_series(
        std::move(viewer_id),
        std::move(creator_filter),
        std::move(media_filter));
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
        SeriesListResponse{
            .series = result.series,
        });
}

asio::awaitable<HttpResponse> Router::handle_series_follow(
    const HttpRequest& req,
    std::string_view series_id,
    bool follow) {
    SeriesFollowRequest payload{};
    if (!req.body().empty()) {
        if (glz::read<glz::opts{.error_on_unknown_keys = false}>(payload, req.body())) {
            co_return make_error_response(
                http::status::bad_request, req, "invalid_json", "Malformed /series/follow JSON body");
        }
    }
    if (payload.user_id.empty()) {
        payload.user_id = url_decode(extract_query_param(req.target(), "user_id"));
    }
    if (payload.user_id.empty()) {
        const std::string_view hdr_uid = find_header_value(req, "X-User-Id");
        if (!hdr_uid.empty()) {
            payload.user_id = std::string(hdr_uid);
        }
    }
    if (auto err_res = co_await require_valid_user_session(req, payload.user_id)) {
        co_return std::move(*err_res);
    }
    if (ban_cache_) {
        std::string reason;
        if (ban_cache_->is_user_banned(payload.user_id, &reason)) {
            co_return make_error_response(
                http::status::forbidden, req, "user_banned",
                reason.empty() ? "User account is banned" : reason);
        }
    }

    const auto result = co_await ledger_db_.set_series_follow(
        std::string(series_id), std::move(payload.user_id), follow);
    switch (result.status) {
        case LedgerStatus::Ok:
            co_return make_json_response(
                http::status::ok,
                req,
                SeriesFollowResponse{
                    .status = follow ? "following" : "unfollowed",
                    .series_id = result.series_id,
                    .user_id = result.user_id,
                    .is_following = result.is_following,
                    .follower_count = result.follower_count,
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

asio::awaitable<HttpResponse> Router::handle_get_notifications(const HttpRequest& req) {
    std::string user_id = url_decode(extract_query_param(req.target(), "user_id"));
    if (user_id.empty()) {
        const std::string_view hdr_uid = find_header_value(req, "X-User-Id");
        if (!hdr_uid.empty()) {
            user_id = std::string(hdr_uid);
        }
    }
    if (user_id.empty() || !is_valid_uuid(user_id)) {
        co_return make_error_response(
            http::status::bad_request, req, "invalid_input", "Missing or invalid user_id query parameter");
    }
    if (auto err_res = co_await require_valid_user_session(req, user_id)) {
        co_return std::move(*err_res);
    }
    if (ban_cache_) {
        std::string reason;
        if (ban_cache_->is_user_banned(user_id, &reason)) {
            co_return make_error_response(
                http::status::forbidden, req, "user_banned",
                reason.empty() ? "User account is banned" : reason);
        }
    }

    const std::string unread_raw = to_upper_ascii(url_decode(extract_query_param(req.target(), "unread_only")));
    const bool unread_only = (unread_raw == "1" || unread_raw == "TRUE");

    const auto result = co_await ledger_db_.get_user_notifications(user_id, unread_only);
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
        NotificationsListResponse{
            .user_id = std::move(user_id),
            .unread_count = result.unread_count,
            .notifications = result.notifications,
        });
}

asio::awaitable<HttpResponse> Router::handle_mark_notifications_read(const HttpRequest& req) {
    MarkNotificationsReadRequest payload{};
    if (!req.body().empty()) {
        if (glz::read<glz::opts{.error_on_unknown_keys = false}>(payload, req.body())) {
            co_return make_error_response(
                http::status::bad_request, req, "invalid_json", "Malformed /notifications/read JSON body");
        }
    }
    if (payload.user_id.empty()) {
        payload.user_id = url_decode(extract_query_param(req.target(), "user_id"));
    }
    if (payload.user_id.empty()) {
        const std::string_view hdr_uid = find_header_value(req, "X-User-Id");
        if (!hdr_uid.empty()) {
            payload.user_id = std::string(hdr_uid);
        }
    }
    if (auto err_res = co_await require_valid_user_session(req, payload.user_id)) {
        co_return std::move(*err_res);
    }
    if (ban_cache_) {
        std::string reason;
        if (ban_cache_->is_user_banned(payload.user_id, &reason)) {
            co_return make_error_response(
                http::status::forbidden, req, "user_banned",
                reason.empty() ? "User account is banned" : reason);
        }
    }

    const auto result = co_await ledger_db_.mark_notifications_read(
        std::move(payload.user_id), std::move(payload.notification_id));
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
        MarkNotificationsReadResponse{
            .status = "ok",
            .marked_count = result.marked_count,
            .unread_count = result.unread_count,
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

asio::awaitable<HttpResponse> Router::handle_public_config(const HttpRequest& req) {
    std::string paystack_pk = !config_.paystack_public_key.empty()
        ? config_.paystack_public_key
        : get_env_or_empty("KAARBIT_PAYSTACK_PUBLIC_KEY");

    std::string fx_rate_str = config_.default_fx_rate_ngn;
    if (fx_rate_str.empty()) {
        fx_rate_str = get_env_or_empty("KAARBIT_FX_RATE_NGN");
    }
    double fx_rate = 1600.0;
    if (const auto fx_scaled = parse_fx_rate_scaled_1e4(fx_rate_str)) {
        fx_rate = static_cast<double>(*fx_scaled) / 10000.0;
    }

    std::string download_url = config_.client_download_url;
    if (download_url.empty()) {
        download_url = get_env_or_empty("KAARBIT_CLIENT_DOWNLOAD_URL");
    }
    if (download_url.empty()) {
        download_url = "https://github.com/kaarbit/kaarbit/releases/latest";
    }

    HttpResponse res = make_json_response(
        http::status::ok,
        req,
        PublicConfigResponse{
            .paystack_public_key = std::move(paystack_pk),
            .fx_rate_ngn = fx_rate,
            .client_download_url = std::move(download_url),
        });
    res.set(http::field::cache_control, "no-store");
    co_return res;
}

asio::awaitable<HttpResponse> Router::handle_store_web_ui(const HttpRequest& req) {
    std::vector<std::filesystem::path> candidates;
    if (!config_.store_web_html_path.empty()) {
        candidates.emplace_back(config_.store_web_html_path);
    }
    candidates.emplace_back("tools/store_web/index.html");
    candidates.emplace_back("../tools/store_web/index.html");
    candidates.emplace_back("../../tools/store_web/index.html");
#ifdef KAARBIT_SOURCE_DIR
    candidates.emplace_back(std::filesystem::path(KAARBIT_SOURCE_DIR) / "tools/store_web/index.html");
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
                res.keep_alive(req.keep_alive());
                res.body() = std::move(html);
                res.prepare_payload();
                co_return res;
            }
        }
    }

    co_return make_error_response(
        http::status::not_found, req, "not_found", "Web storefront HTML not found");
}

asio::awaitable<HttpResponse> Router::handle_brand_icon(const HttpRequest& req) {
    std::vector<std::filesystem::path> candidates;
    candidates.emplace_back("assets/kaarbit-icon.png");
    candidates.emplace_back("../assets/kaarbit-icon.png");
    candidates.emplace_back("../../assets/kaarbit-icon.png");
    candidates.emplace_back("../../../assets/kaarbit-icon.png");
#ifdef KAARBIT_SOURCE_DIR
    candidates.emplace_back(std::filesystem::path(KAARBIT_SOURCE_DIR) / "assets/kaarbit-icon.png");
#endif

    for (const auto& p : candidates) {
        std::error_code ec;
        if (std::filesystem::is_regular_file(p, ec)) {
            std::ifstream in(p, std::ios::binary);
            if (in) {
                std::string png_bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
                HttpResponse res{http::status::ok, req.version()};
                res.set(http::field::server, "kaarbit-control-plane/0.1");
                res.set(http::field::content_type, "image/png");
                res.set(http::field::cache_control, "public, max-age=86400");
                res.keep_alive(req.keep_alive());
                res.body() = std::move(png_bytes);
                res.prepare_payload();
                co_return res;
            }
        }
    }

    co_return make_error_response(
        http::status::not_found, req, "not_found", "Brand icon PNG not found");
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
