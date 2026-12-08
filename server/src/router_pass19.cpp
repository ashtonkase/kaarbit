#include "server/router.hpp"

#include <boost/beast/http/field.hpp>
#include <boost/beast/http/status.hpp>
#include <glaze/json.hpp>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace control_plane {

namespace asio = boost::asio;
namespace http = boost::beast::http;

namespace {

std::string_view trim_sv(std::string_view sv) noexcept {
    while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t' || sv.front() == '\r' || sv.front() == '\n')) {
        sv.remove_prefix(1);
    }
    while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t' || sv.back() == '\r' || sv.back() == '\n')) {
        sv.remove_suffix(1);
    }
    return sv;
}

std::string to_lower_sv(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (const char c : sv) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return out;
}

std::string_view find_hdr(const HttpRequest& req, std::string_view name) noexcept {
    const auto it = req.find(name);
    if (it == req.end()) {
        return {};
    }
    return it->value();
}

std::string_view get_query_param(std::string_view target, std::string_view key) noexcept {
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

std::string resolve_uid(const HttpRequest& req, std::string_view body_uid = {}) {
    if (!trim_sv(body_uid).empty()) {
        return std::string(trim_sv(body_uid));
    }
    const std::string_view q_uid = trim_sv(get_query_param(req.target(), "user_id"));
    if (!q_uid.empty()) {
        return std::string(q_uid);
    }
    const std::string_view q_cid = trim_sv(get_query_param(req.target(), "creator_id"));
    if (!q_cid.empty()) {
        return std::string(q_cid);
    }
    const std::string_view hdr_uid = trim_sv(find_hdr(req, "X-User-Id"));
    if (!hdr_uid.empty()) {
        return std::string(hdr_uid);
    }
    const std::string_view auth = trim_sv(find_hdr(req, "Authorization"));
    if (auth.size() > 7U && to_lower_sv(auth.substr(0, 7)) == "bearer ") {
        const std::string_view tok = trim_sv(auth.substr(7));
        if (!tok.empty()) {
            return std::string(tok);
        }
    }
    return {};
}

std::int32_t parse_i32_or(std::string_view sv, std::int32_t fallback) noexcept {
    std::int32_t val = fallback;
    const auto [ptr, ec] = std::from_chars(sv.data(), sv.data() + sv.size(), val);
    if (ec != std::errc{} || ptr != sv.data() + sv.size()) {
        return fallback;
    }
    return val;
}

template <typename T>
HttpResponse json_res(http::status status, const HttpRequest& req, const T& payload) {
    HttpResponse res{status, req.version()};
    res.set(http::field::server, "kaarbit-control-plane/0.1");
    res.set(http::field::content_type, "application/json");
    res.keep_alive(req.keep_alive());
    std::string body;
    if (glz::write_json(payload, body)) {
        res.result(http::status::internal_server_error);
        res.body() = R"({"error":"serialization_failed","detail":"Failed to serialize response JSON"})";
    } else {
        res.body() = std::move(body);
    }
    res.prepare_payload();
    return res;
}

HttpResponse err_res(
    http::status status,
    const HttpRequest& req,
    std::string error_code,
    std::string detail) {
    return json_res(
        status,
        req,
        ErrorResponse{
            .error = std::move(error_code),
            .detail = std::move(detail),
        });
}

std::int64_t parse_fx_1e4(std::string_view rate) noexcept {
    if (rate.empty()) {
        return 16000000LL;
    }
    std::int64_t whole = 0;
    std::int64_t frac = 0;
    int frac_digits = 0;
    bool in_frac = false;
    for (const char c : rate) {
        if (c == '.') {
            if (in_frac) return 16000000LL;
            in_frac = true;
            continue;
        }
        if (c < '0' || c > '9') {
            return 16000000LL;
        }
        if (!in_frac) {
            whole = whole * 10 + (c - '0');
        } else if (frac_digits < 4) {
            frac = frac * 10 + (c - '0');
            ++frac_digits;
        }
    }
    while (frac_digits < 4) {
        frac *= 10;
        ++frac_digits;
    }
    return whole * 10000LL + frac;
}

} // namespace

asio::awaitable<HttpResponse> Router::handle_add_wishlist(const HttpRequest& req) {
    WishlistRequest payload{};
    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(payload, req.body())) {
        co_return err_res(http::status::bad_request, req, "invalid_json", "Malformed /wishlist JSON body");
    }
    const std::string user_id = resolve_uid(req, payload.user_id);
    if (auto sess_err = co_await require_valid_user_session(req, user_id)) {
        co_return std::move(*sess_err);
    }

    const auto res = co_await ledger_db_.add_wishlist(
        user_id, payload.item_type, payload.pack_id, payload.track_index);
    if (res.status == LedgerStatus::InvalidInput) {
        co_return err_res(http::status::bad_request, req, "invalid_input", res.error_message);
    }
    if (res.status != LedgerStatus::Ok) {
        co_return err_res(http::status::internal_server_error, req, "db_error", res.error_message);
    }

    if (res.newly_added) {
        const auto recompute = co_await ledger_db_.recompute_spotlight_charts(
            config_.kaarbit_hosted_dir,
            config_.spotlight_top_songs,
            config_.spotlight_top_movies,
            config_.spotlight_grace_seconds);
        if (milestone_service_ != nullptr) {
            if (!res.seller_id.empty()) {
                (void)co_await milestone_service_->evaluate_after_wishlist(res.seller_id);
            }
            (void)co_await milestone_service_->evaluate_after_spotlight_recompute(recompute);
        }
        if (presence_) {
            (void)presence_->broadcast_spotlight_updated(payload.item_type);
        }
    }

    co_return json_res(
        http::status::ok,
        req,
        WishlistResponse{
            .status = "ok",
            .wishlisted = res.wishlisted,
            .wishlist_count = res.wishlist_count,
            .pack_id = payload.pack_id,
            .track_index = payload.track_index,
        });
}

asio::awaitable<HttpResponse> Router::handle_remove_wishlist(const HttpRequest& req) {
    WishlistRequest payload{};
    if (!req.body().empty()) {
        (void)glz::read<glz::opts{.error_on_unknown_keys = false}>(payload, req.body());
    }
    if (payload.pack_id.empty()) {
        payload.pack_id = std::string(get_query_param(req.target(), "pack_id"));
    }
    if (payload.track_index == 0) {
        const std::string_view q_ti = get_query_param(req.target(), "track_index");
        if (!q_ti.empty()) {
            payload.track_index = parse_i32_or(q_ti, 0);
        }
    }
    const std::string user_id = resolve_uid(req, payload.user_id);
    if (auto sess_err = co_await require_valid_user_session(req, user_id)) {
        co_return std::move(*sess_err);
    }

    const auto res = co_await ledger_db_.remove_wishlist(
        user_id, payload.pack_id, payload.track_index);
    if (res.status == LedgerStatus::InvalidInput) {
        co_return err_res(http::status::bad_request, req, "invalid_input", res.error_message);
    }
    if (res.status != LedgerStatus::Ok) {
        co_return err_res(http::status::internal_server_error, req, "db_error", res.error_message);
    }

    const auto recompute = co_await ledger_db_.recompute_spotlight_charts(
        config_.kaarbit_hosted_dir,
        config_.spotlight_top_songs,
        config_.spotlight_top_movies,
        config_.spotlight_grace_seconds);
    (void)recompute;
    if (presence_) {
        (void)presence_->broadcast_spotlight_updated("all");
    }

    co_return json_res(
        http::status::ok,
        req,
        WishlistResponse{
            .status = "ok",
            .wishlisted = false,
            .wishlist_count = res.wishlist_count,
            .pack_id = payload.pack_id,
            .track_index = payload.track_index,
        });
}

asio::awaitable<HttpResponse> Router::handle_list_wishlist(const HttpRequest& req) {
    const std::string user_id = resolve_uid(req);
    if (auto sess_err = co_await require_valid_user_session(req, user_id)) {
        co_return std::move(*sess_err);
    }
    const auto res = co_await ledger_db_.list_user_wishlists(user_id);
    if (res.status != LedgerStatus::Ok) {
        co_return err_res(http::status::internal_server_error, req, "db_error", res.error_message);
    }
    co_return json_res(
        http::status::ok,
        req,
        UserWishlistsResponse{
            .user_id = user_id,
            .items = res.items,
        });
}

asio::awaitable<HttpResponse> Router::handle_spotlight_preview_complete(const HttpRequest& req) {
    PreviewCompleteRequest payload{};
    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(payload, req.body())) {
        co_return err_res(http::status::bad_request, req, "invalid_json", "Malformed preview-complete JSON body");
    }
    const std::string user_id = resolve_uid(req, payload.user_id);
    if (auto sess_err = co_await require_valid_user_session(req, user_id)) {
        co_return std::move(*sess_err);
    }
    const std::string norm_type = to_lower_sv(payload.item_type);
    const std::int32_t required_secs = (norm_type == "movie") ? 120 : 30;
    if (payload.duration_seconds > 0 && payload.duration_seconds < required_secs) {
        co_return json_res(
            http::status::ok,
            req,
            SpotlightSignalResponse{.status = "ignored_short_preview", .recorded = false});
    }

    const auto sig = co_await ledger_db_.record_spotlight_signal(
        "preview_complete", user_id, payload.pack_id, payload.track_index, 2);
    if (sig.status == LedgerStatus::InvalidInput) {
        co_return err_res(http::status::bad_request, req, "invalid_input", sig.error_message);
    }
    if (sig.status != LedgerStatus::Ok) {
        co_return err_res(http::status::internal_server_error, req, "db_error", sig.error_message);
    }

    if (sig.recorded) {
        const auto recompute = co_await ledger_db_.recompute_spotlight_charts(
            config_.kaarbit_hosted_dir,
            config_.spotlight_top_songs,
            config_.spotlight_top_movies,
            config_.spotlight_grace_seconds);
        if (milestone_service_ != nullptr) {
            (void)co_await milestone_service_->evaluate_after_spotlight_recompute(recompute);
        }
        if (presence_) {
            (void)presence_->broadcast_spotlight_updated(norm_type == "movie" ? "movie" : "song");
        }
    }

    co_return json_res(
        http::status::ok,
        req,
        SpotlightSignalResponse{
            .status = "ok",
            .recorded = sig.recorded,
            .deduplicated = sig.deduplicated,
        });
}

asio::awaitable<HttpResponse> Router::handle_get_spotlight(const HttpRequest& req) {
    const std::string category = to_lower_sv(get_query_param(req.target(), "category"));
    const std::string norm_cat = (category == "movie") ? std::string("movie") : std::string("song");
    const std::int32_t cap = (norm_cat == "movie")
        ? config_.spotlight_top_movies
        : config_.spotlight_top_songs;
    const std::string viewer_id = resolve_uid(req);

    // Recompute/evict expired grace items on read so chart & hosting state are always fresh.
    const auto recompute = co_await ledger_db_.recompute_spotlight_charts(
        config_.kaarbit_hosted_dir,
        config_.spotlight_top_songs,
        config_.spotlight_top_movies,
        config_.spotlight_grace_seconds);
    if (recompute.status != LedgerStatus::Ok) {
        co_return err_res(http::status::internal_server_error, req, "spotlight_recompute_error", recompute.error_message);
    }
    if (milestone_service_ != nullptr) {
        (void)co_await milestone_service_->evaluate_after_spotlight_recompute(recompute);
    }

    const auto res = co_await ledger_db_.get_spotlight_chart(norm_cat, viewer_id, cap);
    if (res.status != LedgerStatus::Ok) {
        co_return err_res(http::status::internal_server_error, req, "db_error", res.error_message);
    }

    co_return json_res(
        http::status::ok,
        req,
        SpotlightChartResponse{
            .category = res.category,
            .cap = res.cap,
            .items = res.items,
        });
}

asio::awaitable<HttpResponse> Router::handle_get_hosted_spotlight(
    const HttpRequest& req,
    std::string_view pack_id) {
    const std::int32_t track_index = parse_i32_or(
        get_query_param(req.target(), "track_index"), 0);
    const auto hosted_path = co_await ledger_db_.get_hosted_spotlight_path(
        std::string(pack_id), track_index);
    if (!hosted_path.has_value()) {
        co_return err_res(
            http::status::not_found,
            req,
            "not_kaarbit_hosted",
            "Pack is not currently in KAARBIT_HOSTED Spotlight mode");
    }

    std::ifstream ifs(*hosted_path, std::ios::binary);
    if (!ifs.is_open()) {
        co_return err_res(
            http::status::not_found,
            req,
            "hosted_file_missing",
            "Hosted file not found on disk");
    }
    std::ostringstream ss;
    ss << ifs.rdbuf();

    HttpResponse res{http::status::ok, req.version()};
    res.set(http::field::server, "kaarbit-control-plane/0.1");
    res.set(http::field::content_type, "application/json");
    res.set("X-Kaarbit-Serving-Mode", "KAARBIT_HOSTED");
    res.keep_alive(req.keep_alive());
    res.body() = ss.str();
    res.prepare_payload();
    co_return res;
}

asio::awaitable<HttpResponse> Router::handle_creator_spotlight_status(const HttpRequest& req) {
    const std::string creator_id = resolve_uid(req);
    if (auto sess_err = co_await require_valid_user_session(req, creator_id)) {
        co_return std::move(*sess_err);
    }
    const auto res = co_await ledger_db_.get_creator_spotlight_status(
        creator_id, config_.spotlight_top_songs, config_.spotlight_top_movies);
    if (res.status != LedgerStatus::Ok) {
        co_return err_res(http::status::internal_server_error, req, "db_error", res.error_message);
    }
    co_return json_res(
        http::status::ok,
        req,
        CreatorSpotlightStatusResponse{
            .creator_id = creator_id,
            .items = res.items,
        });
}

asio::awaitable<HttpResponse> Router::handle_get_uncelebrated_milestones(const HttpRequest& req) {
    const std::string creator_id = resolve_uid(req);
    if (auto sess_err = co_await require_valid_user_session(req, creator_id)) {
        co_return std::move(*sess_err);
    }
    const auto res = co_await ledger_db_.get_uncelebrated_milestones(creator_id);
    if (res.status != LedgerStatus::Ok) {
        co_return err_res(http::status::internal_server_error, req, "db_error", res.error_message);
    }
    std::vector<MilestoneApiItem> items;
    items.reserve(res.milestones.size());
    for (const auto& m : res.milestones) {
        const MilestoneDisplayCopy copy = milestone_display_copy(m.milestone_key, m.metadata_json);
        items.push_back(MilestoneApiItem{
            .id = m.id,
            .creator_id = m.creator_id,
            .milestone_key = m.milestone_key,
            .headline = copy.headline,
            .subtitle = copy.subtitle,
            .metadata_json = m.metadata_json,
            .unlocked_at_utc = m.unlocked_at_utc,
        });
    }
    co_return json_res(
        http::status::ok,
        req,
        UncelebratedMilestonesResponse{
            .creator_id = creator_id,
            .milestones = std::move(items),
        });
}

asio::awaitable<HttpResponse> Router::handle_celebrate_milestone(
    const HttpRequest& req,
    std::string_view milestone_id) {
    const std::string creator_id = resolve_uid(req);
    if (auto sess_err = co_await require_valid_user_session(req, creator_id)) {
        co_return std::move(*sess_err);
    }
    const auto st = co_await ledger_db_.mark_milestone_celebrated(
        std::string(milestone_id), creator_id);
    if (st == LedgerStatus::InvalidInput) {
        co_return err_res(http::status::bad_request, req, "invalid_input", "Invalid milestone ID");
    }
    if (st == LedgerStatus::NotFound) {
        co_return err_res(http::status::not_found, req, "not_found", "Milestone not found");
    }
    if (st != LedgerStatus::Ok) {
        co_return err_res(http::status::internal_server_error, req, "db_error", "Failed to update milestone");
    }
    co_return json_res(
        http::status::ok,
        req,
        CelebrateMilestoneResponse{
            .status = "celebrated",
            .milestone_id = std::string(milestone_id),
        });
}

asio::awaitable<HttpResponse> Router::handle_verify_bank_account(const HttpRequest& req) {
    VerifyBankAccountRequest payload{};
    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(payload, req.body())) {
        co_return err_res(http::status::bad_request, req, "invalid_json", "Malformed bank account JSON body");
    }
    const std::string creator_id = resolve_uid(req, payload.creator_id);
    if (auto sess_err = co_await require_valid_user_session(req, creator_id)) {
        co_return std::move(*sess_err);
    }
    if (payout_engine_ == nullptr) {
        co_return err_res(http::status::internal_server_error, req, "engine_unavailable", "Payout engine unavailable");
    }
    const auto res = co_await payout_engine_->verify_and_save_bank_account(
        creator_id, payload.bank_code, payload.account_number);
    if (res.status == LedgerStatus::InvalidInput) {
        co_return err_res(http::status::bad_request, req, "bank_verification_failed", res.error_message);
    }
    if (res.status != LedgerStatus::Ok) {
        co_return err_res(http::status::internal_server_error, req, "db_error", res.error_message);
    }
    co_return json_res(
        http::status::ok,
        req,
        VerifyBankAccountResponse{
            .status = "verified",
            .bank_account = res.account,
        });
}

asio::awaitable<HttpResponse> Router::handle_get_bank_account(const HttpRequest& req) {
    const std::string creator_id = resolve_uid(req);
    if (auto sess_err = co_await require_valid_user_session(req, creator_id)) {
        co_return std::move(*sess_err);
    }
    const auto res = co_await ledger_db_.get_creator_bank_account(creator_id);
    if (res.status == LedgerStatus::DatabaseError) {
        co_return err_res(http::status::internal_server_error, req, "db_error", res.error_message);
    }
    co_return json_res(
        http::status::ok,
        req,
        VerifyBankAccountResponse{
            .status = res.account.status,
            .bank_account = res.account,
        });
}

asio::awaitable<HttpResponse> Router::handle_queue_payout(const HttpRequest& req) {
    QueuePayoutRequest payload{};
    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(payload, req.body())) {
        co_return err_res(http::status::bad_request, req, "invalid_json", "Malformed payout request JSON");
    }
    const std::string creator_id = resolve_uid(req, payload.creator_id);
    if (auto sess_err = co_await require_valid_user_session(req, creator_id)) {
        co_return std::move(*sess_err);
    }

    const std::int64_t fx_scaled = parse_fx_1e4(config_.default_fx_rate_ngn);
    std::int64_t amount_cents = payload.amount_cents;
    std::int64_t amount_kobo = payload.amount_kobo;
    if (amount_cents > 0 && amount_kobo <= 0) {
        amount_kobo = (amount_cents * fx_scaled) / 10000LL;
    } else if (amount_kobo > 0 && amount_cents <= 0) {
        amount_cents = (amount_kobo * 10000LL) / fx_scaled;
    }

    const auto res = co_await ledger_db_.queue_payout(
        creator_id, amount_kobo, amount_cents, payload.currency);
    if (res.status == LedgerStatus::InsufficientFunds) {
        co_return err_res(http::status::payment_required, req, "insufficient_funds", res.error_message);
    }
    if (res.status == LedgerStatus::InvalidInput) {
        co_return err_res(http::status::bad_request, req, "invalid_input", res.error_message);
    }
    if (res.status != LedgerStatus::Ok) {
        co_return err_res(http::status::internal_server_error, req, "db_error", res.error_message);
    }
    co_return json_res(
        http::status::ok,
        req,
        QueuePayoutResponse{
            .status = "queued",
            .payout = res.payout,
        });
}

asio::awaitable<HttpResponse> Router::handle_list_payouts(const HttpRequest& req) {
    const std::string creator_id = resolve_uid(req);
    if (auto sess_err = co_await require_valid_user_session(req, creator_id)) {
        co_return std::move(*sess_err);
    }
    const auto res = co_await ledger_db_.list_creator_payouts(creator_id);
    if (res.status != LedgerStatus::Ok) {
        co_return err_res(http::status::internal_server_error, req, "db_error", res.error_message);
    }
    co_return json_res(
        http::status::ok,
        req,
        PayoutsDashboardResponse{
            .creator_id = creator_id,
            .bank_account = res.bank_account,
            .payable_cents = res.payable_cents,
            .payout_hold_cents = res.payout_hold_cents,
            .payouts = res.payouts,
        });
}

asio::awaitable<HttpResponse> Router::handle_paystack_approve_transfer(const HttpRequest& req) {
    std::string_view sig = find_hdr(req, "Paystack-Signature");
    if (sig.empty()) {
        sig = find_hdr(req, "x-paystack-signature");
    }
    if (!verify_paystack_signature(sig, config_.paystack_secret_key, req.body())) {
        co_return err_res(
            http::status::unauthorized,
            req,
            "invalid_signature",
            "Paystack-Signature verification failed");
    }

    PaystackApproveTransferRequest payload{};
    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(payload, req.body()) ||
        payload.reference.empty() || payload.amount <= 0) {
        co_return err_res(
            http::status::bad_request,
            req,
            "invalid_input",
            "Transfer approval requires valid reference and positive amount");
    }

    const bool approved = co_await ledger_db_.approve_paystack_transfer(
        payload.reference, payload.amount);
    if (!approved) {
        co_return err_res(
            http::status::bad_request,
            req,
            "transfer_not_approved",
            "No matching payout in SUBMITTING or PENDING state");
    }

    co_return json_res(
        http::status::ok,
        req,
        PaystackApproveTransferResponse{
            .status = "approved",
            .reference = payload.reference,
        });
}

} // namespace control_plane
