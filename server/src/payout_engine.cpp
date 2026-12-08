#include "server/payout_engine.hpp"

#include "server/async_http_client.hpp"

#include <boost/asio/as_tuple.hpp>
#include <boost/asio/co_spawn.hpp>
#include <boost/asio/detached.hpp>
#include <boost/asio/use_awaitable.hpp>
#include <glaze/json.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace control_plane {

namespace asio = boost::asio;
namespace http = boost::beast::http;

namespace payout_detail {

struct PaystackResolveData {
    std::string account_number;
    std::string account_name;
};

struct PaystackResolveResponse {
    bool status{false};
    std::string message;
    PaystackResolveData data{};
};

struct PaystackCreateRecipientRequest {
    std::string type{"nuban"};
    std::string name;
    std::string account_number;
    std::string bank_code;
    std::string currency{"NGN"};
};

struct PaystackRecipientData {
    std::string recipient_code;
};

struct PaystackCreateRecipientResponse {
    bool status{false};
    std::string message;
    PaystackRecipientData data{};
};

struct PaystackInitiateTransferRequest {
    std::string source{"balance"};
    std::int64_t amount{0};
    std::string recipient;
    std::string reference;
    std::string currency{"NGN"};
    std::string reason;
};

struct PaystackTransferData {
    std::string reference;
    std::string transfer_code;
    std::string status;
    std::string gateway_response;
    std::string message;
};

struct PaystackTransferResponse {
    bool status{false};
    std::string message;
    PaystackTransferData data{};
};

} // namespace payout_detail

namespace {

using payout_detail::PaystackCreateRecipientRequest;
using payout_detail::PaystackCreateRecipientResponse;
using payout_detail::PaystackInitiateTransferRequest;
using payout_detail::PaystackResolveResponse;
using payout_detail::PaystackTransferResponse;

std::string to_lower_str(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (const char c : sv) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return out;
}

bool contains_ci(std::string_view haystack, std::string_view needle) {
    const std::string h = to_lower_str(haystack);
    const std::string n = to_lower_str(needle);
    return h.find(n) != std::string::npos;
}

bool is_liquidity_error(std::string_view msg) {
    return contains_ci(msg, "insufficient") ||
           contains_ci(msg, "balance") ||
           contains_ci(msg, "low_balance");
}

bool is_invalid_account_error(std::string_view msg) {
    return contains_ci(msg, "invalid account") ||
           contains_ci(msg, "account not found") ||
           contains_ci(msg, "invalid_account") ||
           contains_ci(msg, "resolve") ||
           contains_ci(msg, "recipient");
}

std::string format_ngn_kobo(std::int64_t kobo) {
    const std::int64_t naira = kobo / 100LL;
    const std::int64_t rem = kobo % 100LL;
    return std::string("\xE2\x82\xA6") + std::to_string(naira) + (rem < 10 ? ".0" : ".") + std::to_string(rem);
}

} // namespace

PayoutEngine::PayoutEngine(
    asio::any_io_executor executor,
    const ServerConfig& config,
    LedgerDb& ledger_db,
    std::shared_ptr<PresenceService> presence,
    MilestoneService& milestone_service)
    : executor_(std::move(executor)),
      config_(config),
      ledger_db_(ledger_db),
      presence_(std::move(presence)),
      milestone_service_(milestone_service),
      worker_timer_(executor_),
      reconcile_timer_(executor_) {}

std::string PayoutEngine::paystack_base_url() const {
    std::string base = config_.paystack_api_base_url.empty()
        ? std::string("https://api.paystack.co")
        : config_.paystack_api_base_url;
    while (!base.empty() && base.back() == '/') {
        base.pop_back();
    }
    return base;
}

void PayoutEngine::start() {
    if (!config_.enable_background_workers) {
        return;
    }
    bool expected = false;
    if (!running_.compare_exchange_strong(expected, true)) {
        return;
    }

    asio::co_spawn(executor_, worker_loop(), asio::detached);
    asio::co_spawn(executor_, reconcile_loop(), asio::detached);
}

void PayoutEngine::stop() {
    running_.store(false, std::memory_order_relaxed);
    worker_timer_.cancel();
    reconcile_timer_.cancel();
}

asio::awaitable<void> PayoutEngine::worker_loop() {
    const auto interval = std::chrono::milliseconds(
        std::max<std::int64_t>(200, config_.payout_worker_interval_ms));
    while (running_.load(std::memory_order_relaxed)) {
        worker_timer_.expires_after(interval);
        auto [ec] = co_await worker_timer_.async_wait(asio::as_tuple(asio::use_awaitable));
        if (ec || !running_.load(std::memory_order_relaxed)) {
            break;
        }
        (void)co_await recover_stuck_submitting_payouts();
        (void)co_await process_one_queued_payout();
    }
    co_return;
}

asio::awaitable<void> PayoutEngine::reconcile_loop() {
    const auto interval = std::chrono::seconds(
        std::max<std::int64_t>(5, config_.payout_reconcile_interval_seconds));
    while (running_.load(std::memory_order_relaxed)) {
        reconcile_timer_.expires_after(interval);
        auto [ec] = co_await reconcile_timer_.async_wait(asio::as_tuple(asio::use_awaitable));
        if (ec || !running_.load(std::memory_order_relaxed)) {
            break;
        }
        (void)co_await reconcile_stale_pending_payouts();
    }
    co_return;
}

asio::awaitable<VerifyBankAccountResult> PayoutEngine::verify_and_save_bank_account(
    const std::string& creator_id,
    const std::string& bank_code,
    const std::string& account_number) {
    VerifyBankAccountResult out{};
    if (!is_valid_uuid(creator_id) || bank_code.empty() || account_number.empty()) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "creator_id, bank_code, and account_number are required";
        co_return out;
    }

    if (config_.paystack_secret_key.empty()) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "KAARBIT_PAYSTACK_SECRET_KEY is not configured";
        co_return out;
    }

    const std::string base = paystack_base_url();
    const std::vector<std::pair<std::string, std::string>> auth_headers = {
        {"Authorization", "Bearer " + config_.paystack_secret_key},
    };

    // 1. Resolve bank account via Paystack GET /bank/resolve
    const std::string resolve_url =
        base + "/bank/resolve?account_number=" + account_number + "&bank_code=" + bank_code;
    const auto resolve_http = co_await async_http_request(
        executor_, http::verb::get, resolve_url, {}, auth_headers);
    if (!resolve_http.transport_ok || resolve_http.status_code < 200 || resolve_http.status_code >= 300) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = resolve_http.transport_ok
            ? ("Paystack bank resolve failed (HTTP " + std::to_string(resolve_http.status_code) + ")")
            : resolve_http.error_message;
        co_return out;
    }

    PaystackResolveResponse resolve_body{};
    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(resolve_body, resolve_http.body) ||
        !resolve_body.status || resolve_body.data.account_name.empty()) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = resolve_body.message.empty()
            ? "Could not resolve bank account with Paystack"
            : resolve_body.message;
        co_return out;
    }

    // 2. Create Paystack Transfer Recipient via POST /transferrecipient
    PaystackCreateRecipientRequest rcpt_req{
        .type = "nuban",
        .name = resolve_body.data.account_name,
        .account_number = account_number,
        .bank_code = bank_code,
        .currency = "NGN",
    };
    std::string rcpt_json;
    (void)glz::write_json(rcpt_req, rcpt_json);

    const auto rcpt_http = co_await async_http_request(
        executor_, http::verb::post, base + "/transferrecipient", std::move(rcpt_json), auth_headers);
    if (!rcpt_http.transport_ok || rcpt_http.status_code < 200 || rcpt_http.status_code >= 300) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = rcpt_http.transport_ok
            ? ("Paystack transferrecipient failed (HTTP " + std::to_string(rcpt_http.status_code) + ")")
            : rcpt_http.error_message;
        co_return out;
    }

    PaystackCreateRecipientResponse rcpt_body{};
    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(rcpt_body, rcpt_http.body) ||
        !rcpt_body.status || rcpt_body.data.recipient_code.empty()) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = rcpt_body.message.empty()
            ? "Paystack did not return a recipient_code"
            : rcpt_body.message;
        co_return out;
    }

    // 3. Persist VERIFIED bank account
    const auto saved = co_await ledger_db_.upsert_creator_bank_account(
        creator_id,
        bank_code,
        account_number,
        resolve_body.data.account_name,
        rcpt_body.data.recipient_code,
        "VERIFIED");
    out.status = saved.status;
    out.error_message = saved.error_message;
    out.account = saved.account;
    co_return out;
}

asio::awaitable<void> PayoutEngine::submit_payout_record(const PayoutRecord& payout) {
    if (config_.paystack_secret_key.empty()) {
        (void)co_await ledger_db_.defer_payout_for_liquidity(
            payout.id, "KAARBIT_PAYSTACK_SECRET_KEY not configured");
        co_return;
    }

    PaystackInitiateTransferRequest req{
        .source = "balance",
        .amount = payout.amount_kobo,
        .recipient = payout.recipient_code,
        .reference = payout.reference,
        .currency = payout.currency.empty() ? std::string("NGN") : payout.currency,
        .reason = "KAARBIT Creator Payout",
    };
    std::string json_body;
    (void)glz::write_json(req, json_body);

    const auto http_res = co_await async_http_request(
        executor_,
        http::verb::post,
        paystack_base_url() + "/transfer",
        std::move(json_body),
        {{"Authorization", "Bearer " + config_.paystack_secret_key}});

    if (!http_res.transport_ok) {
        // Leave in SUBMITTING so stuck recovery calls GET /transfer/verify/{reference} first!
        co_return;
    }

    PaystackTransferResponse body{};
    (void)glz::read<glz::opts{.error_on_unknown_keys = false}>(body, http_res.body);

    if (http_res.status_code >= 200 && http_res.status_code < 300 && body.status) {
        const std::string st = to_lower_str(body.data.status);
        if (st == "success") {
            co_await handle_transfer_webhook(
                "transfer.success", payout.reference, body.data.transfer_code, {}, false);
        } else {
            (void)co_await ledger_db_.mark_payout_pending(payout.id, body.data.transfer_code);
            if (presence_) {
                (void)presence_->notify_payout_event(
                    payout.creator_id, payout.id, "PENDING", payout.reference, "Transfer submitted to Paystack");
            }
        }
        co_return;
    }

    const std::string err_msg = !body.message.empty()
        ? body.message
        : ("Paystack transfer HTTP " + std::to_string(http_res.status_code));

    if (is_liquidity_error(err_msg)) {
        (void)co_await ledger_db_.defer_payout_for_liquidity(payout.id, err_msg);
        co_return;
    }

    if (http_res.status_code >= 400 && http_res.status_code < 500) {
        const bool invalid_acct = is_invalid_account_error(err_msg);
        (void)co_await handle_transfer_webhook(
            "transfer.failed", payout.reference, body.data.transfer_code, err_msg, invalid_acct);
    }
    co_return;
}

asio::awaitable<bool> PayoutEngine::process_one_queued_payout() {
    const auto claimed = co_await ledger_db_.claim_next_queued_payout_for_submit(
        config_.default_fx_rate_ngn);
    if (!claimed.ok || !claimed.found) {
        co_return false;
    }
    co_await submit_payout_record(claimed.payout);
    co_return true;
}

asio::awaitable<PayoutEngine::PaystackVerifyResult> PayoutEngine::verify_transfer_with_paystack(
    const std::string& reference) {
    PaystackVerifyResult out{};
    if (config_.paystack_secret_key.empty() || reference.empty()) {
        co_return out;
    }

    const auto http_res = co_await async_http_request(
        executor_,
        http::verb::get,
        paystack_base_url() + "/transfer/verify/" + reference,
        {},
        {{"Authorization", "Bearer " + config_.paystack_secret_key}});
    if (!http_res.transport_ok) {
        co_return out;
    }
    if (http_res.status_code == 404) {
        out.outcome = VerifyOutcome::NotFound404;
        co_return out;
    }

    PaystackTransferResponse body{};
    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(body, http_res.body)) {
        co_return out;
    }
    out.transfer_code = body.data.transfer_code;
    out.reason = !body.data.gateway_response.empty() ? body.data.gateway_response : body.message;
    out.is_invalid_account = is_invalid_account_error(out.reason);

    const std::string st = to_lower_str(body.data.status);
    if (st == "success") {
        out.outcome = VerifyOutcome::Success;
    } else if (st == "reversed") {
        out.outcome = VerifyOutcome::Reversed;
    } else if (st == "failed" || st == "abandoned") {
        out.outcome = VerifyOutcome::Failed;
    } else if (http_res.status_code >= 200 && http_res.status_code < 300) {
        out.outcome = VerifyOutcome::Pending;
    }
    co_return out;
}

asio::awaitable<std::int32_t> PayoutEngine::recover_stuck_submitting_payouts() {
    const auto stuck = co_await ledger_db_.list_stuck_submitting_payouts(
        config_.payout_submitting_timeout_seconds);
    std::int32_t handled = 0;
    for (const auto& p : stuck) {
        const auto ver = co_await verify_transfer_with_paystack(p.reference);
        switch (ver.outcome) {
            case VerifyOutcome::NotFound404:
                co_await submit_payout_record(p);
                ++handled;
                break;
            case VerifyOutcome::Success:
                (void)co_await handle_transfer_webhook(
                    "transfer.success", p.reference, ver.transfer_code, {}, false);
                ++handled;
                break;
            case VerifyOutcome::Pending:
                (void)co_await ledger_db_.mark_payout_pending(p.id, ver.transfer_code);
                ++handled;
                break;
            case VerifyOutcome::Failed:
                (void)co_await handle_transfer_webhook(
                    "transfer.failed", p.reference, ver.transfer_code, ver.reason, ver.is_invalid_account);
                ++handled;
                break;
            case VerifyOutcome::Reversed:
                (void)co_await handle_transfer_webhook(
                    "transfer.reversed", p.reference, ver.transfer_code, ver.reason, true);
                ++handled;
                break;
            case VerifyOutcome::Error:
                break;
        }
    }
    co_return handled;
}

asio::awaitable<std::int32_t> PayoutEngine::reconcile_stale_pending_payouts() {
    const auto stale = co_await ledger_db_.list_stale_pending_payouts(
        config_.payout_reconcile_min_age_seconds);
    std::int32_t reconciled = 0;
    for (const auto& p : stale) {
        const auto ver = co_await verify_transfer_with_paystack(p.reference);
        if (ver.outcome == VerifyOutcome::Success) {
            (void)co_await handle_transfer_webhook(
                "transfer.success", p.reference, ver.transfer_code, {}, false);
            ++reconciled;
        } else if (ver.outcome == VerifyOutcome::Failed) {
            (void)co_await handle_transfer_webhook(
                "transfer.failed", p.reference, ver.transfer_code, ver.reason, ver.is_invalid_account);
            ++reconciled;
        } else if (ver.outcome == VerifyOutcome::Reversed) {
            (void)co_await handle_transfer_webhook(
                "transfer.reversed", p.reference, ver.transfer_code, ver.reason, true);
            ++reconciled;
        }
    }
    co_return reconciled;
}

asio::awaitable<PayoutMutationResult> PayoutEngine::handle_transfer_webhook(
    const std::string& event_type,
    const std::string& reference,
    const std::string& transfer_code,
    const std::string& reason,
    bool is_invalid_account) {
    if (event_type == "transfer.success") {
        const auto res = co_await ledger_db_.settle_payout_paid(
            reference, transfer_code, config_.default_fx_rate_ngn);
        if (res.status == LedgerStatus::Ok && !res.idempotent_replay) {
            if (presence_) {
                (void)presence_->notify_payout_event(
                    res.payout.creator_id,
                    res.payout.id,
                    "PAID",
                    res.payout.reference,
                    "Payout settled");
            }
            (void)co_await milestone_service_.evaluate_after_payout(
                res.payout.creator_id, format_ngn_kobo(res.payout.amount_kobo));
        }
        co_return res;
    }

    if (event_type == "transfer.failed") {
        const bool invalid = is_invalid_account || is_invalid_account_error(reason);
        const auto res = co_await ledger_db_.handle_payout_failed(
            reference, reason, invalid, config_.default_fx_rate_ngn);
        if (res.status == LedgerStatus::Ok && !res.idempotent_replay && presence_) {
            (void)presence_->notify_payout_event(
                res.payout.creator_id,
                res.payout.id,
                res.payout.status,
                res.payout.reference,
                reason);
        }
        co_return res;
    }

    if (event_type == "transfer.reversed") {
        const auto res = co_await ledger_db_.handle_payout_reversed(
            reference, reason, config_.default_fx_rate_ngn);
        if (res.status == LedgerStatus::Ok && !res.idempotent_replay && presence_) {
            (void)presence_->notify_payout_event(
                res.payout.creator_id,
                res.payout.id,
                "REVERSED",
                res.payout.reference,
                reason);
        }
        co_return res;
    }

    co_return PayoutMutationResult{
        .status = LedgerStatus::InvalidInput,
        .error_message = "Unsupported transfer event",
    };
}

} // namespace control_plane
