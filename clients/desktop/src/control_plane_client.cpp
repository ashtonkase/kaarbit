#include "desktop/control_plane_client.hpp"

#include <boost/asio/connect.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/beast/core/flat_buffer.hpp>
#include <boost/beast/core/tcp_stream.hpp>
#include <boost/beast/http/field.hpp>
#include <boost/beast/http/message.hpp>
#include <boost/beast/http/read.hpp>
#include <boost/beast/http/string_body.hpp>
#include <boost/beast/http/verb.hpp>
#include <boost/beast/http/write.hpp>
#include <glaze/json.hpp>
#include <sodium.h>

#include <array>
#include <cctype>
#include <chrono>
#include <mutex>
#include <string_view>

namespace desktop {

struct RegisterUserReq {
    std::string user_id;
    std::string display_name;
    std::string email;
};

struct OpenStoreReq {
    std::string store_id;
    std::string seller_id;
    std::string peer_id;
    std::string store_name;
    std::string store_icon_b64;
};

struct CloseStoreReq {
    std::string store_id;
    std::string seller_id;
};

namespace asio = boost::asio;
namespace beast = boost::beast;
namespace http = beast::http;

namespace {

void ensure_sodium_once() {
    static std::once_flag flag;
    std::call_once(flag, []() {
        (void)sodium_init();
    });
}

std::string bytes_to_hex(const unsigned char* data, std::size_t len) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(len * 2U);
    for (std::size_t i = 0; i < len; ++i) {
        out.push_back(kHex[(data[i] >> 4U) & 0x0FU]);
        out.push_back(kHex[data[i] & 0x0FU]);
    }
    return out;
}

std::string compute_paddle_sig(
    const std::string& secret,
    const std::string& ts,
    const std::string& body) {
    ensure_sodium_once();
    const std::string signed_payload = ts + ":" + body;

    crypto_auth_hmacsha256_state state{};
    crypto_auth_hmacsha256_init(
        &state,
        reinterpret_cast<const unsigned char*>(secret.data()),
        secret.size());
    crypto_auth_hmacsha256_update(
        &state,
        reinterpret_cast<const unsigned char*>(signed_payload.data()),
        signed_payload.size());
    std::array<unsigned char, crypto_auth_hmacsha256_BYTES> mac{};
    crypto_auth_hmacsha256_final(&state, mac.data());
    return "ts=" + ts + ";h1=" + bytes_to_hex(mac.data(), mac.size());
}

std::string url_encode(std::string_view value) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(value.size() * 2U);
    for (const unsigned char c : value) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(static_cast<char>(c));
        } else if (c == ' ') {
            out.push_back('+');
        } else {
            out.push_back('%');
            out.push_back(kHex[(c >> 4U) & 0x0FU]);
            out.push_back(kHex[c & 0x0FU]);
        }
    }
    return out;
}

} // namespace

ControlPlaneClient::ControlPlaneClient(std::string base_http_url) {
    set_base_url(std::move(base_http_url));
}

void ControlPlaneClient::set_base_url(std::string base_http_url) {
    while (!base_http_url.empty() && base_http_url.back() == '/') {
        base_http_url.pop_back();
    }
    base_http_url_ = std::move(base_http_url);
    endpoint_ = parse_http_url(base_http_url_);
}

ParsedEndpoint ControlPlaneClient::parse_http_url(const std::string& url) {
    ParsedEndpoint ep{};
    std::string_view sv(url);
    if (sv.starts_with("http://")) {
        sv.remove_prefix(7);
    } else if (sv.starts_with("ws://")) {
        sv.remove_prefix(5);
    } else if (sv.starts_with("https://") || sv.starts_with("wss://")) {
        return ep;
    }

    const std::size_t slash = sv.find('/');
    const std::string_view host_port = (slash == std::string_view::npos) ? sv : sv.substr(0, slash);
    if (slash != std::string_view::npos) {
        ep.base_path = std::string(sv.substr(slash));
    }
    if (host_port.empty()) {
        return ep;
    }

    const std::size_t colon = host_port.rfind(':');
    if (colon != std::string_view::npos) {
        ep.host = std::string(host_port.substr(0, colon));
        ep.port = std::string(host_port.substr(colon + 1U));
    } else {
        ep.host = std::string(host_port);
        ep.port = "8080";
    }

    ep.valid = !ep.host.empty() && !ep.port.empty();
    return ep;
}

std::string ControlPlaneClient::derive_ws_url() const {
    if (!endpoint_.valid) {
        return "ws://127.0.0.1:8080/ws";
    }
    return "ws://" + endpoint_.host + ":" + endpoint_.port + "/ws";
}

bool ControlPlaneClient::send_http(
    const std::string& method,
    const std::string& target,
    const std::string& body,
    const std::string& paddle_signature,
    int& out_status_code,
    std::string& out_response_body,
    std::string& out_error,
    const std::string& user_id_header) const {
    out_status_code = 0;
    out_response_body.clear();
    if (!endpoint_.valid) {
        out_error = "Invalid Control Plane URL: " + base_http_url_;
        return false;
    }

    try {
        asio::io_context ioc{1};
        asio::ip::tcp::resolver resolver(ioc);
        const auto results = resolver.resolve(endpoint_.host, endpoint_.port);

        beast::tcp_stream stream(ioc);
        stream.expires_after(std::chrono::seconds{4});
        stream.connect(results);

        const http::verb verb = (method == "POST")
            ? http::verb::post
            : ((method == "PUT") ? http::verb::put : http::verb::get);
        http::request<http::string_body> req{verb, endpoint_.base_path + target, 11};
        req.set(http::field::host, endpoint_.host + ":" + endpoint_.port);
        req.set(http::field::content_type, "application/json");
        req.keep_alive(false);
        if (!paddle_signature.empty()) {
            req.set("Paddle-Signature", paddle_signature);
        }
        if (!user_id_header.empty()) {
            req.set("X-User-Id", user_id_header);
            req.set(http::field::authorization, "Bearer " + user_id_header);
        }
        if (!body.empty()) {
            req.body() = body;
            req.prepare_payload();
        }

        http::write(stream, req);

        beast::flat_buffer buffer;
        http::response<http::string_body> res;
        http::read(stream, buffer, res);

        out_status_code = static_cast<int>(res.result_int());
        out_response_body = std::move(res.body());

        boost::system::error_code ec;
        stream.socket().shutdown(asio::ip::tcp::socket::shutdown_both, ec);
        return true;
    } catch (const std::exception& ex) {
        out_error = ex.what();
        return false;
    }
}

bool ControlPlaneClient::fetch_online_stores(
    std::vector<OnlineStoreEntry>& out_stores,
    std::string& out_error,
    const std::string& media_type,
    const std::string& search_query,
    const std::string& sort,
    bool trusted_only,
    const std::string& buyer_id,
    const std::vector<std::string>& tags) const {
    std::string target = "/stores/online";
    char sep = '?';
    auto append_param = [&](const std::string& key, const std::string& val) {
        target += sep;
        target += key + "=" + url_encode(val);
        sep = '&';
    };
    if (!media_type.empty() && media_type != "ALL") {
        append_param("media_type", media_type);
    }
    if (!search_query.empty()) {
        append_param("q", search_query);
    }
    if (!sort.empty()) {
        append_param("sort", sort);
    }
    if (trusted_only) {
        append_param("trusted_only", "1");
    }
    if (!buyer_id.empty()) {
        append_param("buyer_id", buyer_id);
    }
    for (const auto& t : tags) {
        if (!t.empty()) {
            append_param("tag", t);
        }
    }

    int status = 0;
    std::string body;
    if (!send_http("GET", target, {}, {}, status, body, out_error, buyer_id)) {
        return false;
    }
    if (status != 200) {
        ApiErrorPayload err_dto{};
        if (!glz::read<glz::opts{.error_on_unknown_keys = false}>(err_dto, body) && !err_dto.detail.empty()) {
            out_error = err_dto.detail;
        } else {
            out_error = "HTTP " + std::to_string(status) + " from /stores/online";
        }
        return false;
    }

    OnlineStoresApiResponse parsed{};
    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(parsed, body)) {
        out_error = "Failed to parse /stores/online JSON";
        return false;
    }
    out_stores = std::move(parsed.stores);
    return true;
}

bool ControlPlaneClient::fetch_discovery(
    DiscoveryApiResponse& out_discovery,
    std::string& out_error,
    const std::string& shelf,
    const std::string& media_type,
    const std::string& search_query,
    bool trusted_only,
    const std::string& buyer_id,
    const std::vector<std::string>& tags) const {
    std::string target = "/stores/discovery";
    char sep = '?';
    auto append_param = [&](const std::string& key, const std::string& val) {
        target += sep;
        target += key + "=" + url_encode(val);
        sep = '&';
    };
    if (!shelf.empty()) {
        append_param("shelf", shelf);
    }
    if (!media_type.empty() && media_type != "ALL") {
        append_param("media_type", media_type);
    }
    if (!search_query.empty()) {
        append_param("q", search_query);
    }
    if (trusted_only) {
        append_param("trusted_only", "1");
    }
    if (!buyer_id.empty()) {
        append_param("buyer_id", buyer_id);
    }
    for (const auto& t : tags) {
        if (!t.empty()) {
            append_param("tag", t);
        }
    }

    int status = 0;
    std::string body;
    if (!send_http("GET", target, {}, {}, status, body, out_error, buyer_id)) {
        return false;
    }
    if (status != 200) {
        ApiErrorPayload err_dto{};
        if (!glz::read<glz::opts{.error_on_unknown_keys = false}>(err_dto, body) && !err_dto.detail.empty()) {
            out_error = err_dto.detail;
        } else {
            out_error = "HTTP " + std::to_string(status) + " from /stores/discovery";
        }
        return false;
    }

    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(out_discovery, body)) {
        out_error = "Failed to parse /stores/discovery JSON";
        return false;
    }
    return true;
}

bool ControlPlaneClient::fetch_buyer_owned(
    const std::string& buyer_id,
    BuyerOwnedApiResponse& out_owned,
    std::string& out_error) const {
    if (buyer_id.empty()) {
        out_error = "Missing buyer_id";
        return false;
    }
    int status = 0;
    std::string body;
    if (!send_http("GET", "/buyer/owned?buyer_id=" + url_encode(buyer_id), {}, {}, status, body, out_error)) {
        return false;
    }
    if (status != 200) {
        ApiErrorPayload err_dto{};
        if (!glz::read<glz::opts{.error_on_unknown_keys = false}>(err_dto, body) && !err_dto.detail.empty()) {
            out_error = err_dto.detail;
        } else {
            out_error = "HTTP " + std::to_string(status) + " from /buyer/owned";
        }
        return false;
    }
    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(out_owned, body)) {
        out_error = "Failed to parse /buyer/owned JSON";
        return false;
    }
    return true;
}

bool ControlPlaneClient::publish_pack(
    const PublishPackApiRequest& req,
    PublishPackApiResponse& out_response,
    std::string& out_error) const {
    std::string req_json;
    (void)glz::write_json(req, req_json);

    int status = 0;
    std::string body;
    if (!send_http("POST", "/packs/publish", req_json, {}, status, body, out_error, req.seller_id)) {
        return false;
    }
    if (status != 200) {
        ApiErrorPayload err_dto{};
        if (!glz::read<glz::opts{.error_on_unknown_keys = false}>(err_dto, body) &&
            (!err_dto.error.empty() || !err_dto.detail.empty())) {
            if (status == 401 || err_dto.error == "session_invalidated") {
                out_error = "session_invalidated: " +
                            (err_dto.detail.empty() ? err_dto.reason : err_dto.detail);
            } else {
                out_error = err_dto.error + ": " + err_dto.detail;
            }
        } else {
            out_error = "HTTP " + std::to_string(status) + " from /packs/publish";
        }
        return false;
    }
    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(out_response, body)) {
        out_error = "Failed to parse /packs/publish response JSON";
        return false;
    }
    return true;
}

bool ControlPlaneClient::register_user(
    const std::string& user_id,
    const std::string& display_name,
    const std::string& email,
    std::string& out_error) const {
    std::string req_json;
    (void)glz::write_json(
        RegisterUserReq{.user_id = user_id, .display_name = display_name, .email = email},
        req_json);

    int status = 0;
    std::string body;
    if (!send_http("POST", "/auth/register", req_json, {}, status, body, out_error, user_id)) {
        return false;
    }
    if (status != 200) {
        ApiErrorPayload err_dto{};
        if (!glz::read<glz::opts{.error_on_unknown_keys = false}>(err_dto, body) && !err_dto.detail.empty()) {
            out_error = err_dto.error + ": " + err_dto.detail;
        } else {
            out_error = "HTTP " + std::to_string(status) + " from /auth/register";
        }
        return false;
    }
    return true;
}

bool ControlPlaneClient::open_store(
    const std::string& store_id,
    const std::string& seller_id,
    const std::string& store_name,
    const std::string& store_icon_b64,
    std::string& out_error) const {
    std::string req_json;
    (void)glz::write_json(
        OpenStoreReq{
            .store_id = store_id,
            .seller_id = seller_id,
            .peer_id = seller_id,
            .store_name = store_name,
            .store_icon_b64 = store_icon_b64,
        },
        req_json);

    int status = 0;
    std::string body;
    if (!send_http("POST", "/stores/open", req_json, {}, status, body, out_error, seller_id)) {
        return false;
    }
    if (status != 200) {
        ApiErrorPayload err_dto{};
        if (!glz::read<glz::opts{.error_on_unknown_keys = false}>(err_dto, body) &&
            (!err_dto.error.empty() || !err_dto.detail.empty())) {
            if (status == 401 || err_dto.error == "session_invalidated") {
                out_error = "session_invalidated: " +
                            (err_dto.detail.empty() ? err_dto.reason : err_dto.detail);
            } else {
                out_error = err_dto.error + ": " + err_dto.detail;
            }
        } else {
            out_error = "HTTP " + std::to_string(status) + " from /stores/open";
        }
        return false;
    }
    return true;
}

bool ControlPlaneClient::close_store(
    const std::string& store_id,
    const std::string& seller_id,
    std::string& out_error) const {
    std::string req_json;
    (void)glz::write_json(CloseStoreReq{.store_id = store_id, .seller_id = seller_id}, req_json);

    int status = 0;
    std::string body;
    if (!send_http("POST", "/stores/close", req_json, {}, status, body, out_error, seller_id)) {
        return false;
    }
    if (status != 200) {
        out_error = "HTTP " + std::to_string(status) + " from /stores/close";
        return false;
    }
    return true;
}

bool ControlPlaneClient::update_pack(
    const UpdatePackApiRequest& req,
    UpdatePackApiResponse& out_response,
    std::string& out_error) const {
    if (req.pack_id.empty() || req.seller_id.empty()) {
        out_error = "Missing pack_id or seller_id";
        return false;
    }
    std::string req_json;
    (void)glz::write_json(req, req_json);

    int status = 0;
    std::string body;
    const std::string target = "/packs/" + url_encode(req.pack_id);
    if (!send_http("PUT", target, req_json, {}, status, body, out_error, req.seller_id)) {
        return false;
    }
    if (status != 200) {
        ApiErrorPayload err_dto{};
        if (!glz::read<glz::opts{.error_on_unknown_keys = false}>(err_dto, body) && !err_dto.detail.empty()) {
            out_error = err_dto.error + ": " + err_dto.detail;
        } else {
            out_error = "HTTP " + std::to_string(status) + " from " + target;
        }
        return false;
    }
    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(out_response, body)) {
        out_error = "Failed to parse PUT /packs/:id response JSON";
        return false;
    }
    return true;
}

bool ControlPlaneClient::unmount_pack(
    const std::string& seller_id,
    const std::string& pack_id,
    const std::string& trailer_pack_id,
    std::string& out_error) const {
    if (seller_id.empty() || pack_id.empty()) {
        out_error = "Missing seller_id or pack_id";
        return false;
    }
    std::string req_json = "{\"seller_id\":\"" + seller_id + "\"";
    if (!trailer_pack_id.empty()) {
        req_json += ",\"trailer_pack_id\":\"" + trailer_pack_id + "\"";
    }
    req_json += "}";

    int status = 0;
    std::string body;
    const std::string target = "/packs/" + url_encode(pack_id) + "/unmount";
    if (!send_http("POST", target, req_json, {}, status, body, out_error, seller_id)) {
        return false;
    }
    if (status != 200) {
        ApiErrorPayload err_dto{};
        if (!glz::read<glz::opts{.error_on_unknown_keys = false}>(err_dto, body) && !err_dto.detail.empty()) {
            out_error = err_dto.detail;
        } else {
            out_error = "HTTP " + std::to_string(status) + " from " + target;
        }
        return false;
    }
    return true;
}

bool ControlPlaneClient::pull_trailer(
    const TrailerPullApiRequest& req,
    TrailerPullApiResponse& out_response,
    std::string& out_receipt_json,
    std::string& out_error) const {
    std::string req_json;
    (void)glz::write_json(req, req_json);

    int status = 0;
    std::string body;
    if (!send_http("POST", "/trailer/pull", req_json, {}, status, body, out_error)) {
        return false;
    }
    if (status != 200) {
        ApiErrorPayload err_dto{};
        if (!glz::read<glz::opts{.error_on_unknown_keys = false}>(err_dto, body) && !err_dto.detail.empty()) {
            out_error = err_dto.error + ": " + err_dto.detail;
        } else {
            out_error = "HTTP " + std::to_string(status) + " from /trailer/pull";
        }
        return false;
    }
    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(out_response, body)) {
        out_error = "Failed to parse /trailer/pull response JSON";
        return false;
    }
    out_receipt_json.clear();
    (void)glz::write_json(out_response.receipt_token, out_receipt_json);
    return true;
}

bool ControlPlaneClient::fetch_wallet_balance(
    const std::string& user_id,
    WalletBalanceInfo& out_balance,
    std::string& out_error) const {
    if (user_id.empty()) {
        out_error = "Missing user_id";
        return false;
    }
    int status = 0;
    std::string body;
    if (!send_http("GET", "/wallet/balance?user_id=" + user_id, {}, {}, status, body, out_error)) {
        return false;
    }
    if (status != 200) {
        ApiErrorPayload err_dto{};
        if (!glz::read<glz::opts{.error_on_unknown_keys = false}>(err_dto, body) && !err_dto.detail.empty()) {
            out_error = err_dto.detail;
        } else {
            out_error = "HTTP " + std::to_string(status) + " from /wallet/balance";
        }
        return false;
    }
    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(out_balance, body)) {
        out_error = "Failed to parse /wallet/balance JSON";
        return false;
    }
    return true;
}

bool ControlPlaneClient::buy_pack(
    const BuyApiRequest& req,
    BuyApiResponse& out_response,
    std::string& out_receipt_json,
    std::string& out_error) const {
    std::string req_json;
    (void)glz::write_json(req, req_json);

    int status = 0;
    std::string body;
    if (!send_http("POST", "/buy", req_json, {}, status, body, out_error)) {
        return false;
    }
    if (status != 200) {
        ApiErrorPayload err_dto{};
        if (!glz::read<glz::opts{.error_on_unknown_keys = false}>(err_dto, body) && !err_dto.detail.empty()) {
            out_error = err_dto.error + ": " + err_dto.detail;
        } else {
            out_error = "HTTP " + std::to_string(status) + " from /buy";
        }
        return false;
    }

    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(out_response, body)) {
        out_error = "Failed to parse /buy response JSON";
        return false;
    }
    out_receipt_json.clear();
    (void)glz::write_json(out_response.receipt_token, out_receipt_json);
    return true;
}

bool ControlPlaneClient::redownload_pack(
    const RedownloadApiRequest& req,
    RedownloadApiResponse& out_response,
    std::string& out_receipt_json,
    std::string& out_error) const {
    std::string req_json;
    (void)glz::write_json(req, req_json);

    int status = 0;
    std::string body;
    if (!send_http("POST", "/redownload", req_json, {}, status, body, out_error)) {
        return false;
    }
    if (status != 200) {
        ApiErrorPayload err_dto{};
        if (!glz::read<glz::opts{.error_on_unknown_keys = false}>(err_dto, body) && !err_dto.detail.empty()) {
            out_error = err_dto.error + ": " + err_dto.detail;
        } else {
            out_error = "HTTP " + std::to_string(status) + " from /redownload";
        }
        return false;
    }

    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(out_response, body)) {
        out_error = "Failed to parse /redownload response JSON";
        return false;
    }
    out_receipt_json.clear();
    (void)glz::write_json(out_response.receipt_token, out_receipt_json);
    return true;
}

bool ControlPlaneClient::fetch_seller_sales(
    const std::string& seller_id,
    SellerSalesApiResponse& out_sales,
    std::string& out_error) const {
    if (seller_id.empty()) {
        out_error = "Missing seller_id";
        return false;
    }
    int status = 0;
    std::string body;
    if (!send_http("GET", "/seller/sales?seller_id=" + seller_id, {}, {}, status, body, out_error)) {
        return false;
    }
    if (status != 200) {
        ApiErrorPayload err_dto{};
        if (!glz::read<glz::opts{.error_on_unknown_keys = false}>(err_dto, body) && !err_dto.detail.empty()) {
            out_error = err_dto.detail;
        } else {
            out_error = "HTTP " + std::to_string(status) + " from /seller/sales";
        }
        return false;
    }
    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(out_sales, body)) {
        out_error = "Failed to parse /seller/sales JSON";
        return false;
    }
    return true;
}

bool ControlPlaneClient::fetch_buyer_invoices(
    const std::string& buyer_id,
    BuyerInvoicesApiResponse& out_invoices,
    std::string& out_error) const {
    if (buyer_id.empty()) {
        out_error = "Missing buyer_id";
        return false;
    }
    int status = 0;
    std::string body;
    if (!send_http("GET", "/buyer/invoices?buyer_id=" + buyer_id, {}, {}, status, body, out_error)) {
        return false;
    }
    if (status != 200) {
        ApiErrorPayload err_dto{};
        if (!glz::read<glz::opts{.error_on_unknown_keys = false}>(err_dto, body) && !err_dto.detail.empty()) {
            out_error = err_dto.detail;
        } else {
            out_error = "HTTP " + std::to_string(status) + " from /buyer/invoices";
        }
        return false;
    }
    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(out_invoices, body)) {
        out_error = "Failed to parse /buyer/invoices JSON";
        return false;
    }
    return true;
}

bool ControlPlaneClient::simulate_paddle_topup(
    const std::string& webhook_secret,
    const std::string& event_id,
    const std::string& buyer_id,
    std::int64_t amount_cents,
    std::int64_t& out_balance_cents,
    std::string& out_error) const {
    const PaddleTopupApiRequest req{
        .event_id = event_id,
        .event_type = "transaction.completed",
        .buyer_id = buyer_id,
        .amount_cents = amount_cents,
        .fx_rate_ngn = "1600.0000",
    };
    std::string req_json;
    (void)glz::write_json(req, req_json);

    const auto now_sec = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    const std::string sig = compute_paddle_sig(webhook_secret, std::to_string(now_sec), req_json);

    int status = 0;
    std::string body;
    if (!send_http("POST", "/webhook/paddle", req_json, sig, status, body, out_error)) {
        return false;
    }
    if (status != 200) {
        ApiErrorPayload err_dto{};
        if (!glz::read<glz::opts{.error_on_unknown_keys = false}>(err_dto, body) && !err_dto.detail.empty()) {
            out_error = err_dto.detail;
        } else {
            out_error = "HTTP " + std::to_string(status) + " from /webhook/paddle";
        }
        return false;
    }

    PaddleTopupApiResponse parsed{};
    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(parsed, body)) {
        out_error = "Failed to parse /webhook/paddle response JSON";
        return false;
    }
    out_balance_cents = parsed.balance_cents;
    return true;
}

bool ControlPlaneClient::submit_rating(
    const CreateRatingApiRequest& req,
    CreateRatingApiResponse& out_response,
    std::string& out_error) const {
    std::string req_json;
    (void)glz::write_json(req, req_json);

    int status = 0;
    std::string body;
    if (!send_http("POST", "/ratings", req_json, {}, status, body, out_error)) {
        return false;
    }
    if (status != 200) {
        ApiErrorPayload err_dto{};
        if (!glz::read<glz::opts{.error_on_unknown_keys = false}>(err_dto, body) && !err_dto.detail.empty()) {
            out_error = err_dto.detail;
        } else {
            out_error = "HTTP " + std::to_string(status) + " from /ratings";
        }
        return false;
    }
    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(out_response, body)) {
        out_error = "Failed to parse /ratings response JSON";
        return false;
    }
    return true;
}

bool ControlPlaneClient::submit_abuse_report(
    const CreateReportApiRequest& req,
    CreateReportApiResponse& out_response,
    std::string& out_error) const {
    std::string req_json;
    (void)glz::write_json(req, req_json);

    int status = 0;
    std::string body;
    if (!send_http("POST", "/reports", req_json, {}, status, body, out_error)) {
        return false;
    }
    if (status != 200) {
        ApiErrorPayload err_dto{};
        if (!glz::read<glz::opts{.error_on_unknown_keys = false}>(err_dto, body) && !err_dto.detail.empty()) {
            out_error = err_dto.detail;
        } else {
            out_error = "HTTP " + std::to_string(status) + " from /reports";
        }
        return false;
    }
    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(out_response, body)) {
        out_error = "Failed to parse /reports response JSON";
        return false;
    }
    return true;
}

bool ControlPlaneClient::fetch_user_messages(
    const std::string& user_id,
    UserMessagesApiResponse& out_messages,
    std::string& out_error) const {
    if (user_id.empty()) {
        out_error = "Missing user_id";
        return false;
    }
    int status = 0;
    std::string body;
    if (!send_http("GET", "/messages?user_id=" + url_encode(user_id), {}, {}, status, body, out_error)) {
        return false;
    }
    if (status != 200) {
        ApiErrorPayload err_dto{};
        if (!glz::read<glz::opts{.error_on_unknown_keys = false}>(err_dto, body) && !err_dto.detail.empty()) {
            out_error = err_dto.detail;
        } else {
            out_error = "HTTP " + std::to_string(status) + " from /messages";
        }
        return false;
    }
    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(out_messages, body)) {
        out_error = "Failed to parse /messages response JSON";
        return false;
    }
    return true;
}

bool ControlPlaneClient::fetch_series(
    std::vector<SeriesEntry>& out_series,
    std::string& out_error,
    const std::string& viewer_user_id,
    const std::string& creator_id,
    const std::string& media_type) const {
    std::string target = "/series";
    char sep = '?';
    auto append_param = [&](const std::string& key, const std::string& val) {
        if (val.empty()) {
            return;
        }
        target += sep;
        target += key + "=" + url_encode(val);
        sep = '&';
    };
    append_param("user_id", viewer_user_id);
    append_param("creator_id", creator_id);
    if (!media_type.empty() && media_type != "ALL") {
        append_param("media_type", media_type);
    }

    int status = 0;
    std::string body;
    if (!send_http("GET", target, {}, {}, status, body, out_error)) {
        return false;
    }
    if (status != 200) {
        ApiErrorPayload err_dto{};
        if (!glz::read<glz::opts{.error_on_unknown_keys = false}>(err_dto, body) && !err_dto.detail.empty()) {
            out_error = err_dto.detail;
        } else {
            out_error = "HTTP " + std::to_string(status) + " from /series";
        }
        return false;
    }
    SeriesListApiResponse parsed{};
    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(parsed, body)) {
        out_error = "Failed to parse /series response JSON";
        return false;
    }
    out_series = std::move(parsed.series);
    return true;
}

bool ControlPlaneClient::create_series(
    const CreateSeriesApiRequest& req,
    CreateSeriesApiResponse& out_response,
    std::string& out_error) const {
    std::string req_json;
    (void)glz::write_json(req, req_json);

    int status = 0;
    std::string body;
    if (!send_http("POST", "/series", req_json, {}, status, body, out_error)) {
        return false;
    }
    if (status != 200) {
        ApiErrorPayload err_dto{};
        if (!glz::read<glz::opts{.error_on_unknown_keys = false}>(err_dto, body) && !err_dto.detail.empty()) {
            out_error = err_dto.detail;
        } else {
            out_error = "HTTP " + std::to_string(status) + " from /series";
        }
        return false;
    }
    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(out_response, body)) {
        out_error = "Failed to parse /series response JSON";
        return false;
    }
    return true;
}

bool ControlPlaneClient::set_series_follow(
    const std::string& series_id,
    const std::string& user_id,
    bool follow,
    SeriesFollowApiResponse& out_response,
    std::string& out_error) const {
    if (series_id.empty() || user_id.empty()) {
        out_error = "Missing series_id or user_id";
        return false;
    }
    std::string req_json;
    (void)glz::write_json(SeriesFollowApiRequest{.user_id = user_id}, req_json);
    const std::string target = "/series/" + url_encode(series_id) + (follow ? "/follow" : "/unfollow");

    int status = 0;
    std::string body;
    if (!send_http("POST", target, req_json, {}, status, body, out_error)) {
        return false;
    }
    if (status != 200) {
        ApiErrorPayload err_dto{};
        if (!glz::read<glz::opts{.error_on_unknown_keys = false}>(err_dto, body) && !err_dto.detail.empty()) {
            out_error = err_dto.detail;
        } else {
            out_error = "HTTP " + std::to_string(status) + " from " + target;
        }
        return false;
    }
    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(out_response, body)) {
        out_error = "Failed to parse follow response JSON";
        return false;
    }
    return true;
}

bool ControlPlaneClient::fetch_notifications(
    const std::string& user_id,
    NotificationsListApiResponse& out_notifications,
    std::string& out_error,
    bool unread_only) const {
    if (user_id.empty()) {
        out_error = "Missing user_id";
        return false;
    }
    std::string target = "/notifications?user_id=" + url_encode(user_id);
    if (unread_only) {
        target += "&unread_only=1";
    }

    int status = 0;
    std::string body;
    if (!send_http("GET", target, {}, {}, status, body, out_error)) {
        return false;
    }
    if (status != 200) {
        ApiErrorPayload err_dto{};
        if (!glz::read<glz::opts{.error_on_unknown_keys = false}>(err_dto, body) && !err_dto.detail.empty()) {
            out_error = err_dto.detail;
        } else {
            out_error = "HTTP " + std::to_string(status) + " from /notifications";
        }
        return false;
    }
    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(out_notifications, body)) {
        out_error = "Failed to parse /notifications response JSON";
        return false;
    }
    return true;
}

bool ControlPlaneClient::mark_notifications_read(
    const std::string& user_id,
    const std::string& notification_id,
    MarkNotificationsReadApiResponse& out_response,
    std::string& out_error) const {
    if (user_id.empty()) {
        out_error = "Missing user_id";
        return false;
    }
    std::string req_json;
    (void)glz::write_json(
        MarkNotificationsReadApiRequest{
            .user_id = user_id,
            .notification_id = notification_id,
        },
        req_json);

    int status = 0;
    std::string body;
    if (!send_http("POST", "/notifications/read", req_json, {}, status, body, out_error)) {
        return false;
    }
    if (status != 200) {
        ApiErrorPayload err_dto{};
        if (!glz::read<glz::opts{.error_on_unknown_keys = false}>(err_dto, body) && !err_dto.detail.empty()) {
            out_error = err_dto.detail;
        } else {
            out_error = "HTTP " + std::to_string(status) + " from /notifications/read";
        }
        return false;
    }
    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(out_response, body)) {
        out_error = "Failed to parse /notifications/read response JSON";
        return false;
    }
    return true;
}

bool ControlPlaneClient::fetch_library(
    const std::string& user_id,
    bool archived,
    LibraryApiResponse& out_library,
    std::string& out_error) const {
    if (user_id.empty()) {
        out_error = "Missing user_id";
        return false;
    }
    std::string target = "/library?user_id=" + url_encode(user_id);
    if (archived) {
        target += "&archived=true";
    }
    int status = 0;
    std::string body;
    if (!send_http("GET", target, {}, {}, status, body, out_error, user_id)) {
        return false;
    }
    if (status != 200) {
        ApiErrorPayload err_dto{};
        if (!glz::read<glz::opts{.error_on_unknown_keys = false}>(err_dto, body) && !err_dto.detail.empty()) {
            out_error = err_dto.detail;
        } else {
            out_error = "HTTP " + std::to_string(status) + " from /library";
        }
        return false;
    }
    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(out_library, body)) {
        out_error = "Failed to parse /library response JSON";
        return false;
    }
    return true;
}

bool ControlPlaneClient::delete_library_pack(
    const std::string& user_id,
    const std::string& pack_id,
    LibraryMutationApiResponse& out_response,
    std::string& out_error) const {
    if (user_id.empty() || pack_id.empty()) {
        out_error = "Missing user_id or pack_id";
        return false;
    }
    std::string req_json;
    (void)glz::write_json(LibraryMutationApiRequest{.user_id = user_id}, req_json);
    const std::string target = "/library/" + url_encode(pack_id) + "/delete";
    int status = 0;
    std::string body;
    if (!send_http("POST", target, req_json, {}, status, body, out_error, user_id)) {
        return false;
    }
    if (status != 200) {
        ApiErrorPayload err_dto{};
        if (!glz::read<glz::opts{.error_on_unknown_keys = false}>(err_dto, body) && !err_dto.detail.empty()) {
            out_error = err_dto.detail;
        } else {
            out_error = "HTTP " + std::to_string(status) + " from " + target;
        }
        return false;
    }
    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(out_response, body)) {
        out_error = "Failed to parse /library/delete response JSON";
        return false;
    }
    return true;
}

bool ControlPlaneClient::restore_library_pack(
    const std::string& user_id,
    const std::string& pack_id,
    LibraryMutationApiResponse& out_response,
    std::string& out_error) const {
    if (user_id.empty() || pack_id.empty()) {
        out_error = "Missing user_id or pack_id";
        return false;
    }
    std::string req_json;
    (void)glz::write_json(LibraryMutationApiRequest{.user_id = user_id}, req_json);
    const std::string target = "/library/" + url_encode(pack_id) + "/restore";
    int status = 0;
    std::string body;
    if (!send_http("POST", target, req_json, {}, status, body, out_error, user_id)) {
        return false;
    }
    if (status != 200) {
        ApiErrorPayload err_dto{};
        if (!glz::read<glz::opts{.error_on_unknown_keys = false}>(err_dto, body) && !err_dto.detail.empty()) {
            out_error = err_dto.detail;
        } else {
            out_error = "HTTP " + std::to_string(status) + " from " + target;
        }
        return false;
    }
    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(out_response, body)) {
        out_error = "Failed to parse /library/restore response JSON";
        return false;
    }
    return true;
}

} // namespace desktop
