#include "server/config.hpp"
#include "server/crypto.hpp"
#include "server/http_server.hpp"
#include "server/ledger_db.hpp"

#include <boost/asio/as_tuple.hpp>
#include <boost/asio/awaitable.hpp>
#include <boost/asio/co_spawn.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/address.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/use_awaitable.hpp>
#include <boost/beast/core/flat_buffer.hpp>
#include <boost/beast/core/tcp_stream.hpp>
#include <boost/beast/http/field.hpp>
#include <boost/beast/http/message.hpp>
#include <boost/beast/http/read.hpp>
#include <boost/beast/http/status.hpp>
#include <boost/beast/http/string_body.hpp>
#include <boost/beast/http/verb.hpp>
#include <boost/beast/http/write.hpp>
#include <glaze/json.hpp>
#include <libpq-fe.h>

#include <chrono>
#include <cstdint>
#include <exception>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace pass19_pay_test {

struct TransferReqBody {
    std::int64_t amount{0};
    std::string recipient;
    std::string reference;
};

} // namespace pass19_pay_test

namespace {

namespace asio = boost::asio;
namespace beast = boost::beast;
namespace http = beast::http;

constexpr std::string_view kPgConninfo = "host=127.0.0.1 port=5432 dbname=kaarbit user=postgres";
constexpr std::string_view kPaystackSecret = "sk_test_pass19_autonomous_payouts_secret";

void require(bool cond, std::string_view msg) {
    if (!cond) {
        throw std::runtime_error("ASSERTION FAILED: " + std::string(msg));
    }
}

struct PgConnDeleter {
    void operator()(PGconn* c) const noexcept {
        if (c) PQfinish(c);
    }
};
struct PgResultDeleter {
    void operator()(PGresult* r) const noexcept {
        if (r) PQclear(r);
    }
};
using PgConnPtr = std::unique_ptr<PGconn, PgConnDeleter>;
using PgResultPtr = std::unique_ptr<PGresult, PgResultDeleter>;

asio::awaitable<http::response<http::string_body>> send_http(
    std::uint16_t port,
    http::verb method,
    std::string_view target,
    std::string body,
    std::string_view user_id = {},
    std::string_view paystack_sig = {}) {
    auto ex = co_await asio::this_coro::executor;
    beast::tcp_stream stream(ex);
    stream.expires_after(std::chrono::seconds{10});
    auto [cec] = co_await stream.async_connect(
        asio::ip::tcp::endpoint{asio::ip::make_address("127.0.0.1"), port},
        asio::as_tuple(asio::use_awaitable));
    if (cec) throw std::runtime_error("HTTP connect failed: " + cec.message());

    http::request<http::string_body> req{method, target, 11};
    req.set(http::field::host, "127.0.0.1");
    req.set(http::field::content_type, "application/json");
    req.keep_alive(false);
    if (!user_id.empty()) {
        req.set("X-User-Id", user_id);
    }
    if (!paystack_sig.empty()) {
        req.set("Paystack-Signature", paystack_sig);
    }
    req.body() = std::move(body);
    req.prepare_payload();

    auto [wec, wb] = co_await http::async_write(stream, req, asio::as_tuple(asio::use_awaitable));
    (void)wb;
    if (wec) throw std::runtime_error("HTTP write failed: " + wec.message());

    beast::flat_buffer buf;
    http::response<http::string_body> res;
    auto [rec, rb] = co_await http::async_read(stream, buf, res, asio::as_tuple(asio::use_awaitable));
    (void)rb;
    if (rec) throw std::runtime_error("HTTP read failed: " + rec.message());

    boost::system::error_code ec;
    stream.socket().shutdown(asio::ip::tcp::socket::shutdown_both, ec);
    co_return res;
}

class MockPaystackServer {
public:
    enum class TransferMode {
        Pending,
        InsufficientBalance,
        DropWithoutResponse,
    };

    explicit MockPaystackServer(asio::any_io_executor ex)
        : ex_(ex), acceptor_(ex) {
        asio::ip::tcp::endpoint ep{asio::ip::make_address("127.0.0.1"), 0};
        acceptor_.open(ep.protocol());
        acceptor_.set_option(asio::socket_base::reuse_address(true));
        acceptor_.bind(ep);
        acceptor_.listen();
        port_ = acceptor_.local_endpoint().port();
    }

    std::uint16_t port() const noexcept { return port_; }
    void set_transfer_mode(TransferMode m) noexcept { mode_ = m; }
    void set_verify_status(const std::string& ref, const std::string& status) {
        verify_statuses_[ref] = status;
    }
    int transfer_post_count() const noexcept { return transfer_post_count_; }

    void start() {
        asio::co_spawn(ex_, accept_loop(), asio::detached);
    }

    void stop() {
        boost::system::error_code ec;
        acceptor_.close(ec);
    }

private:
    asio::awaitable<void> accept_loop() {
        for (;;) {
            auto [ec, sock] = co_await acceptor_.async_accept(asio::as_tuple(asio::use_awaitable));
            if (ec) break;
            asio::co_spawn(ex_, handle_conn(std::move(sock)), asio::detached);
        }
        co_return;
    }

    asio::awaitable<void> handle_conn(asio::ip::tcp::socket sock) {
        beast::tcp_stream stream(std::move(sock));
        beast::flat_buffer buf;
        http::request<http::string_body> req;
        auto [rec, rb] = co_await http::async_read(stream, buf, req, asio::as_tuple(asio::use_awaitable));
        (void)rb;
        if (rec) co_return;

        const std::string target(req.target());
        http::response<http::string_body> res{http::status::ok, req.version()};
        res.set(http::field::content_type, "application/json");
        res.keep_alive(false);

        if (req.method() == http::verb::get && target.rfind("/bank/resolve", 0) == 0) {
            res.body() = R"({"status":true,"message":"Account number resolved","data":{"account_number":"0123456789","account_name":"KAARBIT STUDIO LTD"}})";
        } else if (req.method() == http::verb::post && target == "/transferrecipient") {
            res.body() = R"({"status":true,"message":"Recipient created","data":{"recipient_code":"RCP_test_001"}})";
        } else if (req.method() == http::verb::post && target == "/transfer") {
            ++transfer_post_count_;
            pass19_pay_test::TransferReqBody tr{};
            (void)glz::read<glz::opts{.error_on_unknown_keys = false}>(tr, req.body());

            if (mode_ == TransferMode::DropWithoutResponse) {
                boost::system::error_code ec;
                stream.socket().close(ec);
                co_return;
            }
            if (mode_ == TransferMode::InsufficientBalance) {
                res.result(http::status::bad_request);
                res.body() = R"JSON({"status":false,"message":"Your balance is not enough to fulfil this request (insufficient balance)"})JSON";
            } else {
                verify_statuses_[tr.reference] = "pending";
                res.body() = R"({"status":true,"message":"Transfer has been queued","data":{"reference":")" +
                    tr.reference + R"(","transfer_code":"TRF_mock_123","status":"pending"}})";
            }
        } else if (req.method() == http::verb::get && target.rfind("/transfer/verify/", 0) == 0) {
            const std::string ref = target.substr(std::string_view("/transfer/verify/").size());
            auto it = verify_statuses_.find(ref);
            if (it == verify_statuses_.end()) {
                res.result(http::status::not_found);
                res.body() = R"({"status":false,"message":"Transfer not found"})";
            } else {
                res.body() = R"({"status":true,"message":"Transfer retrieved","data":{"reference":")" +
                    ref + R"(","transfer_code":"TRF_mock_123","status":")" + it->second + R"("}})";
            }
        } else {
            res.result(http::status::not_found);
            res.body() = R"({"status":false,"message":"Unknown mock route"})";
        }

        res.prepare_payload();
        (void)co_await http::async_write(stream, res, asio::as_tuple(asio::use_awaitable));
        co_return;
    }

    asio::any_io_executor ex_;
    asio::ip::tcp::acceptor acceptor_;
    std::uint16_t port_{0};
    TransferMode mode_{TransferMode::Pending};
    std::unordered_map<std::string, std::string> verify_statuses_;
    int transfer_post_count_{0};
};

} // namespace

int main() {
    try {
        control_plane::ensure_sodium_init();
        const auto kp = control_plane::generate_ed25519_keypair();
        asio::io_context ioc{1};

        MockPaystackServer mock_paystack(ioc.get_executor());
        mock_paystack.start();

        control_plane::ServerConfig cfg{};
        cfg.bind_address = "127.0.0.1";
        cfg.port = 0;
        cfg.pg_conninfo = std::string(kPgConninfo);
        cfg.enable_redis = false;
        cfg.paystack_secret_key = std::string(kPaystackSecret);
        cfg.paystack_api_base_url = "http://127.0.0.1:" + std::to_string(mock_paystack.port());
        cfg.ed25519_public_key = kp.public_key;
        cfg.ed25519_secret_key = kp.secret_key;
        cfg.enable_background_workers = false;
        cfg.payout_submitting_timeout_seconds = 0;
        cfg.payout_reconcile_min_age_seconds = 0;

        control_plane::ControlPlaneServer server(ioc, cfg);
        server.start();
        const std::uint16_t port = server.bound_port();

        std::exception_ptr test_ep;
        asio::co_spawn(
            ioc.get_executor(),
            [&]() -> asio::awaitable<void> {
                try {
                    const std::string creator_id = control_plane::generate_uuid_v4();
                    const std::string buyer_id = control_plane::generate_uuid_v4();
                    const std::string pack_id = control_plane::generate_uuid_v4();

                    // 1. Register creator & buyer, fund buyer via Paystack webhook, and purchase pack so creator has $8.50 (850 cents) payable.
                    for (const auto& [uid, name] : std::vector<std::pair<std::string, std::string>>{
                             {creator_id, "PayoutCreator"},
                             {buyer_id, "PayoutBuyer"},
                         }) {
                        const auto r = co_await send_http(
                            port, http::verb::post, "/users/register",
                            R"({"user_id":")" + uid + R"(","display_name":")" + name + R"("})");
                        require(r.result() == http::status::ok, "register user failed");
                    }

                    const std::string charge_body = R"({"event":"charge.success","data":{"reference":"chg_p19_)" +
                        buyer_id + R"(","amount":16000000,"currency":"NGN","metadata":{"buyer_id":")" + buyer_id + R"("}}})";
                    const auto chg_sig = control_plane::compute_paystack_signature(kPaystackSecret, charge_body);
                    const auto chg_res = co_await send_http(port, http::verb::post, "/webhooks/paystack", charge_body, {}, chg_sig);
                    require(chg_res.result() == http::status::ok, "Paystack charge.success failed");

                    const auto pub_res = co_await send_http(
                        port, http::verb::post, "/packs/publish",
                        R"({"pack_id":")" + pack_id + R"(","seller_id":")" + creator_id +
                            R"(","title":"Payout Album","artist":"PayoutCreator","media_type":"MUSIC","price_cents":5000,"tags":["Afrobeats"]})",
                        creator_id);
                    require(pub_res.result() == http::status::ok, "publish failed");

                    const auto buy_res = co_await send_http(
                        port, http::verb::post, "/buy",
                        R"({"buyer_id":")" + buyer_id + R"(","seller_id":")" + creator_id +
                            R"(","pack_id":")" + pack_id + R"(","amount_cents":5000})",
                        buyer_id);
                    require(buy_res.result() == http::status::ok, "buy failed");
                    // Creator now has 4250 cents ($42.50) payable.

                    // 2. Verify bank account via POST /payouts/bank-account.
                    const auto bank_res = co_await send_http(
                        port, http::verb::post, "/payouts/bank-account",
                        R"({"creator_id":")" + creator_id + R"(","bank_code":"058","account_number":"0123456789"})",
                        creator_id);
                    require(bank_res.result() == http::status::ok, "POST /payouts/bank-account failed");
                    control_plane::VerifyBankAccountResponse bank_parsed{};
                    require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(bank_parsed, bank_res.body()), "parse bank");
                    require(bank_parsed.bank_account.status == "VERIFIED", "Bank status must be VERIFIED");
                    require(bank_parsed.bank_account.recipient_code == "RCP_test_001", "Recipient code mismatch");

                    // 3. Test full QUEUED -> SUBMITTING -> PENDING -> PAID + Server Approval URL + Idempotent Webhook.
                    const auto q1_res = co_await send_http(
                        port, http::verb::post, "/payouts/request",
                        R"({"creator_id":")" + creator_id + R"(","amount_cents":1000})",
                        creator_id);
                    require(q1_res.result() == http::status::ok, "POST /payouts/request #1 failed");
                    control_plane::QueuePayoutResponse q1{};
                    require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(q1, q1_res.body()), "parse q1");
                    const std::string ref1 = q1.payout.reference;

                    // Before worker claims it, Server Approval URL must reject QUEUED payout.
                    const std::string app_body1 = R"({"reference":")" + ref1 + R"(","amount":)" + std::to_string(q1.payout.amount_kobo) + "}";
                    const auto app_sig1 = control_plane::compute_paystack_signature(kPaystackSecret, app_body1);
                    const auto app_before = co_await send_http(port, http::verb::post, "/internal/paystack/approve-transfer", app_body1, {}, app_sig1);
                    require(app_before.result() == http::status::bad_request, "Approval URL must reject QUEUED payout");

                    // Process queued payout -> SUBMITTING -> PENDING.
                    const bool processed1 = co_await server.payout_engine().process_one_queued_payout();
                    require(processed1, "Expected queued payout #1 to be processed");

                    // Now Server Approval URL must approve PENDING payout (200 OK).
                    const auto app_after = co_await send_http(port, http::verb::post, "/internal/paystack/approve-transfer", app_body1, {}, app_sig1);
                    require(app_after.result() == http::status::ok, "Approval URL must approve PENDING payout");

                    // Send transfer.success webhook twice -> first settles PAID + unlocks FIRST_PAYOUT, second is idempotent!
                    const std::string wh_succ = R"({"event":"transfer.success","data":{"reference":")" + ref1 + R"(","transfer_code":"TRF_mock_123"}})";
                    const auto wh_succ_sig = control_plane::compute_paystack_signature(kPaystackSecret, wh_succ);
                    const auto wh1 = co_await send_http(port, http::verb::post, "/webhooks/paystack", wh_succ, {}, wh_succ_sig);
                    require(wh1.result() == http::status::ok, "transfer.success webhook #1 failed");
                    const auto wh2 = co_await send_http(port, http::verb::post, "/webhooks/paystack", wh_succ, {}, wh_succ_sig);
                    require(wh2.result() == http::status::ok, "duplicate transfer.success webhook must return 200 idempotently");

                    // Check FIRST_PAYOUT milestone unlocked.
                    const auto ms_res = co_await send_http(
                        port, http::verb::get, "/creator/milestones/uncelebrated?creator_id=" + creator_id, "", creator_id);
                    control_plane::UncelebratedMilestonesResponse ms{};
                    (void)glz::read<glz::opts{.error_on_unknown_keys = false}>(ms, ms_res.body());
                    bool has_first_payout = false;
                    for (const auto& m : ms.milestones) {
                        if (m.milestone_key == "FIRST_PAYOUT") has_first_payout = true;
                    }
                    require(has_first_payout, "FIRST_PAYOUT milestone must unlock on transfer.success");

                    // 4. Test SUBMITTING crash recovery via verify-first (404 -> same reference resubmit).
                    const auto q2_res = co_await send_http(
                        port, http::verb::post, "/payouts/request",
                        R"({"creator_id":")" + creator_id + R"(","amount_cents":1000})",
                        creator_id);
                    require(q2_res.result() == http::status::ok, "queue #2 failed");
                    control_plane::QueuePayoutResponse q2{};
                    (void)glz::read<glz::opts{.error_on_unknown_keys = false}>(q2, q2_res.body());

                    mock_paystack.set_transfer_mode(MockPaystackServer::TransferMode::DropWithoutResponse);
                    (void)co_await server.payout_engine().process_one_queued_payout();
                    // q2 is now stuck in SUBMITTING! Switch mock back to Pending and run recover_stuck_submitting_payouts().
                    mock_paystack.set_transfer_mode(MockPaystackServer::TransferMode::Pending);
                    const auto recovered = co_await server.payout_engine().recover_stuck_submitting_payouts();
                    require(recovered >= 1, "Expected stuck SUBMITTING payout to be recovered via verify-first");

                    // Verify missed webhook reconciliation cron transitions PENDING -> PAID when Paystack verify returns success!
                    mock_paystack.set_verify_status(q2.payout.reference, "success");
                    const auto reconciled = co_await server.payout_engine().reconcile_stale_pending_payouts();
                    require(reconciled >= 1, "Expected stale PENDING payout to be reconciled to PAID");

                    // 5. Test Liquidity Protection (insufficient balance reverts to QUEUED + 2h without burning attempts).
                    const auto q3_res = co_await send_http(
                        port, http::verb::post, "/payouts/request",
                        R"({"creator_id":")" + creator_id + R"(","amount_cents":1000})",
                        creator_id);
                    require(q3_res.result() == http::status::ok, "queue #3 failed");
                    control_plane::QueuePayoutResponse q3{};
                    (void)glz::read<glz::opts{.error_on_unknown_keys = false}>(q3, q3_res.body());

                    mock_paystack.set_transfer_mode(MockPaystackServer::TransferMode::InsufficientBalance);
                    (void)co_await server.payout_engine().process_one_queued_payout();
                    {
                        PgConnPtr pg(PQconnectdb(std::string(kPgConninfo).c_str()));
                        const char* p[1] = {q3.payout.id.c_str()};
                        PgResultPtr r(PQexecParams(
                            pg.get(),
                            "SELECT status, attempts, next_retry_at > NOW() + INTERVAL '1 hour' FROM payouts WHERE id = $1::uuid",
                            1, nullptr, p, nullptr, nullptr, 0));
                        require(r && PQntuples(r.get()) == 1, "Missing payout #3");
                        require(std::string_view(PQgetvalue(r.get(), 0, 0)) == "QUEUED", "Liquidity error must revert to QUEUED");
                        require(std::string_view(PQgetvalue(r.get(), 0, 1)) == "0", "Liquidity error must not burn attempts");
                        require(std::string_view(PQgetvalue(r.get(), 0, 2)) == "t", "Liquidity error must defer by ~2 hours");
                    }

                    // 6. Test transient transfer.failed retry with NEW reference + transfer.reversed refund + NEEDS_UPDATE.
                    mock_paystack.set_transfer_mode(MockPaystackServer::TransferMode::Pending);
                    // Bring q3 next_retry_at to NOW() so worker picks it up.
                    {
                        PgConnPtr pg(PQconnectdb(std::string(kPgConninfo).c_str()));
                        const char* p[1] = {q3.payout.id.c_str()};
                        PQexecParams(pg.get(), "UPDATE payouts SET next_retry_at = NOW() WHERE id = $1::uuid", 1, nullptr, p, nullptr, nullptr, 0);
                    }
                    (void)co_await server.payout_engine().process_one_queued_payout();

                    const std::string wh_fail = R"({"event":"transfer.failed","data":{"reference":")" +
                        q3.payout.reference + R"(","gateway_response":"Temporary bank switch timeout"}})";
                    const auto wh_fail_sig = control_plane::compute_paystack_signature(kPaystackSecret, wh_fail);
                    const auto wf = co_await send_http(port, http::verb::post, "/webhooks/paystack", wh_fail, {}, wh_fail_sig);
                    require(wf.result() == http::status::ok, "transient transfer.failed webhook failed");

                    std::string new_ref3;
                    {
                        PgConnPtr pg(PQconnectdb(std::string(kPgConninfo).c_str()));
                        const char* p[1] = {q3.payout.id.c_str()};
                        PgResultPtr r(PQexecParams(pg.get(), "SELECT status, reference FROM payouts WHERE id = $1::uuid", 1, nullptr, p, nullptr, nullptr, 0));
                        require(std::string_view(PQgetvalue(r.get(), 0, 0)) == "QUEUED", "Transient failure must re-queue");
                        new_ref3 = PQgetvalue(r.get(), 0, 1);
                        require(new_ref3 != q3.payout.reference, "Transient failure retry must assign a NEW reference");
                        PQexecParams(pg.get(), "UPDATE payouts SET next_retry_at = NOW() WHERE id = $1::uuid", 1, nullptr, p, nullptr, nullptr, 0);
                    }
                    (void)co_await server.payout_engine().process_one_queued_payout();

                    // Now trigger transfer.reversed on new_ref3 -> refunds wallet + marks bank account NEEDS_UPDATE!
                    const std::string wh_rev = R"({"event":"transfer.reversed","data":{"reference":")" +
                        new_ref3 + R"(","gateway_response":"Account closed by beneficiary"}})";
                    const auto wh_rev_sig = control_plane::compute_paystack_signature(kPaystackSecret, wh_rev);
                    const auto wr = co_await send_http(port, http::verb::post, "/webhooks/paystack", wh_rev, {}, wh_rev_sig);
                    require(wr.result() == http::status::ok, "transfer.reversed webhook failed");

                    const auto dash_res = co_await send_http(
                        port, http::verb::get, "/payouts?creator_id=" + creator_id, "", creator_id);
                    require(dash_res.result() == http::status::ok, "GET /payouts failed");
                    control_plane::PayoutsDashboardResponse dash{};
                    require(!glz::read<glz::opts{.error_on_unknown_keys = false}>(dash, dash_res.body()), "parse payouts dash");
                    require(dash.bank_account.status == "NEEDS_UPDATE", "Reversal must mark bank account NEEDS_UPDATE");
                    require(dash.payable_cents == 2250, "Reversal must refund 1000 cents back to creator payable (4250 - 1000 - 1000 = 2250)");
                    require(dash.payout_hold_cents == 0, "Payout hold must return to 0");

                    // 7. Verify global double-entry zero-sum ledger audit!
                    const auto audit = co_await server.ledger_db().audit_global_ledger();
                    require(audit.ok && audit.global_sum_cents == 0 && audit.unbalanced_journal_count == 0,
                            "Global double-entry ledger must remain 100% zero-sum");
                } catch (...) {
                    test_ep = std::current_exception();
                }
                mock_paystack.stop();
                server.stop();
                ioc.stop();
                co_return;
            },
            asio::detached);

        ioc.run();
        if (test_ep) {
            std::rethrow_exception(test_ep);
        }
        std::cout << "[PASS] e2e_pass19_autonomous_payouts\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "[FAIL] e2e_pass19_autonomous_payouts: " << ex.what() << '\n';
        return 1;
    }
}
