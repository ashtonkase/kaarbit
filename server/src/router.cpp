#include "server/router.hpp"

#include "server/crypto.hpp"

#include <boost/beast/http/field.hpp>
#include <boost/beast/http/status.hpp>
#include <boost/beast/http/verb.hpp>
#include <glaze/json.hpp>

#include <array>
#include <string>
#include <string_view>
#include <utility>

namespace control_plane {

namespace asio = boost::asio;
namespace http = boost::beast::http;

namespace {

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

std::string_view strip_query(std::string_view target) noexcept {
    const std::size_t q = target.find('?');
    return (q == std::string_view::npos) ? target : target.substr(0, q);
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

} // namespace

Router::Router(
    const ServerConfig& config,
    LedgerDb& ledger_db,
    std::shared_ptr<PresenceService> presence)
    : config_(config),
      ledger_db_(ledger_db),
      presence_(std::move(presence)) {}

asio::awaitable<HttpResponse> Router::dispatch(const HttpRequest& req) {
    using HandlerFn = asio::awaitable<HttpResponse> (Router::*)(const HttpRequest&);
    struct RouteEntry {
        http::verb method;
        std::string_view path;
        HandlerFn handler;
    };

    // Static zero-allocation std::string_view dispatch table.
    static constexpr std::array<RouteEntry, 5> kRoutes = {{
        {http::verb::post, "/webhook/paddle", &Router::handle_paddle_webhook},
        {http::verb::get, "/stores/online", &Router::handle_stores_online},
        {http::verb::post, "/buy", &Router::handle_buy},
        {http::verb::post, "/relay/claim", &Router::handle_relay_claim},
        {http::verb::get, "/wallet/balance", &Router::handle_wallet_balance},
    }};

    const std::string_view path = strip_query(req.target());
    const http::verb method = req.method();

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

    const auto result = co_await presence_->list_online_stores();
    if (!result.ok) {
        co_return make_error_response(
            http::status::service_unavailable,
            req,
            "redis_unavailable",
            result.error_message);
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

    const std::string fx_rate =
        payload.fx_rate_ngn.empty() ? config_.default_fx_rate_ngn : payload.fx_rate_ngn;

    const auto result = co_await ledger_db_.purchase_pack(
        payload.buyer_id,
        payload.seller_id,
        payload.pack_id,
        payload.amount_cents,
        fx_rate);

    switch (result.status) {
        case LedgerStatus::Ok:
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

} // namespace control_plane
