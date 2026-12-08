#include "server/ledger_db.hpp"

#include <boost/asio/as_tuple.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/asio/use_awaitable.hpp>
#include <glaze/json.hpp>
#include <libpq-fe.h>
#include <sodium.h>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace control_plane {

namespace asio = boost::asio;

namespace {

struct PgResultDeleter {
    void operator()(PGresult* res) const noexcept {
        if (res != nullptr) {
            PQclear(res);
        }
    }
};

using PgResultPtr = std::unique_ptr<PGresult, PgResultDeleter>;

struct PgParam {
    std::string data;
    bool is_binary{false};
    bool is_null{false};

    static PgParam text(std::string value) {
        return PgParam{std::move(value), false, false};
    }

    static PgParam binary(std::span<const std::uint8_t> bytes) {
        std::string raw(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        return PgParam{std::move(raw), true, false};
    }

    static PgParam null_val() {
        return PgParam{{}, false, true};
    }
};

struct QueryOutcome {
    PgResultPtr result;
    std::string error;
    std::string sqlstate;
    bool ok{false};
};

bool is_valid_decimal_rate(std::string_view rate) noexcept {
    if (rate.empty() || rate.size() > 20) {
        return false;
    }
    bool saw_digit = false;
    bool saw_dot = false;
    for (const char c : rate) {
        if (c >= '0' && c <= '9') {
            saw_digit = true;
        } else if (c == '.' && !saw_dot) {
            saw_dot = true;
        } else {
            return false;
        }
    }
    return saw_digit;
}

std::optional<std::int64_t> parse_i64(std::string_view text) noexcept {
    if (text.empty()) {
        return std::nullopt;
    }
    std::int64_t value = 0;
    const char* begin = text.data();
    const char* end = begin + text.size();
    const auto [ptr, ec] = std::from_chars(begin, end, value);
    if (ec != std::errc{} || ptr != end) {
        return std::nullopt;
    }
    return value;
}

bool is_retryable_sqlstate(std::string_view sqlstate) noexcept {
    return sqlstate == "40001" || sqlstate == "40P01";
}

std::string normalize_media_type(std::string_view raw) {
    if (raw.empty()) {
        return "MUSIC";
    }
    std::string out;
    out.reserve(raw.size());
    for (const char c : raw) {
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

bool sanitize_and_validate_tags(
    const std::vector<std::string>& raw_tags,
    std::vector<std::string>& out_clean,
    std::string& out_err,
    bool require_non_empty) {
    out_clean.clear();
    std::vector<std::string> seen_lower;
    for (const auto& raw : raw_tags) {
        std::string_view sv(raw);
        while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t' || sv.front() == '\r' || sv.front() == '\n')) {
            sv.remove_prefix(1);
        }
        while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t' || sv.back() == '\r' || sv.back() == '\n')) {
            sv.remove_suffix(1);
        }
        if (sv.empty()) {
            continue;
        }
        if (sv.size() > 32U) {
            out_err = "Each tag must be at most 32 characters";
            return false;
        }
        for (const unsigned char uc : sv) {
            if (uc < 0x20U) {
                out_err = "Tags must not contain control characters";
                return false;
            }
        }
        const std::string lower = to_lower_ascii(sv);
        if (std::find(seen_lower.begin(), seen_lower.end(), lower) != seen_lower.end()) {
            continue;
        }
        seen_lower.push_back(lower);
        out_clean.emplace_back(sv);
        if (out_clean.size() > 5U) {
            out_err = "At least 1 tag and at most 5 tags are required";
            return false;
        }
    }
    if (require_non_empty && out_clean.empty()) {
        out_err = "At least 1 tag and at most 5 tags are required";
        return false;
    }
    return true;
}

std::string format_pg_text_array(const std::vector<std::string>& items) {
    std::string out = "{";
    for (std::size_t i = 0; i < items.size(); ++i) {
        if (i > 0U) {
            out.push_back(',');
        }
        out.push_back('"');
        for (const char c : items[i]) {
            if (c == '\\' || c == '"') {
                out.push_back('\\');
            }
            out.push_back(c);
        }
        out.push_back('"');
    }
    out.push_back('}');
    return out;
}

constexpr int kMaxSerializableRetries = 40;
constexpr std::size_t kMaxIdleConnections = 32;

} // namespace

class AsyncPgConnection {
public:
    explicit AsyncPgConnection(asio::any_io_executor ex)
        : sock_(std::move(ex)) {}

    ~AsyncPgConnection() {
        close();
    }

    AsyncPgConnection(const AsyncPgConnection&) = delete;
    AsyncPgConnection& operator=(const AsyncPgConnection&) = delete;

    void close() noexcept {
        boost::system::error_code ec;
        if (sock_.is_open()) {
            // Release socket ownership from Boost.Asio BEFORE PQfinish closes it.
            sock_.release(ec);
        }
        bound_fd_ = -1;
        if (conn_ != nullptr) {
            PQfinish(conn_);
            conn_ = nullptr;
        }
    }

    bool is_healthy() const noexcept {
        return conn_ != nullptr && PQstatus(conn_) == CONNECTION_OK &&
               PQtransactionStatus(conn_) == PQTRANS_IDLE;
    }

    asio::awaitable<std::string> async_connect(std::string_view conninfo) {
        close();

        const std::string conninfo_z(conninfo);
        conn_ = PQconnectStart(conninfo_z.c_str());
        if (conn_ == nullptr) {
            co_return std::string("PQconnectStart returned null");
        }
        if (PQstatus(conn_) == CONNECTION_BAD) {
            std::string err = PQerrorMessage(conn_);
            close();
            co_return err;
        }

        PostgresPollingStatusType status = PGRES_POLLING_WRITING;
        while (status != PGRES_POLLING_OK) {
            if (status == PGRES_POLLING_FAILED) {
                std::string err = PQerrorMessage(conn_);
                close();
                co_return err;
            }

            if (auto sync_err = sync_socket_handle(); !sync_err.empty()) {
                close();
                co_return sync_err;
            }

            const auto wait_type = (status == PGRES_POLLING_READING)
                                       ? asio::ip::tcp::socket::wait_read
                                       : asio::ip::tcp::socket::wait_write;

            auto [ec] = co_await sock_.async_wait(wait_type, asio::as_tuple(asio::use_awaitable));
            if (ec) {
                close();
                co_return std::string("PostgreSQL connect async_wait failed: ") + ec.message();
            }

            status = PQconnectPoll(conn_);
        }

        if (auto sync_err = sync_socket_handle(); !sync_err.empty()) {
            close();
            co_return sync_err;
        }

        if (PQsetnonblocking(conn_, 1) != 0) {
            std::string err = PQerrorMessage(conn_);
            close();
            co_return err;
        }

        co_return std::string{};
    }

    asio::awaitable<QueryOutcome> async_exec_params(
        const char* sql,
        const std::vector<PgParam>& params) {
        QueryOutcome outcome{};
        if (conn_ == nullptr || PQstatus(conn_) != CONNECTION_OK) {
            outcome.error = "PostgreSQL connection is not open";
            co_return outcome;
        }

        std::vector<const char*> values;
        std::vector<int> lengths;
        std::vector<int> formats;
        values.reserve(params.size());
        lengths.reserve(params.size());
        formats.reserve(params.size());

        for (const auto& p : params) {
            if (p.is_null) {
                values.push_back(nullptr);
                lengths.push_back(0);
                formats.push_back(0);
            } else {
                values.push_back(p.data.c_str());
                lengths.push_back(static_cast<int>(p.data.size()));
                formats.push_back(p.is_binary ? 1 : 0);
            }
        }

        const int sent = PQsendQueryParams(
            conn_,
            sql,
            static_cast<int>(params.size()),
            nullptr,
            values.empty() ? nullptr : values.data(),
            lengths.empty() ? nullptr : lengths.data(),
            formats.empty() ? nullptr : formats.data(),
            0);

        if (sent == 0) {
            outcome.error = PQerrorMessage(conn_);
            co_return outcome;
        }

        // Flush outbound query buffer asynchronously without blocking the io_context.
        for (;;) {
            const int flush_rc = PQflush(conn_);
            if (flush_rc == 0) {
                break;
            }
            if (flush_rc < 0) {
                outcome.error = PQerrorMessage(conn_);
                co_return outcome;
            }
            if (auto sync_err = sync_socket_handle(); !sync_err.empty()) {
                outcome.error = std::move(sync_err);
                co_return outcome;
            }
            auto [ec] = co_await sock_.async_wait(
                asio::ip::tcp::socket::wait_write,
                asio::as_tuple(asio::use_awaitable));
            if (ec) {
                outcome.error = std::string("PostgreSQL flush async_wait failed: ") + ec.message();
                co_return outcome;
            }
            if (PQconsumeInput(conn_) == 0) {
                outcome.error = PQerrorMessage(conn_);
                co_return outcome;
            }
        }

        // Read all results until PQgetResult returns nullptr.
        PgResultPtr first_result;
        for (;;) {
            while (PQisBusy(conn_) == 1) {
                if (auto sync_err = sync_socket_handle(); !sync_err.empty()) {
                    outcome.error = std::move(sync_err);
                    co_return outcome;
                }
                auto [ec] = co_await sock_.async_wait(
                    asio::ip::tcp::socket::wait_read,
                    asio::as_tuple(asio::use_awaitable));
                if (ec) {
                    outcome.error = std::string("PostgreSQL read async_wait failed: ") + ec.message();
                    co_return outcome;
                }
                if (PQconsumeInput(conn_) == 0) {
                    outcome.error = PQerrorMessage(conn_);
                    co_return outcome;
                }
            }

            PgResultPtr res(PQgetResult(conn_));
            if (!res) {
                break;
            }
            if (!first_result) {
                first_result = std::move(res);
            }
        }

        if (!first_result) {
            outcome.error = PQerrorMessage(conn_);
            co_return outcome;
        }

        const ExecStatusType st = PQresultStatus(first_result.get());
        if (st == PGRES_COMMAND_OK || st == PGRES_TUPLES_OK) {
            outcome.ok = true;
            outcome.result = std::move(first_result);
            co_return outcome;
        }

        const char* state = PQresultErrorField(first_result.get(), PG_DIAG_SQLSTATE);
        if (state != nullptr) {
            outcome.sqlstate = state;
        }
        const char* err_msg = PQresultErrorMessage(first_result.get());
        outcome.error = (err_msg != nullptr && *err_msg != '\0') ? err_msg : PQerrorMessage(conn_);
        outcome.result = std::move(first_result);
        co_return outcome;
    }

    asio::awaitable<QueryOutcome> async_exec(const char* sql) {
        static const std::vector<PgParam> kEmpty;
        co_return co_await async_exec_params(sql, kEmpty);
    }

private:
    std::string sync_socket_handle() {
        const int fd = PQsocket(conn_);
        if (fd < 0) {
            return "PQsocket returned invalid descriptor";
        }
        if (sock_.is_open() && bound_fd_ == fd) {
            return {};
        }

        boost::system::error_code ec;
        if (sock_.is_open()) {
            sock_.release(ec);
            bound_fd_ = -1;
        }

        // On Windows (MSVC), wrap PQsocket() into boost::asio::ip::tcp::socket
        // using assign() and release() before PQfinish().
        sock_.assign(
            asio::ip::tcp::v4(),
            static_cast<asio::ip::tcp::socket::native_handle_type>(fd),
            ec);
        if (ec) {
            return std::string("tcp::socket::assign failed: ") + ec.message();
        }
        bound_fd_ = fd;
        return {};
    }

    PGconn* conn_{nullptr};
    asio::ip::tcp::socket sock_;
    int bound_fd_{-1};
};

namespace {

asio::awaitable<std::optional<std::int64_t>> ensure_account_id(
    AsyncPgConnection& conn,
    std::optional<std::string> owner_user_id,
    const std::string& account_code,
    const char* account_type,
    std::string& out_error,
    std::string& out_sqlstate) {
    if (owner_user_id.has_value()) {
        auto ins = co_await conn.async_exec_params(
            "INSERT INTO accounts (owner_user_id, code, type, currency) "
            "VALUES ($1::uuid, $2, $3::account_type, 'USD') "
            "ON CONFLICT (code) DO NOTHING",
            {PgParam::text(*owner_user_id), PgParam::text(account_code), PgParam::text(account_type)});
        if (!ins.ok) {
            out_error = ins.error;
            out_sqlstate = (ins.sqlstate == "23505") ? "40001" : ins.sqlstate;
            co_return std::nullopt;
        }
    }

    auto sel = co_await conn.async_exec_params(
        "SELECT id FROM accounts WHERE code = $1",
        {PgParam::text(account_code)});
    if (!sel.ok) {
        out_error = sel.error;
        out_sqlstate = sel.sqlstate;
        co_return std::nullopt;
    }
    if (PQntuples(sel.result.get()) != 1) {
        if (owner_user_id.has_value() && PQntuples(sel.result.get()) == 0) {
            out_sqlstate = "40001";
            out_error = "Concurrent account creation outside SERIALIZABLE snapshot: " + account_code;
        } else {
            out_error = "Account not found: " + account_code;
        }
        co_return std::nullopt;
    }

    const char* raw_id = PQgetvalue(sel.result.get(), 0, 0);
    const auto parsed = parse_i64(raw_id ? std::string_view{raw_id} : std::string_view{});
    if (!parsed) {
        out_error = "Failed to parse account id for: " + account_code;
        co_return std::nullopt;
    }
    co_return parsed;
}

asio::awaitable<std::optional<std::int64_t>> query_credit_balance_cents(
    AsyncPgConnection& conn,
    std::int64_t account_id,
    std::string& out_error,
    std::string& out_sqlstate) {
    auto res = co_await conn.async_exec_params(
        "SELECT COALESCE(-SUM(amount_cents), 0) FROM ledger_lines WHERE account_id = $1::bigint",
        {PgParam::text(std::to_string(account_id))});
    if (!res.ok) {
        out_error = res.error;
        out_sqlstate = res.sqlstate;
        co_return std::nullopt;
    }
    if (PQntuples(res.result.get()) != 1) {
        out_error = "Unexpected row count querying account balance";
        co_return std::nullopt;
    }
    const char* val = PQgetvalue(res.result.get(), 0, 0);
    const auto parsed = parse_i64(val ? std::string_view{val} : std::string_view{});
    if (!parsed) {
        out_error = "Failed to parse account balance";
        co_return std::nullopt;
    }
    co_return parsed;
}

} // namespace

LedgerDb::LedgerDb(
    asio::any_io_executor executor,
    std::string conninfo,
    std::array<std::uint8_t, 32> ed25519_public_key,
    std::array<std::uint8_t, 64> ed25519_secret_key)
    : executor_(std::move(executor)),
      conninfo_(std::move(conninfo)),
      ed25519_public_key_(ed25519_public_key),
      ed25519_secret_key_(ed25519_secret_key) {}

LedgerDb::~LedgerDb() {
    std::lock_guard lock(pool_mutex_);
    idle_pool_.clear();
}

asio::awaitable<std::unique_ptr<AsyncPgConnection>> LedgerDb::acquire_connection() {
    {
        std::lock_guard lock(pool_mutex_);
        while (!idle_pool_.empty()) {
            auto conn = std::move(idle_pool_.back());
            idle_pool_.pop_back();
            if (conn && conn->is_healthy()) {
                co_return conn;
            }
        }
    }

    auto conn = std::make_unique<AsyncPgConnection>(executor_);
    const std::string err = co_await conn->async_connect(conninfo_);
    if (!err.empty()) {
        co_return nullptr;
    }
    co_return conn;
}

void LedgerDb::release_connection(std::unique_ptr<AsyncPgConnection> conn) noexcept {
    if (!conn || !conn->is_healthy()) {
        return;
    }
    std::lock_guard lock(pool_mutex_);
    if (idle_pool_.size() < kMaxIdleConnections) {
        idle_pool_.push_back(std::move(conn));
    }
}

asio::awaitable<TopupResult> LedgerDb::credit_wallet_topup(
    std::string clearing_account_code,
    std::string reference_id,
    std::string description,
    std::string buyer_user_id,
    std::int64_t amount_cents,
    std::string fx_rate_ngn) {
    TopupResult out{};
    const std::string wallet_code = "USER_WALLET_" + buyer_user_id;

    for (int attempt = 0; attempt < kMaxSerializableRetries; ++attempt) {
        auto conn = co_await acquire_connection();
        if (!conn) {
            out.status = LedgerStatus::DatabaseError;
            out.error_message = "Failed to connect to PostgreSQL";
            co_return out;
        }

        std::string sqlstate;
        auto begin = co_await conn->async_exec("BEGIN ISOLATION LEVEL SERIALIZABLE");
        if (!begin.ok) {
            out.status = LedgerStatus::DatabaseError;
            out.error_message = begin.error;
            conn->close();
            co_return out;
        }

        const auto rollback_and_check_retry = [&](const std::string& err, const std::string& state) -> asio::awaitable<bool> {
            (void)co_await conn->async_exec("ROLLBACK");
            if (is_retryable_sqlstate(state) && attempt + 1 < kMaxSerializableRetries) {
                serializable_retry_count_.fetch_add(1, std::memory_order_relaxed);
                release_connection(std::move(conn));
                const std::uint32_t max_ms =
                    std::min<std::uint32_t>(50U, 2U * static_cast<std::uint32_t>(attempt + 1));
                const std::uint32_t delay_ms = 1U + randombytes_uniform(max_ms);
                asio::steady_timer timer(executor_);
                timer.expires_after(std::chrono::milliseconds{delay_ms});
                (void)co_await timer.async_wait(asio::as_tuple(asio::use_awaitable));
                co_return true;
            }
            out.status = LedgerStatus::DatabaseError;
            out.error_message = err;
            release_connection(std::move(conn));
            co_return false;
        };

        std::string helper_err;
        const auto sys_cash_id = co_await ensure_account_id(
            *conn, std::nullopt, clearing_account_code, "ASSET", helper_err, sqlstate);
        if (!sys_cash_id) {
            if (co_await rollback_and_check_retry(helper_err, sqlstate)) {
                continue;
            }
            co_return out;
        }

        const auto wallet_id = co_await ensure_account_id(
            *conn, buyer_user_id, wallet_code, "LIABILITY", helper_err, sqlstate);
        if (!wallet_id) {
            if (co_await rollback_and_check_retry(helper_err, sqlstate)) {
                continue;
            }
            co_return out;
        }

        auto je_ins = co_await conn->async_exec_params(
            "INSERT INTO journal_entries (reference_type, reference_id, fx_rate_ngn, description) "
            "VALUES ('WALLET_TOPUP', $1, $2::numeric(12,4), $3) "
            "ON CONFLICT (reference_id) DO NOTHING "
            "RETURNING id::text",
            {
                PgParam::text(reference_id),
                PgParam::text(fx_rate_ngn),
                PgParam::text(description),
            });
        if (!je_ins.ok) {
            if (co_await rollback_and_check_retry(je_ins.error, je_ins.sqlstate)) {
                continue;
            }
            co_return out;
        }

        if (PQntuples(je_ins.result.get()) == 0) {
            // Idempotent replay: fetch existing journal entry id and current balance.
            auto existing = co_await conn->async_exec_params(
                "SELECT id::text FROM journal_entries WHERE reference_id = $1",
                {PgParam::text(reference_id)});
            if (!existing.ok || PQntuples(existing.result.get()) != 1) {
                if (co_await rollback_and_check_retry(
                        existing.ok ? "Existing journal entry missing on conflict" : existing.error,
                        existing.sqlstate)) {
                    continue;
                }
                co_return out;
            }

            const std::string existing_je_id = PQgetvalue(existing.result.get(), 0, 0);
            const auto balance = co_await query_credit_balance_cents(*conn, *wallet_id, helper_err, sqlstate);
            if (!balance) {
                if (co_await rollback_and_check_retry(helper_err, sqlstate)) {
                    continue;
                }
                co_return out;
            }

            auto commit = co_await conn->async_exec("COMMIT");
            if (!commit.ok) {
                if (co_await rollback_and_check_retry(commit.error, commit.sqlstate)) {
                    continue;
                }
                co_return out;
            }

            out.status = LedgerStatus::Ok;
            out.journal_entry_id = existing_je_id;
            out.balance_cents = *balance;
            out.idempotent_replay = true;
            release_connection(std::move(conn));
            co_return out;
        }

        const std::string journal_entry_id = PQgetvalue(je_ins.result.get(), 0, 0);

        // Double-entry lines:
        //   Debit  <clearing_account_code> (+amount_cents)
        //   Credit USER_WALLET_<buyer>     (-amount_cents)
        auto lines_ins = co_await conn->async_exec_params(
            "INSERT INTO ledger_lines (journal_entry_id, account_id, amount_cents) VALUES "
            "($1::uuid, $2::bigint, $3::bigint), "
            "($1::uuid, $4::bigint, $5::bigint)",
            {
                PgParam::text(journal_entry_id),
                PgParam::text(std::to_string(*sys_cash_id)),
                PgParam::text(std::to_string(amount_cents)),
                PgParam::text(std::to_string(*wallet_id)),
                PgParam::text(std::to_string(-amount_cents)),
            });
        if (!lines_ins.ok) {
            if (co_await rollback_and_check_retry(lines_ins.error, lines_ins.sqlstate)) {
                continue;
            }
            co_return out;
        }

        const auto balance = co_await query_credit_balance_cents(*conn, *wallet_id, helper_err, sqlstate);
        if (!balance) {
            if (co_await rollback_and_check_retry(helper_err, sqlstate)) {
                continue;
            }
            co_return out;
        }

        auto commit = co_await conn->async_exec("COMMIT");
        if (!commit.ok) {
            if (co_await rollback_and_check_retry(commit.error, commit.sqlstate)) {
                continue;
            }
            co_return out;
        }

        out.status = LedgerStatus::Ok;
        out.journal_entry_id = journal_entry_id;
        out.balance_cents = *balance;
        out.idempotent_replay = false;
        release_connection(std::move(conn));
        co_return out;
    }

    out.status = LedgerStatus::DatabaseError;
    out.error_message = "Exceeded SERIALIZABLE retry limit";
    co_return out;
}

asio::awaitable<TopupResult> LedgerDb::credit_wallet_from_paddle(
    std::string event_id,
    std::string buyer_user_id,
    std::int64_t amount_cents,
    std::string fx_rate_ngn) {
    if (event_id.empty() || event_id.size() > 100 || !is_valid_uuid(buyer_user_id) ||
        amount_cents <= 0 || !is_valid_decimal_rate(fx_rate_ngn)) {
        TopupResult out{};
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "Invalid Paddle top-up parameters";
        co_return out;
    }

    const std::string reference_id = "paddle:" + event_id;
    const std::string description = "Paddle wallet top-up for buyer " + buyer_user_id;
    co_return co_await credit_wallet_topup(
        "SYS_PADDLE_CASH",
        reference_id,
        description,
        std::move(buyer_user_id),
        amount_cents,
        std::move(fx_rate_ngn));
}

asio::awaitable<TopupResult> LedgerDb::credit_wallet_from_paystack(
    std::string paystack_reference,
    std::string buyer_user_id,
    std::int64_t amount_cents,
    std::string fx_rate_ngn) {
    if (paystack_reference.empty() || paystack_reference.size() > 100 ||
        !is_valid_uuid(buyer_user_id) || amount_cents <= 0 ||
        !is_valid_decimal_rate(fx_rate_ngn)) {
        TopupResult out{};
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "Invalid Paystack top-up parameters";
        co_return out;
    }

    const std::string reference_id = "paystack:" + paystack_reference;
    const std::string description = "Paystack wallet top-up for buyer " + buyer_user_id;
    co_return co_await credit_wallet_topup(
        "SYS_PAYSTACK_CASH",
        reference_id,
        description,
        std::move(buyer_user_id),
        amount_cents,
        std::move(fx_rate_ngn));
}

asio::awaitable<PurchaseResult> LedgerDb::purchase_pack(
    std::string buyer_user_id,
    std::string seller_user_id,
    std::string pack_id,
    std::int64_t amount_cents,
    std::string fx_rate_ngn,
    std::string pack_title) {
    PurchaseResult out{};
    if (!is_valid_uuid(buyer_user_id) || !is_valid_uuid(seller_user_id) ||
        !is_valid_uuid(pack_id) || buyer_user_id == seller_user_id ||
        amount_cents <= 0 || !is_valid_decimal_rate(fx_rate_ngn)) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "Invalid purchase parameters";
        co_return out;
    }

    // Strict integer cent arithmetic: Seller gets 85%, Platform gets remaining 15%.
    const std::int64_t seller_cents = (amount_cents * 85) / 100;
    const std::int64_t fee_cents = amount_cents - seller_cents;
    if (seller_cents <= 0 || fee_cents <= 0) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "Purchase amount too small for 85/15 integer split";
        co_return out;
    }

    const std::string buyer_wallet_code = "USER_WALLET_" + buyer_user_id;
    const std::string seller_payable_code = "CREATOR_PAYABLE_" + seller_user_id;

    for (int attempt = 0; attempt < kMaxSerializableRetries; ++attempt) {
        auto conn = co_await acquire_connection();
        if (!conn) {
            out.status = LedgerStatus::DatabaseError;
            out.error_message = "Failed to connect to PostgreSQL";
            co_return out;
        }

        std::string sqlstate;
        auto begin = co_await conn->async_exec("BEGIN ISOLATION LEVEL SERIALIZABLE");
        if (!begin.ok) {
            out.status = LedgerStatus::DatabaseError;
            out.error_message = begin.error;
            conn->close();
            co_return out;
        }

        const auto rollback_and_check_retry = [&](const std::string& err, const std::string& state) -> asio::awaitable<bool> {
            (void)co_await conn->async_exec("ROLLBACK");
            if (is_retryable_sqlstate(state) && attempt + 1 < kMaxSerializableRetries) {
                serializable_retry_count_.fetch_add(1, std::memory_order_relaxed);
                release_connection(std::move(conn));
                const std::uint32_t max_ms =
                    std::min<std::uint32_t>(50U, 2U * static_cast<std::uint32_t>(attempt + 1));
                const std::uint32_t delay_ms = 1U + randombytes_uniform(max_ms);
                asio::steady_timer timer(executor_);
                timer.expires_after(std::chrono::milliseconds{delay_ms});
                (void)co_await timer.async_wait(asio::as_tuple(asio::use_awaitable));
                co_return true;
            }
            out.status = LedgerStatus::DatabaseError;
            out.error_message = err;
            release_connection(std::move(conn));
            co_return false;
        };

        std::string helper_err;
        auto own_chk = co_await conn->async_exec_params(
            "SELECT 1 FROM receipts "
            "WHERE buyer_id = $1::uuid AND pack_id = $2::uuid AND is_trailer = FALSE "
            "LIMIT 1",
            {PgParam::text(buyer_user_id), PgParam::text(pack_id)});
        if (!own_chk.ok) {
            if (co_await rollback_and_check_retry(own_chk.error, own_chk.sqlstate)) {
                continue;
            }
            co_return out;
        }
        if (PQntuples(own_chk.result.get()) > 0) {
            (void)co_await conn->async_exec("ROLLBACK");
            release_connection(std::move(conn));
            out.status = LedgerStatus::Conflict;
            out.error_message = "Already owned; use re-download instead";
            co_return out;
        }

        const auto buyer_wallet_id = co_await ensure_account_id(
            *conn, buyer_user_id, buyer_wallet_code, "LIABILITY", helper_err, sqlstate);
        if (!buyer_wallet_id) {
            if (co_await rollback_and_check_retry(helper_err, sqlstate)) {
                continue;
            }
            co_return out;
        }

        const auto seller_payable_id = co_await ensure_account_id(
            *conn, seller_user_id, seller_payable_code, "LIABILITY", helper_err, sqlstate);
        if (!seller_payable_id) {
            if (co_await rollback_and_check_retry(helper_err, sqlstate)) {
                continue;
            }
            co_return out;
        }

        const auto sys_rev_fee_id = co_await ensure_account_id(
            *conn, std::nullopt, "SYS_REV_FEE", "REVENUE", helper_err, sqlstate);
        if (!sys_rev_fee_id) {
            if (co_await rollback_and_check_retry(helper_err, sqlstate)) {
                continue;
            }
            co_return out;
        }

        const auto current_balance = co_await query_credit_balance_cents(
            *conn, *buyer_wallet_id, helper_err, sqlstate);
        if (!current_balance) {
            if (co_await rollback_and_check_retry(helper_err, sqlstate)) {
                continue;
            }
            co_return out;
        }

        if (*current_balance < amount_cents) {
            (void)co_await conn->async_exec("ROLLBACK");
            release_connection(std::move(conn));
            out.status = LedgerStatus::InsufficientFunds;
            out.error_message = "Insufficient wallet balance";
            out.buyer_balance_cents = *current_balance;
            co_return out;
        }

        const std::string receipt_id = generate_uuid_v4();
        const std::int64_t issued_at_unix = std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();

        const ReceiptPayload payload{
            .receipt_id = receipt_id,
            .buyer_id = buyer_user_id,
            .seller_id = seller_user_id,
            .pack_id = pack_id,
            .amount_cents = amount_cents,
            .issued_at_unix = issued_at_unix,
        };
        const auto signature = sign_receipt_payload(payload, ed25519_secret_key_);

        auto je_ins = co_await conn->async_exec_params(
            "INSERT INTO journal_entries (reference_type, reference_id, fx_rate_ngn, description) "
            "VALUES ('PACK_PURCHASE', $1, $2::numeric(12,4), $3) "
            "RETURNING id::text",
            {
                PgParam::text("purchase:" + receipt_id),
                PgParam::text(fx_rate_ngn),
                PgParam::text("Pack purchase " + pack_id + " by buyer " + buyer_user_id),
            });
        if (!je_ins.ok || PQntuples(je_ins.result.get()) != 1) {
            if (co_await rollback_and_check_retry(
                    je_ins.ok ? "Missing journal_entry_id" : je_ins.error, je_ins.sqlstate)) {
                continue;
            }
            co_return out;
        }

        const std::string journal_entry_id = PQgetvalue(je_ins.result.get(), 0, 0);

        // Double-entry lines:
        //   Debit  USER_WALLET_<buyer>      (+amount_cents)
        //   Credit CREATOR_PAYABLE_<seller> (-seller_cents) [85%]
        //   Credit SYS_REV_FEE              (-fee_cents)    [15%]
        auto lines_ins = co_await conn->async_exec_params(
            "INSERT INTO ledger_lines (journal_entry_id, account_id, amount_cents) VALUES "
            "($1::uuid, $2::bigint, $3::bigint), "
            "($1::uuid, $4::bigint, $5::bigint), "
            "($1::uuid, $6::bigint, $7::bigint)",
            {
                PgParam::text(journal_entry_id),
                PgParam::text(std::to_string(*buyer_wallet_id)),
                PgParam::text(std::to_string(amount_cents)),
                PgParam::text(std::to_string(*seller_payable_id)),
                PgParam::text(std::to_string(-seller_cents)),
                PgParam::text(std::to_string(*sys_rev_fee_id)),
                PgParam::text(std::to_string(-fee_cents)),
            });
        if (!lines_ins.ok) {
            if (co_await rollback_and_check_retry(lines_ins.error, lines_ins.sqlstate)) {
                continue;
            }
            co_return out;
        }

        auto receipt_ins = co_await conn->async_exec_params(
            "INSERT INTO receipts (receipt_id, buyer_id, seller_id, pack_id, relay_user_id, amount_cents, ed25519_signature, download_count, pack_title) "
            "VALUES ($1::uuid, $2::uuid, $3::uuid, $4::uuid, NULL, $5::bigint, $6::bytea, 1, $7)",
            {
                PgParam::text(receipt_id),
                PgParam::text(buyer_user_id),
                PgParam::text(seller_user_id),
                PgParam::text(pack_id),
                PgParam::text(std::to_string(amount_cents)),
                PgParam::binary(signature),
                PgParam::text(pack_title),
            });
        if (!receipt_ins.ok) {
            if (co_await rollback_and_check_retry(receipt_ins.error, receipt_ins.sqlstate)) {
                continue;
            }
            co_return out;
        }

        auto ent_ins = co_await conn->async_exec_params(
            "INSERT INTO user_library_entitlements (user_id, pack_id, seller_id, pack_title, source, archived_at, updated_at) "
            "VALUES ($1::uuid, $2::uuid, $3::uuid, $4, 'purchase', NULL, NOW()) "
            "ON CONFLICT (user_id, pack_id) DO UPDATE SET "
            "seller_id = EXCLUDED.seller_id, "
            "pack_title = CASE WHEN EXCLUDED.pack_title <> '' THEN EXCLUDED.pack_title ELSE user_library_entitlements.pack_title END, "
            "archived_at = NULL, "
            "updated_at = NOW()",
            {
                PgParam::text(buyer_user_id),
                PgParam::text(pack_id),
                PgParam::text(seller_user_id),
                PgParam::text(pack_title),
            });
        if (!ent_ins.ok) {
            if (co_await rollback_and_check_retry(ent_ins.error, ent_ins.sqlstate)) {
                continue;
            }
            co_return out;
        }

        auto commit = co_await conn->async_exec("COMMIT");
        if (!commit.ok) {
            if (co_await rollback_and_check_retry(commit.error, commit.sqlstate)) {
                continue;
            }
            co_return out;
        }

        out.status = LedgerStatus::Ok;
        out.buyer_balance_cents = *current_balance - amount_cents;
        out.seller_payable_cents = seller_cents;
        out.platform_fee_cents = fee_cents;
        out.receipt = SignedReceiptToken{
            .receipt_id = receipt_id,
            .buyer_id = buyer_user_id,
            .seller_id = seller_user_id,
            .pack_id = pack_id,
            .amount_cents = amount_cents,
            .issued_at_unix = issued_at_unix,
            .signature_hex = bytes_to_hex(signature),
            .public_key_hex = bytes_to_hex(ed25519_public_key_),
        };
        release_connection(std::move(conn));
        co_return out;
    }

    out.status = LedgerStatus::DatabaseError;
    out.error_message = "Exceeded SERIALIZABLE retry limit";
    co_return out;
}

asio::awaitable<RedownloadResult> LedgerDb::redownload_pack(
    std::string buyer_user_id,
    std::string pack_id,
    std::string fx_rate_ngn) {
    RedownloadResult out{};
    if (!is_valid_uuid(buyer_user_id) || !is_valid_uuid(pack_id) ||
        !is_valid_decimal_rate(fx_rate_ngn)) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "Invalid redownload parameters";
        co_return out;
    }

    const std::string buyer_wallet_code = "USER_WALLET_" + buyer_user_id;

    for (int attempt = 0; attempt < kMaxSerializableRetries; ++attempt) {
        auto conn = co_await acquire_connection();
        if (!conn) {
            out.status = LedgerStatus::DatabaseError;
            out.error_message = "Failed to connect to PostgreSQL";
            co_return out;
        }

        std::string sqlstate;
        auto begin = co_await conn->async_exec("BEGIN ISOLATION LEVEL SERIALIZABLE");
        if (!begin.ok) {
            out.status = LedgerStatus::DatabaseError;
            out.error_message = begin.error;
            conn->close();
            co_return out;
        }

        const auto rollback_and_check_retry = [&](const std::string& err, const std::string& state) -> asio::awaitable<bool> {
            (void)co_await conn->async_exec("ROLLBACK");
            if (is_retryable_sqlstate(state) && attempt + 1 < kMaxSerializableRetries) {
                serializable_retry_count_.fetch_add(1, std::memory_order_relaxed);
                release_connection(std::move(conn));
                const std::uint32_t max_ms =
                    std::min<std::uint32_t>(50U, 2U * static_cast<std::uint32_t>(attempt + 1));
                const std::uint32_t delay_ms = 1U + randombytes_uniform(max_ms);
                asio::steady_timer timer(executor_);
                timer.expires_after(std::chrono::milliseconds{delay_ms});
                (void)co_await timer.async_wait(asio::as_tuple(asio::use_awaitable));
                co_return true;
            }
            out.status = LedgerStatus::DatabaseError;
            out.error_message = err;
            release_connection(std::move(conn));
            co_return false;
        };

        auto rec_sel = co_await conn->async_exec_params(
            "SELECT receipt_id::text, seller_id::text, amount_cents, download_count, pack_title "
            "FROM receipts "
            "WHERE buyer_id = $1::uuid AND pack_id = $2::uuid "
            "ORDER BY created_at DESC LIMIT 1 FOR UPDATE",
            {PgParam::text(buyer_user_id), PgParam::text(pack_id)});
        if (!rec_sel.ok) {
            if (co_await rollback_and_check_retry(rec_sel.error, rec_sel.sqlstate)) {
                continue;
            }
            co_return out;
        }

        if (PQntuples(rec_sel.result.get()) == 0) {
            (void)co_await conn->async_exec("ROLLBACK");
            release_connection(std::move(conn));
            out.status = LedgerStatus::NotFound;
            out.error_message = "No existing purchase receipt found for buyer and pack";
            co_return out;
        }

        const std::string receipt_id = PQgetvalue(rec_sel.result.get(), 0, 0);
        const std::string seller_user_id = PQgetvalue(rec_sel.result.get(), 0, 1);
        const auto orig_amount_opt = parse_i64(PQgetvalue(rec_sel.result.get(), 0, 2));
        const auto cur_dl_opt = parse_i64(PQgetvalue(rec_sel.result.get(), 0, 3));
        const std::string pack_title = PQgetvalue(rec_sel.result.get(), 0, 4);

        if (!orig_amount_opt || *orig_amount_opt <= 0 || !cur_dl_opt || *cur_dl_opt < 1) {
            (void)co_await conn->async_exec("ROLLBACK");
            release_connection(std::move(conn));
            out.status = LedgerStatus::DatabaseError;
            out.error_message = "Corrupted receipt record";
            co_return out;
        }

        const std::int64_t orig_amount_cents = *orig_amount_opt;
        const std::int32_t new_download_count = static_cast<std::int32_t>(*cur_dl_opt + 1LL);
        const std::int32_t remaining_free = std::max<std::int32_t>(0, 3 - new_download_count);

        std::string helper_err;
        const auto buyer_wallet_id = co_await ensure_account_id(
            *conn, buyer_user_id, buyer_wallet_code, "LIABILITY", helper_err, sqlstate);
        if (!buyer_wallet_id) {
            if (co_await rollback_and_check_retry(helper_err, sqlstate)) {
                continue;
            }
            co_return out;
        }

        const auto current_balance = co_await query_credit_balance_cents(
            *conn, *buyer_wallet_id, helper_err, sqlstate);
        if (!current_balance) {
            if (co_await rollback_and_check_retry(helper_err, sqlstate)) {
                continue;
            }
            co_return out;
        }

        std::int64_t fee_cents = 0;
        std::int64_t seller_cents = 0;
        std::int64_t platform_fee_cents = 0;
        std::string journal_entry_id;

        if (new_download_count >= 4) {
            // 10% re-download fee (minimum 10 cents), strict integer arithmetic with 85/15 split.
            fee_cents = std::max<std::int64_t>(10LL, (orig_amount_cents * 10LL) / 100LL);
            seller_cents = (fee_cents * 85LL) / 100LL;
            platform_fee_cents = fee_cents - seller_cents;

            if (*current_balance < fee_cents) {
                (void)co_await conn->async_exec("ROLLBACK");
                release_connection(std::move(conn));
                out.status = LedgerStatus::InsufficientFunds;
                out.error_message = "Insufficient wallet balance for re-download fee";
                out.buyer_balance_cents = *current_balance;
                co_return out;
            }

            const std::string seller_payable_code = "CREATOR_PAYABLE_" + seller_user_id;
            const auto seller_payable_id = co_await ensure_account_id(
                *conn, seller_user_id, seller_payable_code, "LIABILITY", helper_err, sqlstate);
            if (!seller_payable_id) {
                if (co_await rollback_and_check_retry(helper_err, sqlstate)) {
                    continue;
                }
                co_return out;
            }

            const auto sys_rev_fee_id = co_await ensure_account_id(
                *conn, std::nullopt, "SYS_REV_FEE", "REVENUE", helper_err, sqlstate);
            if (!sys_rev_fee_id) {
                if (co_await rollback_and_check_retry(helper_err, sqlstate)) {
                    continue;
                }
                co_return out;
            }

            const std::string ref_id = "redownload:" + receipt_id + ":" + std::to_string(new_download_count);
            auto je_ins = co_await conn->async_exec_params(
                "INSERT INTO journal_entries (reference_type, reference_id, fx_rate_ngn, description) "
                "VALUES ('REDOWNLOAD_FEE', $1, $2::numeric(12,4), $3) "
                "RETURNING id::text",
                {
                    PgParam::text(ref_id),
                    PgParam::text(fx_rate_ngn),
                    PgParam::text(
                        "Re-download #" + std::to_string(new_download_count) + " fee for pack " + pack_id),
                });
            if (!je_ins.ok || PQntuples(je_ins.result.get()) != 1) {
                if (co_await rollback_and_check_retry(
                        je_ins.ok ? "Missing journal_entry_id" : je_ins.error, je_ins.sqlstate)) {
                    continue;
                }
                co_return out;
            }

            journal_entry_id = PQgetvalue(je_ins.result.get(), 0, 0);

            // Double-entry lines:
            //   Debit  USER_WALLET_<buyer>      (+fee_cents)
            //   Credit CREATOR_PAYABLE_<seller> (-seller_cents)       [85%]
            //   Credit SYS_REV_FEE              (-platform_fee_cents) [15%]
            auto lines_ins = co_await conn->async_exec_params(
                "INSERT INTO ledger_lines (journal_entry_id, account_id, amount_cents) VALUES "
                "($1::uuid, $2::bigint, $3::bigint), "
                "($1::uuid, $4::bigint, $5::bigint), "
                "($1::uuid, $6::bigint, $7::bigint)",
                {
                    PgParam::text(journal_entry_id),
                    PgParam::text(std::to_string(*buyer_wallet_id)),
                    PgParam::text(std::to_string(fee_cents)),
                    PgParam::text(std::to_string(*seller_payable_id)),
                    PgParam::text(std::to_string(-seller_cents)),
                    PgParam::text(std::to_string(*sys_rev_fee_id)),
                    PgParam::text(std::to_string(-platform_fee_cents)),
                });
            if (!lines_ins.ok) {
                if (co_await rollback_and_check_retry(lines_ins.error, lines_ins.sqlstate)) {
                    continue;
                }
                co_return out;
            }
        }

        auto upd_rec = co_await conn->async_exec_params(
            "UPDATE receipts SET download_count = $2::integer WHERE receipt_id = $1::uuid",
            {PgParam::text(receipt_id), PgParam::text(std::to_string(new_download_count))});
        if (!upd_rec.ok) {
            if (co_await rollback_and_check_retry(upd_rec.error, upd_rec.sqlstate)) {
                continue;
            }
            co_return out;
        }

        QueryOutcome ev_ins;
        if (journal_entry_id.empty()) {
            ev_ins = co_await conn->async_exec_params(
                "INSERT INTO redownload_events "
                "(receipt_id, buyer_id, seller_id, pack_id, pack_title, download_number, fee_cents, seller_cents, platform_fee_cents, journal_entry_id) "
                "VALUES ($1::uuid, $2::uuid, $3::uuid, $4::uuid, $5, $6::integer, $7::bigint, $8::bigint, $9::bigint, NULL)",
                {
                    PgParam::text(receipt_id),
                    PgParam::text(buyer_user_id),
                    PgParam::text(seller_user_id),
                    PgParam::text(pack_id),
                    PgParam::text(pack_title),
                    PgParam::text(std::to_string(new_download_count)),
                    PgParam::text(std::to_string(fee_cents)),
                    PgParam::text(std::to_string(seller_cents)),
                    PgParam::text(std::to_string(platform_fee_cents)),
                });
        } else {
            ev_ins = co_await conn->async_exec_params(
                "INSERT INTO redownload_events "
                "(receipt_id, buyer_id, seller_id, pack_id, pack_title, download_number, fee_cents, seller_cents, platform_fee_cents, journal_entry_id) "
                "VALUES ($1::uuid, $2::uuid, $3::uuid, $4::uuid, $5, $6::integer, $7::bigint, $8::bigint, $9::bigint, $10::uuid)",
                {
                    PgParam::text(receipt_id),
                    PgParam::text(buyer_user_id),
                    PgParam::text(seller_user_id),
                    PgParam::text(pack_id),
                    PgParam::text(pack_title),
                    PgParam::text(std::to_string(new_download_count)),
                    PgParam::text(std::to_string(fee_cents)),
                    PgParam::text(std::to_string(seller_cents)),
                    PgParam::text(std::to_string(platform_fee_cents)),
                    PgParam::text(journal_entry_id),
                });
        }
        if (!ev_ins.ok) {
            if (co_await rollback_and_check_retry(ev_ins.error, ev_ins.sqlstate)) {
                continue;
            }
            co_return out;
        }

        const std::int64_t issued_at_unix = std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        const ReceiptPayload payload{
            .receipt_id = receipt_id,
            .buyer_id = buyer_user_id,
            .seller_id = seller_user_id,
            .pack_id = pack_id,
            .amount_cents = orig_amount_cents,
            .issued_at_unix = issued_at_unix,
        };
        const auto signature = sign_receipt_payload(payload, ed25519_secret_key_);

        auto commit = co_await conn->async_exec("COMMIT");
        if (!commit.ok) {
            if (co_await rollback_and_check_retry(commit.error, commit.sqlstate)) {
                continue;
            }
            co_return out;
        }

        out.status = LedgerStatus::Ok;
        out.pack_title = pack_title;
        out.download_count = new_download_count;
        out.remaining_free_downloads = remaining_free;
        out.fee_cents = fee_cents;
        out.buyer_balance_cents = *current_balance - fee_cents;
        out.seller_payable_cents = seller_cents;
        out.platform_fee_cents = platform_fee_cents;
        out.receipt = SignedReceiptToken{
            .receipt_id = receipt_id,
            .buyer_id = buyer_user_id,
            .seller_id = seller_user_id,
            .pack_id = pack_id,
            .amount_cents = orig_amount_cents,
            .issued_at_unix = issued_at_unix,
            .signature_hex = bytes_to_hex(signature),
            .public_key_hex = bytes_to_hex(ed25519_public_key_),
        };
        release_connection(std::move(conn));
        co_return out;
    }

    out.status = LedgerStatus::DatabaseError;
    out.error_message = "Exceeded SERIALIZABLE retry limit";
    co_return out;
}

asio::awaitable<SellerSalesQueryResult> LedgerDb::get_seller_sales(std::string seller_user_id) {
    SellerSalesQueryResult out{};
    if (!is_valid_uuid(seller_user_id)) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "Invalid seller_id UUID";
        co_return out;
    }

    auto conn = co_await acquire_connection();
    if (!conn) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = "Failed to connect to PostgreSQL";
        co_return out;
    }

    auto res = co_await conn->async_exec_params(
        "SELECT receipt_id, event_type, buyer_id, pack_id, pack_title, "
        "       gross_amount_cents, seller_payable_cents, platform_fee_cents, "
        "       download_count, created_at_utc "
        "FROM ( "
        "    SELECT r.receipt_id::text AS receipt_id, "
        "           'PACK_PURCHASE'::text AS event_type, "
        "           r.buyer_id::text AS buyer_id, "
        "           r.pack_id::text AS pack_id, "
        "           r.pack_title AS pack_title, "
        "           r.amount_cents AS gross_amount_cents, "
        "           ((r.amount_cents * 85) / 100) AS seller_payable_cents, "
        "           (r.amount_cents - ((r.amount_cents * 85) / 100)) AS platform_fee_cents, "
        "           r.download_count AS download_count, "
        "           TO_CHAR(r.created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') AS created_at_utc, "
        "           r.created_at AS sort_ts "
        "    FROM receipts r "
        "    WHERE r.seller_id = $1::uuid "
        "    UNION ALL "
        "    SELECT re.receipt_id::text AS receipt_id, "
        "           'REDOWNLOAD_FEE'::text AS event_type, "
        "           re.buyer_id::text AS buyer_id, "
        "           re.pack_id::text AS pack_id, "
        "           re.pack_title AS pack_title, "
        "           re.fee_cents AS gross_amount_cents, "
        "           re.seller_cents AS seller_payable_cents, "
        "           re.platform_fee_cents AS platform_fee_cents, "
        "           re.download_number AS download_count, "
        "           TO_CHAR(re.created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') AS created_at_utc, "
        "           re.created_at AS sort_ts "
        "    FROM redownload_events re "
        "    WHERE re.seller_id = $1::uuid AND re.fee_cents > 0 "
        "    UNION ALL "
        "    SELECT te.receipt_id::text AS receipt_id, "
        "           'TRAILER_FEE'::text AS event_type, "
        "           te.buyer_id::text AS buyer_id, "
        "           te.trailer_pack_id::text AS pack_id, "
        "           te.pack_title AS pack_title, "
        "           te.fee_cents AS gross_amount_cents, "
        "           te.seller_cents AS seller_payable_cents, "
        "           te.platform_fee_cents AS platform_fee_cents, "
        "           te.pull_number AS download_count, "
        "           TO_CHAR(te.created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') AS created_at_utc, "
        "           te.created_at AS sort_ts "
        "    FROM trailer_download_events te "
        "    WHERE te.seller_id = $1::uuid AND te.fee_cents > 0 "
        ") combined "
        "ORDER BY sort_ts DESC",
        {PgParam::text(seller_user_id)});

    if (!res.ok) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = res.error;
        release_connection(std::move(conn));
        co_return out;
    }

    const int n = PQntuples(res.result.get());
    out.sales.reserve(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i) {
        const auto gross = parse_i64(PQgetvalue(res.result.get(), i, 5)).value_or(0);
        const auto seller_pay = parse_i64(PQgetvalue(res.result.get(), i, 6)).value_or(0);
        const auto plat_fee = parse_i64(PQgetvalue(res.result.get(), i, 7)).value_or(0);
        const auto dl_cnt = static_cast<std::int32_t>(parse_i64(PQgetvalue(res.result.get(), i, 8)).value_or(1));

        out.total_gross_cents += gross;
        out.total_seller_payable_cents += seller_pay;
        out.sales.push_back(SellerSaleRecord{
            .receipt_id = PQgetvalue(res.result.get(), i, 0),
            .event_type = PQgetvalue(res.result.get(), i, 1),
            .buyer_id = PQgetvalue(res.result.get(), i, 2),
            .pack_id = PQgetvalue(res.result.get(), i, 3),
            .pack_title = PQgetvalue(res.result.get(), i, 4),
            .gross_amount_cents = gross,
            .seller_payable_cents = seller_pay,
            .platform_fee_cents = plat_fee,
            .download_count = dl_cnt,
            .created_at_utc = PQgetvalue(res.result.get(), i, 9),
        });
    }

    release_connection(std::move(conn));
    out.status = LedgerStatus::Ok;
    co_return out;
}

asio::awaitable<BuyerInvoicesQueryResult> LedgerDb::get_buyer_invoices(std::string buyer_user_id) {
    BuyerInvoicesQueryResult out{};
    if (!is_valid_uuid(buyer_user_id)) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "Invalid buyer_id UUID";
        co_return out;
    }

    auto conn = co_await acquire_connection();
    if (!conn) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = "Failed to connect to PostgreSQL";
        co_return out;
    }

    auto res = co_await conn->async_exec_params(
        "SELECT receipt_id, event_type, seller_id, pack_id, pack_title, "
        "       amount_cents, download_count, remaining_free_downloads, created_at_utc "
        "FROM ( "
        "    SELECT r.receipt_id::text AS receipt_id, "
        "           'PACK_PURCHASE'::text AS event_type, "
        "           r.seller_id::text AS seller_id, "
        "           r.pack_id::text AS pack_id, "
        "           r.pack_title AS pack_title, "
        "           r.amount_cents AS amount_cents, "
        "           r.download_count AS download_count, "
        "           GREATEST(0, 3 - r.download_count) AS remaining_free_downloads, "
        "           TO_CHAR(r.created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') AS created_at_utc, "
        "           r.created_at AS sort_ts "
        "    FROM receipts r "
        "    WHERE r.buyer_id = $1::uuid "
        "    UNION ALL "
        "    SELECT re.receipt_id::text AS receipt_id, "
        "           CASE WHEN re.fee_cents > 0 THEN 'REDOWNLOAD_FEE' ELSE 'REDOWNLOAD_FREE' END AS event_type, "
        "           re.seller_id::text AS seller_id, "
        "           re.pack_id::text AS pack_id, "
        "           re.pack_title AS pack_title, "
        "           re.fee_cents AS amount_cents, "
        "           re.download_number AS download_count, "
        "           GREATEST(0, 3 - re.download_number) AS remaining_free_downloads, "
        "           TO_CHAR(re.created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') AS created_at_utc, "
        "           re.created_at AS sort_ts "
        "    FROM redownload_events re "
        "    WHERE re.buyer_id = $1::uuid "
        "    UNION ALL "
        "    SELECT te.receipt_id::text AS receipt_id, "
        "           CASE WHEN te.fee_cents > 0 THEN 'TRAILER_FEE' ELSE 'TRAILER_FREE' END AS event_type, "
        "           te.seller_id::text AS seller_id, "
        "           te.trailer_pack_id::text AS pack_id, "
        "           te.pack_title AS pack_title, "
        "           te.fee_cents AS amount_cents, "
        "           te.pull_number AS download_count, "
        "           0 AS remaining_free_downloads, "
        "           TO_CHAR(te.created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') AS created_at_utc, "
        "           te.created_at AS sort_ts "
        "    FROM trailer_download_events te "
        "    WHERE te.buyer_id = $1::uuid "
        ") combined "
        "ORDER BY sort_ts DESC",
        {PgParam::text(buyer_user_id)});

    if (!res.ok) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = res.error;
        release_connection(std::move(conn));
        co_return out;
    }

    const int n = PQntuples(res.result.get());
    out.invoices.reserve(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i) {
        const auto amount = parse_i64(PQgetvalue(res.result.get(), i, 5)).value_or(0);
        const auto dl_cnt = static_cast<std::int32_t>(parse_i64(PQgetvalue(res.result.get(), i, 6)).value_or(1));
        const auto rem_free = static_cast<std::int32_t>(parse_i64(PQgetvalue(res.result.get(), i, 7)).value_or(0));

        out.total_spent_cents += amount;
        out.invoices.push_back(BuyerInvoiceRecord{
            .receipt_id = PQgetvalue(res.result.get(), i, 0),
            .event_type = PQgetvalue(res.result.get(), i, 1),
            .seller_id = PQgetvalue(res.result.get(), i, 2),
            .pack_id = PQgetvalue(res.result.get(), i, 3),
            .pack_title = PQgetvalue(res.result.get(), i, 4),
            .amount_cents = amount,
            .download_count = dl_cnt,
            .remaining_free_downloads = rem_free,
            .created_at_utc = PQgetvalue(res.result.get(), i, 8),
        });
    }

    release_connection(std::move(conn));
    out.status = LedgerStatus::Ok;
    co_return out;
}

asio::awaitable<RelayClaimResult> LedgerDb::claim_relay_reward(
    std::string receipt_id,
    std::string relay_user_id,
    std::string fx_rate_ngn) {
    RelayClaimResult out{};
    out.receipt_id = receipt_id;
    out.relay_user_id = relay_user_id;

    if (!is_valid_uuid(receipt_id) || !is_valid_uuid(relay_user_id) ||
        !is_valid_decimal_rate(fx_rate_ngn)) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "Invalid relay claim parameters";
        co_return out;
    }

    const std::string relay_wallet_code = "USER_WALLET_" + relay_user_id;

    for (int attempt = 0; attempt < kMaxSerializableRetries; ++attempt) {
        auto conn = co_await acquire_connection();
        if (!conn) {
            out.status = LedgerStatus::DatabaseError;
            out.error_message = "Failed to connect to PostgreSQL";
            co_return out;
        }

        std::string sqlstate;
        auto begin = co_await conn->async_exec("BEGIN ISOLATION LEVEL SERIALIZABLE");
        if (!begin.ok) {
            out.status = LedgerStatus::DatabaseError;
            out.error_message = begin.error;
            conn->close();
            co_return out;
        }

        const auto rollback_and_check_retry = [&](const std::string& err, const std::string& state) -> asio::awaitable<bool> {
            (void)co_await conn->async_exec("ROLLBACK");
            if (is_retryable_sqlstate(state) && attempt + 1 < kMaxSerializableRetries) {
                serializable_retry_count_.fetch_add(1, std::memory_order_relaxed);
                release_connection(std::move(conn));
                const std::uint32_t max_ms =
                    std::min<std::uint32_t>(50U, 2U * static_cast<std::uint32_t>(attempt + 1));
                const std::uint32_t delay_ms = 1U + randombytes_uniform(max_ms);
                asio::steady_timer timer(executor_);
                timer.expires_after(std::chrono::milliseconds{delay_ms});
                (void)co_await timer.async_wait(asio::as_tuple(asio::use_awaitable));
                co_return true;
            }
            out.status = LedgerStatus::DatabaseError;
            out.error_message = err;
            release_connection(std::move(conn));
            co_return false;
        };

        auto rec_sel = co_await conn->async_exec_params(
            "SELECT buyer_id::text, COALESCE(relay_user_id::text, ''), amount_cents "
            "FROM receipts WHERE receipt_id = $1::uuid FOR UPDATE",
            {PgParam::text(receipt_id)});
        if (!rec_sel.ok) {
            if (co_await rollback_and_check_retry(rec_sel.error, rec_sel.sqlstate)) {
                continue;
            }
            co_return out;
        }

        if (PQntuples(rec_sel.result.get()) == 0) {
            (void)co_await conn->async_exec("ROLLBACK");
            release_connection(std::move(conn));
            out.status = LedgerStatus::NotFound;
            out.error_message = "Receipt not found";
            co_return out;
        }

        const std::string buyer_id = PQgetvalue(rec_sel.result.get(), 0, 0);
        const std::string existing_relay_id = PQgetvalue(rec_sel.result.get(), 0, 1);
        const auto amount_cents_opt = parse_i64(PQgetvalue(rec_sel.result.get(), 0, 2));
        if (!amount_cents_opt || *amount_cents_opt <= 0) {
            (void)co_await conn->async_exec("ROLLBACK");
            release_connection(std::move(conn));
            out.status = LedgerStatus::DatabaseError;
            out.error_message = "Corrupted receipt amount";
            co_return out;
        }

        // Strict integer 3% split from platform's 15% cut (never from creator's 85%).
        const std::int64_t relay_cents = (*amount_cents_opt * 3) / 100;
        if (relay_cents <= 0) {
            (void)co_await conn->async_exec("ROLLBACK");
            release_connection(std::move(conn));
            out.status = LedgerStatus::InvalidInput;
            out.error_message = "Pack amount too small for 3% relay reward";
            co_return out;
        }

        if (relay_user_id == buyer_id) {
            (void)co_await conn->async_exec("ROLLBACK");
            release_connection(std::move(conn));
            out.status = LedgerStatus::InvalidInput;
            out.error_message = "Buyer cannot claim own relay reward";
            co_return out;
        }

        std::string helper_err;
        const auto relay_wallet_id = co_await ensure_account_id(
            *conn, relay_user_id, relay_wallet_code, "LIABILITY", helper_err, sqlstate);
        if (!relay_wallet_id) {
            if (co_await rollback_and_check_retry(helper_err, sqlstate)) {
                continue;
            }
            co_return out;
        }

        if (!existing_relay_id.empty()) {
            if (existing_relay_id != relay_user_id) {
                (void)co_await conn->async_exec("ROLLBACK");
                release_connection(std::move(conn));
                out.status = LedgerStatus::AlreadyClaimed;
                out.error_message = "Receipt already claimed by another relay node";
                co_return out;
            }

            const auto balance = co_await query_credit_balance_cents(
                *conn, *relay_wallet_id, helper_err, sqlstate);
            if (!balance) {
                if (co_await rollback_and_check_retry(helper_err, sqlstate)) {
                    continue;
                }
                co_return out;
            }

            auto commit = co_await conn->async_exec("COMMIT");
            if (!commit.ok) {
                if (co_await rollback_and_check_retry(commit.error, commit.sqlstate)) {
                    continue;
                }
                co_return out;
            }

            out.status = LedgerStatus::Ok;
            out.reward_cents = relay_cents;
            out.relay_balance_cents = *balance;
            out.idempotent_replay = true;
            release_connection(std::move(conn));
            co_return out;
        }

        const auto sys_rev_fee_id = co_await ensure_account_id(
            *conn, std::nullopt, "SYS_REV_FEE", "REVENUE", helper_err, sqlstate);
        if (!sys_rev_fee_id) {
            if (co_await rollback_and_check_retry(helper_err, sqlstate)) {
                continue;
            }
            co_return out;
        }

        auto upd = co_await conn->async_exec_params(
            "UPDATE receipts SET relay_user_id = $2::uuid WHERE receipt_id = $1::uuid",
            {PgParam::text(receipt_id), PgParam::text(relay_user_id)});
        if (!upd.ok) {
            if (co_await rollback_and_check_retry(upd.error, upd.sqlstate)) {
                continue;
            }
            co_return out;
        }

        auto je_ins = co_await conn->async_exec_params(
            "INSERT INTO journal_entries (reference_type, reference_id, fx_rate_ngn, description) "
            "VALUES ('RELAY_REWARD', $1, $2::numeric(12,4), $3) "
            "RETURNING id::text",
            {
                PgParam::text("relay:" + receipt_id),
                PgParam::text(fx_rate_ngn),
                PgParam::text("Opt-In Relay 3% reward for receipt " + receipt_id),
            });
        if (!je_ins.ok || PQntuples(je_ins.result.get()) != 1) {
            if (co_await rollback_and_check_retry(
                    je_ins.ok ? "Missing journal_entry_id" : je_ins.error, je_ins.sqlstate)) {
                continue;
            }
            co_return out;
        }

        const std::string journal_entry_id = PQgetvalue(je_ins.result.get(), 0, 0);

        // Double-entry lines:
        //   Debit  SYS_REV_FEE        (+relay_cents) [reduces platform 15% cut by 3%]
        //   Credit USER_WALLET_<relay>(-relay_cents) [non-withdrawable store credit]
        auto lines_ins = co_await conn->async_exec_params(
            "INSERT INTO ledger_lines (journal_entry_id, account_id, amount_cents) VALUES "
            "($1::uuid, $2::bigint, $3::bigint), "
            "($1::uuid, $4::bigint, $5::bigint)",
            {
                PgParam::text(journal_entry_id),
                PgParam::text(std::to_string(*sys_rev_fee_id)),
                PgParam::text(std::to_string(relay_cents)),
                PgParam::text(std::to_string(*relay_wallet_id)),
                PgParam::text(std::to_string(-relay_cents)),
            });
        if (!lines_ins.ok) {
            if (co_await rollback_and_check_retry(lines_ins.error, lines_ins.sqlstate)) {
                continue;
            }
            co_return out;
        }

        const auto balance = co_await query_credit_balance_cents(
            *conn, *relay_wallet_id, helper_err, sqlstate);
        if (!balance) {
            if (co_await rollback_and_check_retry(helper_err, sqlstate)) {
                continue;
            }
            co_return out;
        }

        auto commit = co_await conn->async_exec("COMMIT");
        if (!commit.ok) {
            if (co_await rollback_and_check_retry(commit.error, commit.sqlstate)) {
                continue;
            }
            co_return out;
        }

        out.status = LedgerStatus::Ok;
        out.reward_cents = relay_cents;
        out.relay_balance_cents = *balance;
        out.idempotent_replay = false;
        release_connection(std::move(conn));
        co_return out;
    }

    out.status = LedgerStatus::DatabaseError;
    out.error_message = "Exceeded SERIALIZABLE retry limit";
    co_return out;
}

asio::awaitable<AccountBalanceResult> LedgerDb::get_account_balance(std::string account_code) {
    AccountBalanceResult out{};
    auto conn = co_await acquire_connection();
    if (!conn) {
        out.error_message = "Failed to connect to PostgreSQL";
        co_return out;
    }

    auto res = co_await conn->async_exec_params(
        "SELECT COALESCE(SUM(ll.amount_cents), 0) "
        "FROM accounts a "
        "LEFT JOIN ledger_lines ll ON ll.account_id = a.id "
        "WHERE a.code = $1",
        {PgParam::text(account_code)});

    if (!res.ok || PQntuples(res.result.get()) != 1) {
        out.error_message = res.ok ? "Account balance query returned no rows" : res.error;
        release_connection(std::move(conn));
        co_return out;
    }

    const auto parsed = parse_i64(PQgetvalue(res.result.get(), 0, 0));
    release_connection(std::move(conn));
    if (!parsed) {
        out.error_message = "Failed to parse balance sum";
        co_return out;
    }

    out.ok = true;
    out.raw_sum_cents = *parsed;
    out.debit_balance_cents = *parsed;
    out.credit_balance_cents = -(*parsed);
    co_return out;
}

asio::awaitable<AccountBalanceResult> LedgerDb::get_relay_earnings(std::string user_id) {
    AccountBalanceResult out{};
    auto conn = co_await acquire_connection();
    if (!conn) {
        out.error_message = "Failed to connect to PostgreSQL";
        co_return out;
    }

    auto res = co_await conn->async_exec_params(
        "SELECT COALESCE(SUM(-ll.amount_cents), 0) "
        "FROM ledger_lines ll "
        "JOIN journal_entries je ON je.id = ll.journal_entry_id "
        "JOIN accounts a ON a.id = ll.account_id "
        "WHERE a.code = $1 AND je.reference_type = 'RELAY_REWARD'",
        {PgParam::text("USER_WALLET_" + user_id)});

    if (!res.ok || PQntuples(res.result.get()) != 1) {
        out.error_message = res.ok ? "Relay earnings query returned no rows" : res.error;
        release_connection(std::move(conn));
        co_return out;
    }

    const auto parsed = parse_i64(PQgetvalue(res.result.get(), 0, 0));
    release_connection(std::move(conn));
    if (!parsed) {
        out.error_message = "Failed to parse relay earnings sum";
        co_return out;
    }

    out.ok = true;
    out.credit_balance_cents = *parsed;
    out.raw_sum_cents = -(*parsed);
    out.debit_balance_cents = -(*parsed);
    co_return out;
}

asio::awaitable<LedgerAuditSummary> LedgerDb::audit_global_ledger() {
    LedgerAuditSummary out{};
    auto conn = co_await acquire_connection();
    if (!conn) {
        out.error_message = "Failed to connect to PostgreSQL";
        co_return out;
    }

    auto res = co_await conn->async_exec(
        "SELECT "
        "  COALESCE((SELECT SUM(amount_cents) FROM ledger_lines), 0), "
        "  (SELECT COUNT(*) FROM ("
        "     SELECT journal_entry_id FROM ledger_lines "
        "     GROUP BY journal_entry_id HAVING SUM(amount_cents) <> 0"
        "  ) unbalanced)");

    if (!res.ok || PQntuples(res.result.get()) != 1) {
        out.error_message = res.ok ? "Ledger audit returned no rows" : res.error;
        release_connection(std::move(conn));
        co_return out;
    }

    const auto global_sum = parse_i64(PQgetvalue(res.result.get(), 0, 0));
    const auto unbalanced = parse_i64(PQgetvalue(res.result.get(), 0, 1));
    release_connection(std::move(conn));

    if (!global_sum || !unbalanced) {
        out.error_message = "Failed to parse ledger audit metrics";
        co_return out;
    }

    out.ok = true;
    out.global_sum_cents = *global_sum;
    out.unbalanced_journal_count = *unbalanced;
    co_return out;
}

asio::awaitable<PublishPackResult> LedgerDb::publish_pack_listing(PublishPackInput input) {
    PublishPackResult out{};
    out.pack_id = input.pack_id;
    out.is_trailer = input.is_trailer;
    out.trailer_pack_id = input.trailer_pack_id;

    const std::string media_type = normalize_media_type(input.media_type);
    out.media_type = media_type;

    if (!is_valid_uuid(input.pack_id) || !is_valid_uuid(input.seller_id) ||
        input.title.empty() || input.title.size() > 256U) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "Invalid pack_id, seller_id, or title";
        co_return out;
    }
    if (media_type != "MUSIC" && media_type != "MOVIE") {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "media_type must be MUSIC or MOVIE";
        co_return out;
    }
    if (input.cover_art_b64.size() > 131072U) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "cover_art_b64 exceeds 128 KiB limit";
        co_return out;
    }
    if (input.price_cents < 0 || (!input.is_trailer && input.price_cents <= 0)) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = input.is_trailer
            ? "Trailer price_cents cannot be negative"
            : "Main pack price_cents must be greater than 0";
        co_return out;
    }

    if (media_type == "MOVIE" && !input.is_trailer) {
        if (!is_valid_uuid(input.trailer_pack_id) || input.trailer_pack_id == input.pack_id) {
            out.status = LedgerStatus::InvalidInput;
            out.error_message = "MOVIE listings require a trailer (is_trailer=true) and valid trailer_pack_id";
            co_return out;
        }
    }
    if (!input.series_id.empty() && !is_valid_uuid(input.series_id)) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "series_id must be a valid UUID when provided";
        co_return out;
    }
    if (input.episode_number < 0) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "episode_number cannot be negative";
        co_return out;
    }

    std::vector<std::string> clean_tags;
    std::string tag_err;
    if (!sanitize_and_validate_tags(input.tags, clean_tags, tag_err, !input.is_trailer)) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = tag_err;
        co_return out;
    }
    const std::string pg_tags_literal = format_pg_text_array(clean_tags);

    auto conn = co_await acquire_connection();
    if (!conn) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = "Failed to connect to PostgreSQL";
        co_return out;
    }

    auto begin = co_await conn->async_exec("BEGIN");
    if (!begin.ok) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = begin.error;
        conn->close();
        co_return out;
    }

    {
        auto usr_chk = co_await conn->async_exec_params(
            "SELECT 1 FROM users WHERE id = $1::uuid",
            {PgParam::text(input.seller_id)});
        if (!usr_chk.ok) {
            (void)co_await conn->async_exec("ROLLBACK");
            release_connection(std::move(conn));
            out.status = LedgerStatus::DatabaseError;
            out.error_message = usr_chk.error;
            co_return out;
        }
        if (PQntuples(usr_chk.result.get()) == 0) {
            (void)co_await conn->async_exec("ROLLBACK");
            release_connection(std::move(conn));
            out.status = LedgerStatus::SessionInvalidated;
            out.error_message = "user_not_found";
            co_return out;
        }
    }

    if (!input.is_trailer && is_valid_uuid(input.trailer_pack_id)) {
        if (input.has_inline_trailer) {
            const std::string tr_title = input.trailer_title.empty()
                ? (input.title + (media_type == "MOVIE" ? " (Trailer)" : " (30s Preview)"))
                : input.trailer_title;
            auto tr_ins = co_await conn->async_exec_params(
                "INSERT INTO pack_listings "
                "(pack_id, seller_id, title, artist, media_type, is_trailer, trailer_pack_id, price_cents, cover_art_b64, tags) "
                "VALUES ($1::uuid, $2::uuid, $3, $4, $5, TRUE, NULL, 0, $6, $7::text[]) "
                "ON CONFLICT (pack_id) DO UPDATE SET "
                "seller_id = EXCLUDED.seller_id, title = EXCLUDED.title, artist = EXCLUDED.artist, "
                "media_type = EXCLUDED.media_type, is_trailer = TRUE, trailer_pack_id = NULL, price_cents = 0, "
                "cover_art_b64 = EXCLUDED.cover_art_b64, tags = EXCLUDED.tags, updated_at = NOW()",
                {
                    PgParam::text(input.trailer_pack_id),
                    PgParam::text(input.seller_id),
                    PgParam::text(tr_title),
                    PgParam::text(input.artist),
                    PgParam::text(media_type),
                    PgParam::text(input.cover_art_b64),
                    PgParam::text(pg_tags_literal),
                });
            if (!tr_ins.ok) {
                (void)co_await conn->async_exec("ROLLBACK");
                release_connection(std::move(conn));
                out.status = LedgerStatus::DatabaseError;
                out.error_message = tr_ins.error;
                co_return out;
            }
        } else if (media_type == "MOVIE") {
            auto tr_chk = co_await conn->async_exec_params(
                "SELECT 1 FROM pack_listings "
                "WHERE pack_id = $1::uuid AND seller_id = $2::uuid AND is_trailer = TRUE",
                {PgParam::text(input.trailer_pack_id), PgParam::text(input.seller_id)});
            if (!tr_chk.ok) {
                (void)co_await conn->async_exec("ROLLBACK");
                release_connection(std::move(conn));
                out.status = LedgerStatus::DatabaseError;
                out.error_message = tr_chk.error;
                co_return out;
            }
            if (PQntuples(tr_chk.result.get()) == 0) {
                (void)co_await conn->async_exec("ROLLBACK");
                release_connection(std::move(conn));
                out.status = LedgerStatus::InvalidInput;
                out.error_message = "MOVIE listings require a trailer (is_trailer=true) and valid trailer_pack_id";
                co_return out;
            }
        }
    }

    std::string resolved_series_title;
    if (!input.series_id.empty() && !input.is_trailer) {
        auto ser_chk = co_await conn->async_exec_params(
            "SELECT creator_id::text, title FROM series WHERE id = $1::uuid",
            {PgParam::text(input.series_id)});
        if (!ser_chk.ok) {
            (void)co_await conn->async_exec("ROLLBACK");
            release_connection(std::move(conn));
            out.status = LedgerStatus::DatabaseError;
            out.error_message = ser_chk.error;
            co_return out;
        }
        if (PQntuples(ser_chk.result.get()) == 0) {
            (void)co_await conn->async_exec("ROLLBACK");
            release_connection(std::move(conn));
            out.status = LedgerStatus::InvalidInput;
            out.error_message = "Referenced series_id does not exist";
            co_return out;
        }
        const std::string ser_creator = PQgetvalue(ser_chk.result.get(), 0, 0);
        if (ser_creator != input.seller_id) {
            (void)co_await conn->async_exec("ROLLBACK");
            release_connection(std::move(conn));
            out.status = LedgerStatus::InvalidInput;
            out.error_message = "Only the series creator can publish episodes to this series";
            co_return out;
        }
        resolved_series_title = PQgetvalue(ser_chk.result.get(), 0, 1);
    }

    QueryOutcome up;
    const PgParam series_param = (!input.series_id.empty() && !input.is_trailer)
        ? PgParam::text(input.series_id)
        : PgParam::null_val();
    const PgParam episode_param = (!input.series_id.empty() && !input.is_trailer && input.episode_number > 0)
        ? PgParam::text(std::to_string(input.episode_number))
        : PgParam::null_val();
    std::vector<std::string> clean_tracks;
    if (!input.track_names.empty()) {
        clean_tracks.reserve(std::min<std::size_t>(input.track_names.size(), 200U));
        for (std::size_t idx = 0; idx < input.track_names.size() && idx < 200U; ++idx) {
            if (!input.track_names[idx].empty()) {
                clean_tracks.push_back(input.track_names[idx]);
            }
        }
    }
    const std::string pg_tracks_literal = format_pg_text_array(clean_tracks);
    const std::uint32_t effective_file_count = input.file_count > 0U
        ? input.file_count
        : (!clean_tracks.empty() ? static_cast<std::uint32_t>(clean_tracks.size()) : 1U);

    if (is_valid_uuid(input.trailer_pack_id) && !input.is_trailer) {
        up = co_await conn->async_exec_params(
            "INSERT INTO pack_listings "
            "(pack_id, seller_id, title, artist, media_type, is_trailer, trailer_pack_id, price_cents, cover_art_b64, tags, series_id, episode_number, "
            " description, preview_track_rel_path, file_name, file_count, track_names, is_mounted) "
            "VALUES ($1::uuid, $2::uuid, $3, $4, $5, $6::boolean, $7::uuid, $8::bigint, $9, $10::text[], $11::uuid, $12::integer, "
            " $13, $14, $15, $16::integer, $17::text[], TRUE) "
            "ON CONFLICT (pack_id) DO UPDATE SET "
            "seller_id = EXCLUDED.seller_id, title = EXCLUDED.title, artist = EXCLUDED.artist, "
            "media_type = EXCLUDED.media_type, is_trailer = EXCLUDED.is_trailer, "
            "trailer_pack_id = EXCLUDED.trailer_pack_id, price_cents = EXCLUDED.price_cents, "
            "cover_art_b64 = EXCLUDED.cover_art_b64, tags = EXCLUDED.tags, "
            "series_id = EXCLUDED.series_id, episode_number = EXCLUDED.episode_number, "
            "description = EXCLUDED.description, preview_track_rel_path = EXCLUDED.preview_track_rel_path, "
            "file_name = EXCLUDED.file_name, file_count = EXCLUDED.file_count, "
            "track_names = EXCLUDED.track_names, is_mounted = TRUE, updated_at = NOW()",
            {
                PgParam::text(input.pack_id),
                PgParam::text(input.seller_id),
                PgParam::text(input.title),
                PgParam::text(input.artist),
                PgParam::text(media_type),
                PgParam::text(input.is_trailer ? "true" : "false"),
                PgParam::text(input.trailer_pack_id),
                PgParam::text(std::to_string(input.price_cents)),
                PgParam::text(input.cover_art_b64),
                PgParam::text(pg_tags_literal),
                series_param,
                episode_param,
                PgParam::text(input.description),
                PgParam::text(input.preview_track_rel_path),
                PgParam::text(input.file_name),
                PgParam::text(std::to_string(effective_file_count)),
                PgParam::text(pg_tracks_literal),
            });
    } else {
        up = co_await conn->async_exec_params(
            "INSERT INTO pack_listings "
            "(pack_id, seller_id, title, artist, media_type, is_trailer, trailer_pack_id, price_cents, cover_art_b64, tags, series_id, episode_number, "
            " description, preview_track_rel_path, file_name, file_count, track_names, is_mounted) "
            "VALUES ($1::uuid, $2::uuid, $3, $4, $5, $6::boolean, NULL, $7::bigint, $8, $9::text[], $10::uuid, $11::integer, "
            " $12, $13, $14, $15::integer, $16::text[], TRUE) "
            "ON CONFLICT (pack_id) DO UPDATE SET "
            "seller_id = EXCLUDED.seller_id, title = EXCLUDED.title, artist = EXCLUDED.artist, "
            "media_type = EXCLUDED.media_type, is_trailer = EXCLUDED.is_trailer, "
            "trailer_pack_id = NULL, price_cents = EXCLUDED.price_cents, "
            "cover_art_b64 = EXCLUDED.cover_art_b64, tags = EXCLUDED.tags, "
            "series_id = EXCLUDED.series_id, episode_number = EXCLUDED.episode_number, "
            "description = EXCLUDED.description, preview_track_rel_path = EXCLUDED.preview_track_rel_path, "
            "file_name = EXCLUDED.file_name, file_count = EXCLUDED.file_count, "
            "track_names = EXCLUDED.track_names, is_mounted = TRUE, updated_at = NOW()",
            {
                PgParam::text(input.pack_id),
                PgParam::text(input.seller_id),
                PgParam::text(input.title),
                PgParam::text(input.artist),
                PgParam::text(media_type),
                PgParam::text(input.is_trailer ? "true" : "false"),
                PgParam::text(std::to_string(input.is_trailer ? 0 : input.price_cents)),
                PgParam::text(input.cover_art_b64),
                PgParam::text(pg_tags_literal),
                series_param,
                episode_param,
                PgParam::text(input.description),
                PgParam::text(input.preview_track_rel_path),
                PgParam::text(input.file_name),
                PgParam::text(std::to_string(effective_file_count)),
                PgParam::text(pg_tracks_literal),
            });
    }

    if (!up.ok) {
        (void)co_await conn->async_exec("ROLLBACK");
        release_connection(std::move(conn));
        out.status = LedgerStatus::DatabaseError;
        out.error_message = up.error;
        co_return out;
    }

    std::int32_t notifications_sent = 0;
    if (!input.is_trailer && !input.series_id.empty()) {
        const std::string drop_msg = "New drop in " + resolved_series_title + ": " + input.title;
        auto notif_ins = co_await conn->async_exec_params(
            "INSERT INTO notifications (user_id, series_id, pack_id, message, is_read) "
            "SELECT sf.user_id, $1::uuid, $2::uuid, $3, FALSE "
            "FROM series_followers sf "
            "WHERE sf.series_id = $1::uuid "
            "  AND NOT EXISTS ("
            "      SELECT 1 FROM notifications n "
            "      WHERE n.user_id = sf.user_id AND n.series_id = $1::uuid AND n.pack_id = $2::uuid"
            "  )",
            {
                PgParam::text(input.series_id),
                PgParam::text(input.pack_id),
                PgParam::text(drop_msg),
            });
        if (!notif_ins.ok) {
            (void)co_await conn->async_exec("ROLLBACK");
            release_connection(std::move(conn));
            out.status = LedgerStatus::DatabaseError;
            out.error_message = notif_ins.error;
            co_return out;
        }
        const char* affected = PQcmdTuples(notif_ins.result.get());
        if (affected != nullptr && *affected != '\0') {
            notifications_sent = static_cast<std::int32_t>(parse_i64(affected).value_or(0));
        }
    }

    if (!input.is_trailer) {
        auto ent_ins = co_await conn->async_exec_params(
            "INSERT INTO user_library_entitlements (user_id, pack_id, seller_id, pack_title, source, archived_at, updated_at) "
            "VALUES ($1::uuid, $2::uuid, $1::uuid, $3, 'creator', NULL, NOW()) "
            "ON CONFLICT (user_id, pack_id) DO UPDATE SET "
            "seller_id = EXCLUDED.seller_id, "
            "pack_title = EXCLUDED.pack_title, "
            "source = 'creator', "
            "archived_at = NULL, "
            "updated_at = NOW()",
            {
                PgParam::text(input.seller_id),
                PgParam::text(input.pack_id),
                PgParam::text(input.title),
            });
        if (!ent_ins.ok) {
            (void)co_await conn->async_exec("ROLLBACK");
            release_connection(std::move(conn));
            out.status = LedgerStatus::DatabaseError;
            out.error_message = ent_ins.error;
            co_return out;
        }
    }

    auto commit = co_await conn->async_exec("COMMIT");
    if (!commit.ok) {
        (void)co_await conn->async_exec("ROLLBACK");
        release_connection(std::move(conn));
        out.status = LedgerStatus::DatabaseError;
        out.error_message = commit.error;
        co_return out;
    }

    release_connection(std::move(conn));
    out.tags = std::move(clean_tags);
    out.series_id = (!input.is_trailer) ? input.series_id : std::string{};
    out.episode_number = (!input.is_trailer && !input.series_id.empty()) ? input.episode_number : 0;
    out.notifications_sent = notifications_sent;
    out.status = LedgerStatus::Ok;
    co_return out;
}

asio::awaitable<std::optional<std::string>> LedgerDb::get_pack_seller_id(std::string pack_id) {
    if (!is_valid_uuid(pack_id)) {
        co_return std::nullopt;
    }
    auto conn = co_await acquire_connection();
    if (!conn) {
        co_return std::nullopt;
    }
    auto res = co_await conn->async_exec_params(
        "SELECT seller_id::text FROM pack_listings WHERE pack_id = $1::uuid",
        {PgParam::text(pack_id)});
    release_connection(std::move(conn));
    if (!res.ok || PQntuples(res.result.get()) == 0) {
        co_return std::nullopt;
    }
    const char* val = PQgetvalue(res.result.get(), 0, 0);
    if (val == nullptr || *val == '\0') {
        co_return std::nullopt;
    }
    co_return std::string(val);
}

asio::awaitable<TrailerPullResult> LedgerDb::pull_trailer(
    std::string buyer_user_id,
    std::string seller_user_id,
    std::string trailer_pack_id,
    std::string fx_rate_ngn,
    std::string pack_title) {
    TrailerPullResult out{};
    out.pack_title = pack_title;
    if (!is_valid_uuid(buyer_user_id) || !is_valid_uuid(seller_user_id) ||
        !is_valid_uuid(trailer_pack_id) || buyer_user_id == seller_user_id ||
        !is_valid_decimal_rate(fx_rate_ngn)) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "Invalid trailer pull parameters";
        co_return out;
    }

    const std::string buyer_wallet_code = "USER_WALLET_" + buyer_user_id;
    const std::string seller_payable_code = "CREATOR_PAYABLE_" + seller_user_id;

    for (int attempt = 0; attempt < kMaxSerializableRetries; ++attempt) {
        auto conn = co_await acquire_connection();
        if (!conn) {
            out.status = LedgerStatus::DatabaseError;
            out.error_message = "Failed to connect to PostgreSQL";
            co_return out;
        }

        std::string sqlstate;
        auto begin = co_await conn->async_exec("BEGIN ISOLATION LEVEL SERIALIZABLE");
        if (!begin.ok) {
            out.status = LedgerStatus::DatabaseError;
            out.error_message = begin.error;
            conn->close();
            co_return out;
        }

        const auto rollback_and_check_retry = [&](const std::string& err, const std::string& state) -> asio::awaitable<bool> {
            (void)co_await conn->async_exec("ROLLBACK");
            if (is_retryable_sqlstate(state) && attempt + 1 < kMaxSerializableRetries) {
                serializable_retry_count_.fetch_add(1, std::memory_order_relaxed);
                release_connection(std::move(conn));
                const std::uint32_t max_ms =
                    std::min<std::uint32_t>(50U, 2U * static_cast<std::uint32_t>(attempt + 1));
                const std::uint32_t delay_ms = 1U + randombytes_uniform(max_ms);
                asio::steady_timer timer(executor_);
                timer.expires_after(std::chrono::milliseconds{delay_ms});
                (void)co_await timer.async_wait(asio::as_tuple(asio::use_awaitable));
                co_return true;
            }
            out.status = LedgerStatus::DatabaseError;
            out.error_message = err;
            release_connection(std::move(conn));
            co_return false;
        };

        auto dl_sel = co_await conn->async_exec_params(
            "SELECT download_count FROM trailer_downloads "
            "WHERE buyer_id = $1::uuid AND trailer_pack_id = $2::uuid FOR UPDATE",
            {PgParam::text(buyer_user_id), PgParam::text(trailer_pack_id)});
        if (!dl_sel.ok) {
            if (co_await rollback_and_check_retry(dl_sel.error, dl_sel.sqlstate)) {
                continue;
            }
            co_return out;
        }

        std::int32_t pull_number = 1;
        const bool existing_row = (PQntuples(dl_sel.result.get()) > 0);
        if (existing_row) {
            const auto cur_cnt = parse_i64(PQgetvalue(dl_sel.result.get(), 0, 0));
            if (!cur_cnt || *cur_cnt < 1) {
                (void)co_await conn->async_exec("ROLLBACK");
                release_connection(std::move(conn));
                out.status = LedgerStatus::DatabaseError;
                out.error_message = "Corrupted trailer_downloads record";
                co_return out;
            }
            pull_number = static_cast<std::int32_t>(*cur_cnt + 1LL);
        }

        std::int64_t fee_cents = 0;
        std::int64_t seller_cents = 0;
        std::int64_t platform_fee_cents = 0;
        std::int64_t buyer_balance_after = 0;
        std::string journal_entry_id;
        std::string helper_err;

        if (!existing_row) {
            // 1st trailer pull per user is free (0 cents). Do not require positive wallet balance.
            auto bal_sel = co_await conn->async_exec_params(
                "SELECT COALESCE(-SUM(ll.amount_cents), 0) "
                "FROM accounts a LEFT JOIN ledger_lines ll ON ll.account_id = a.id "
                "WHERE a.code = $1",
                {PgParam::text(buyer_wallet_code)});
            if (!bal_sel.ok) {
                if (co_await rollback_and_check_retry(bal_sel.error, bal_sel.sqlstate)) {
                    continue;
                }
                co_return out;
            }
            if (PQntuples(bal_sel.result.get()) == 1) {
                buyer_balance_after = parse_i64(PQgetvalue(bal_sel.result.get(), 0, 0)).value_or(0);
            }

            auto ins_dl = co_await conn->async_exec_params(
                "INSERT INTO trailer_downloads (buyer_id, trailer_pack_id, seller_id, download_count) "
                "VALUES ($1::uuid, $2::uuid, $3::uuid, 1)",
                {PgParam::text(buyer_user_id), PgParam::text(trailer_pack_id), PgParam::text(seller_user_id)});
            if (!ins_dl.ok) {
                if (co_await rollback_and_check_retry(ins_dl.error, ins_dl.sqlstate)) {
                    continue;
                }
                co_return out;
            }
        } else {
            // Subsequent trailer re-download: flat $0.10 (10 cents) split 85/15 (8 Seller / 2 SYS_REV_FEE).
            fee_cents = 10;
            seller_cents = (fee_cents * 85LL) / 100LL; // 8
            platform_fee_cents = fee_cents - seller_cents; // 2

            const auto buyer_wallet_id = co_await ensure_account_id(
                *conn, buyer_user_id, buyer_wallet_code, "LIABILITY", helper_err, sqlstate);
            if (!buyer_wallet_id) {
                if (co_await rollback_and_check_retry(helper_err, sqlstate)) {
                    continue;
                }
                co_return out;
            }

            const auto current_balance = co_await query_credit_balance_cents(
                *conn, *buyer_wallet_id, helper_err, sqlstate);
            if (!current_balance) {
                if (co_await rollback_and_check_retry(helper_err, sqlstate)) {
                    continue;
                }
                co_return out;
            }

            if (*current_balance < fee_cents) {
                (void)co_await conn->async_exec("ROLLBACK");
                release_connection(std::move(conn));
                out.status = LedgerStatus::InsufficientFunds;
                out.error_message = "Insufficient wallet balance for $0.10 trailer re-download fee";
                out.buyer_balance_cents = *current_balance;
                co_return out;
            }

            const auto seller_payable_id = co_await ensure_account_id(
                *conn, seller_user_id, seller_payable_code, "LIABILITY", helper_err, sqlstate);
            if (!seller_payable_id) {
                if (co_await rollback_and_check_retry(helper_err, sqlstate)) {
                    continue;
                }
                co_return out;
            }

            const auto sys_rev_fee_id = co_await ensure_account_id(
                *conn, std::nullopt, "SYS_REV_FEE", "REVENUE", helper_err, sqlstate);
            if (!sys_rev_fee_id) {
                if (co_await rollback_and_check_retry(helper_err, sqlstate)) {
                    continue;
                }
                co_return out;
            }

            const std::string ref_id =
                "trailer:" + buyer_user_id + ":" + trailer_pack_id + ":" + std::to_string(pull_number);
            auto je_ins = co_await conn->async_exec_params(
                "INSERT INTO journal_entries (reference_type, reference_id, fx_rate_ngn, description) "
                "VALUES ('TRAILER_FEE', $1, $2::numeric(12,4), $3) "
                "RETURNING id::text",
                {
                    PgParam::text(ref_id),
                    PgParam::text(fx_rate_ngn),
                    PgParam::text("Trailer re-download #" + std::to_string(pull_number) + " for " + trailer_pack_id),
                });
            if (!je_ins.ok || PQntuples(je_ins.result.get()) != 1) {
                if (co_await rollback_and_check_retry(
                        je_ins.ok ? "Missing journal_entry_id" : je_ins.error, je_ins.sqlstate)) {
                    continue;
                }
                co_return out;
            }

            journal_entry_id = PQgetvalue(je_ins.result.get(), 0, 0);

            auto lines_ins = co_await conn->async_exec_params(
                "INSERT INTO ledger_lines (journal_entry_id, account_id, amount_cents) VALUES "
                "($1::uuid, $2::bigint, $3::bigint), "
                "($1::uuid, $4::bigint, $5::bigint), "
                "($1::uuid, $6::bigint, $7::bigint)",
                {
                    PgParam::text(journal_entry_id),
                    PgParam::text(std::to_string(*buyer_wallet_id)),
                    PgParam::text(std::to_string(fee_cents)),
                    PgParam::text(std::to_string(*seller_payable_id)),
                    PgParam::text(std::to_string(-seller_cents)),
                    PgParam::text(std::to_string(*sys_rev_fee_id)),
                    PgParam::text(std::to_string(-platform_fee_cents)),
                });
            if (!lines_ins.ok) {
                if (co_await rollback_and_check_retry(lines_ins.error, lines_ins.sqlstate)) {
                    continue;
                }
                co_return out;
            }

            auto upd_dl = co_await conn->async_exec_params(
                "UPDATE trailer_downloads SET download_count = $3::integer, last_pulled_at = NOW() "
                "WHERE buyer_id = $1::uuid AND trailer_pack_id = $2::uuid",
                {
                    PgParam::text(buyer_user_id),
                    PgParam::text(trailer_pack_id),
                    PgParam::text(std::to_string(pull_number)),
                });
            if (!upd_dl.ok) {
                if (co_await rollback_and_check_retry(upd_dl.error, upd_dl.sqlstate)) {
                    continue;
                }
                co_return out;
            }

            buyer_balance_after = *current_balance - fee_cents;
        }

        const std::string receipt_id = generate_uuid_v4();
        const std::int64_t issued_at_unix = std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        const ReceiptPayload payload{
            .receipt_id = receipt_id,
            .buyer_id = buyer_user_id,
            .seller_id = seller_user_id,
            .pack_id = trailer_pack_id,
            .amount_cents = fee_cents,
            .issued_at_unix = issued_at_unix,
        };
        const auto signature = sign_receipt_payload(payload, ed25519_secret_key_);

        QueryOutcome ev_ins;
        if (journal_entry_id.empty()) {
            ev_ins = co_await conn->async_exec_params(
                "INSERT INTO trailer_download_events "
                "(receipt_id, buyer_id, seller_id, trailer_pack_id, pack_title, pull_number, fee_cents, seller_cents, platform_fee_cents, journal_entry_id) "
                "VALUES ($1::uuid, $2::uuid, $3::uuid, $4::uuid, $5, $6::integer, $7::bigint, $8::bigint, $9::bigint, NULL)",
                {
                    PgParam::text(receipt_id),
                    PgParam::text(buyer_user_id),
                    PgParam::text(seller_user_id),
                    PgParam::text(trailer_pack_id),
                    PgParam::text(pack_title),
                    PgParam::text(std::to_string(pull_number)),
                    PgParam::text(std::to_string(fee_cents)),
                    PgParam::text(std::to_string(seller_cents)),
                    PgParam::text(std::to_string(platform_fee_cents)),
                });
        } else {
            ev_ins = co_await conn->async_exec_params(
                "INSERT INTO trailer_download_events "
                "(receipt_id, buyer_id, seller_id, trailer_pack_id, pack_title, pull_number, fee_cents, seller_cents, platform_fee_cents, journal_entry_id) "
                "VALUES ($1::uuid, $2::uuid, $3::uuid, $4::uuid, $5, $6::integer, $7::bigint, $8::bigint, $9::bigint, $10::uuid)",
                {
                    PgParam::text(receipt_id),
                    PgParam::text(buyer_user_id),
                    PgParam::text(seller_user_id),
                    PgParam::text(trailer_pack_id),
                    PgParam::text(pack_title),
                    PgParam::text(std::to_string(pull_number)),
                    PgParam::text(std::to_string(fee_cents)),
                    PgParam::text(std::to_string(seller_cents)),
                    PgParam::text(std::to_string(platform_fee_cents)),
                    PgParam::text(journal_entry_id),
                });
        }
        if (!ev_ins.ok) {
            if (co_await rollback_and_check_retry(ev_ins.error, ev_ins.sqlstate)) {
                continue;
            }
            co_return out;
        }

        auto commit = co_await conn->async_exec("COMMIT");
        if (!commit.ok) {
            if (co_await rollback_and_check_retry(commit.error, commit.sqlstate)) {
                continue;
            }
            co_return out;
        }

        out.status = LedgerStatus::Ok;
        out.pull_count = pull_number;
        out.fee_cents = fee_cents;
        out.buyer_balance_cents = buyer_balance_after;
        out.seller_payable_cents = seller_cents;
        out.platform_fee_cents = platform_fee_cents;
        out.receipt = SignedReceiptToken{
            .receipt_id = receipt_id,
            .buyer_id = buyer_user_id,
            .seller_id = seller_user_id,
            .pack_id = trailer_pack_id,
            .amount_cents = fee_cents,
            .issued_at_unix = issued_at_unix,
            .signature_hex = bytes_to_hex(signature),
            .public_key_hex = bytes_to_hex(ed25519_public_key_),
        };
        release_connection(std::move(conn));
        co_return out;
    }

    out.status = LedgerStatus::DatabaseError;
    out.error_message = "Exceeded SERIALIZABLE retry limit";
    co_return out;
}

namespace {

std::optional<double> parse_f64(std::string_view text) noexcept {
    if (text.empty()) {
        return std::nullopt;
    }
    double val = 0.0;
    const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), val);
    if (ec != std::errc{} || ptr != text.data() + text.size()) {
        return std::nullopt;
    }
    return val;
}

std::string pg_cell_str(PGresult* res, int row, int col) {
    if (res == nullptr || PQgetisnull(res, row, col) != 0) {
        return {};
    }
    const char* raw = PQgetvalue(res, row, col);
    return raw ? std::string(raw) : std::string{};
}

} // namespace

asio::awaitable<LoadedBansResult> LedgerDb::load_active_bans() {
    LoadedBansResult out{};
    auto conn = co_await acquire_connection();
    if (!conn) {
        out.error_message = "Failed to connect to PostgreSQL";
        co_return out;
    }

    const auto ip_q = co_await conn->async_exec(
        "SELECT host(network) || '/' || masklen(network), reason, "
        "COALESCE(EXTRACT(EPOCH FROM expires_at)::BIGINT, 0) "
        "FROM ip_bans "
        "WHERE active = TRUE AND (expires_at IS NULL OR expires_at > NOW())");
    if (!ip_q.ok) {
        out.error_message = ip_q.error;
        co_return out;
    }
    const int ip_rows = PQntuples(ip_q.result.get());
    out.ip_bans.reserve(static_cast<std::size_t>(ip_rows));
    for (int i = 0; i < ip_rows; ++i) {
        const auto exp_opt = parse_i64(pg_cell_str(ip_q.result.get(), i, 2));
        out.ip_bans.push_back(IpBanEntry{
            .network = pg_cell_str(ip_q.result.get(), i, 0),
            .reason = pg_cell_str(ip_q.result.get(), i, 1),
            .expires_at_unix = exp_opt.value_or(0),
            .active = true,
        });
    }

    const auto user_q = co_await conn->async_exec(
        "SELECT user_id::text, reason, "
        "COALESCE(EXTRACT(EPOCH FROM expires_at)::BIGINT, 0) "
        "FROM user_bans "
        "WHERE active = TRUE AND (expires_at IS NULL OR expires_at > NOW())");
    if (!user_q.ok) {
        out.error_message = user_q.error;
        co_return out;
    }
    const int user_rows = PQntuples(user_q.result.get());
    out.user_bans.reserve(static_cast<std::size_t>(user_rows));
    for (int i = 0; i < user_rows; ++i) {
        const auto exp_opt = parse_i64(pg_cell_str(user_q.result.get(), i, 2));
        out.user_bans.push_back(UserBanEntry{
            .user_id = pg_cell_str(user_q.result.get(), i, 0),
            .reason = pg_cell_str(user_q.result.get(), i, 1),
            .expires_at_unix = exp_opt.value_or(0),
            .active = true,
        });
    }

    out.ok = true;
    release_connection(std::move(conn));
    co_return out;
}

asio::awaitable<BanMutationResult> LedgerDb::ban_user(
    std::string user_id,
    std::string reason,
    std::int64_t duration_seconds) {
    BanMutationResult out{};
    if (!is_valid_uuid(user_id)) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "user_id must be a valid UUID";
        co_return out;
    }

    auto conn = co_await acquire_connection();
    if (!conn) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = "Failed to connect to PostgreSQL";
        co_return out;
    }

    QueryOutcome q;
    if (duration_seconds > 0) {
        q = co_await conn->async_exec_params(
            "INSERT INTO user_bans (user_id, reason, expires_at, active, created_at, updated_at) "
            "VALUES ($1::uuid, $2, NOW() + ($3::bigint * INTERVAL '1 second'), TRUE, NOW(), NOW()) "
            "ON CONFLICT (user_id) DO UPDATE "
            "SET reason = EXCLUDED.reason, expires_at = EXCLUDED.expires_at, active = TRUE, updated_at = NOW() "
            "RETURNING COALESCE(EXTRACT(EPOCH FROM expires_at)::BIGINT, 0)",
            {
                PgParam::text(user_id),
                PgParam::text(reason),
                PgParam::text(std::to_string(duration_seconds)),
            });
    } else {
        q = co_await conn->async_exec_params(
            "INSERT INTO user_bans (user_id, reason, expires_at, active, created_at, updated_at) "
            "VALUES ($1::uuid, $2, NULL, TRUE, NOW(), NOW()) "
            "ON CONFLICT (user_id) DO UPDATE "
            "SET reason = EXCLUDED.reason, expires_at = NULL, active = TRUE, updated_at = NOW() "
            "RETURNING COALESCE(EXTRACT(EPOCH FROM expires_at)::BIGINT, 0)",
            {
                PgParam::text(user_id),
                PgParam::text(reason),
            });
    }

    if (!q.ok) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = q.error;
        co_return out;
    }

    out.status = LedgerStatus::Ok;
    out.target = std::move(user_id);
    if (PQntuples(q.result.get()) > 0) {
        out.expires_at_unix = parse_i64(pg_cell_str(q.result.get(), 0, 0)).value_or(0);
    }
    release_connection(std::move(conn));
    co_return out;
}

asio::awaitable<BanMutationResult> LedgerDb::unban_user(std::string user_id) {
    BanMutationResult out{};
    if (!is_valid_uuid(user_id)) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "user_id must be a valid UUID";
        co_return out;
    }

    auto conn = co_await acquire_connection();
    if (!conn) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = "Failed to connect to PostgreSQL";
        co_return out;
    }

    const auto q = co_await conn->async_exec_params(
        "UPDATE user_bans SET active = FALSE, updated_at = NOW() WHERE user_id = $1::uuid",
        {PgParam::text(user_id)});
    if (!q.ok) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = q.error;
        co_return out;
    }

    out.status = LedgerStatus::Ok;
    out.target = std::move(user_id);
    release_connection(std::move(conn));
    co_return out;
}

asio::awaitable<BanMutationResult> LedgerDb::ban_ip(
    std::string canonical_cidr,
    std::string reason,
    std::int64_t duration_seconds) {
    BanMutationResult out{};
    const auto normalized = BanCache::normalize_cidr(canonical_cidr);
    if (!normalized) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "Invalid IP or CIDR network";
        co_return out;
    }

    auto conn = co_await acquire_connection();
    if (!conn) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = "Failed to connect to PostgreSQL";
        co_return out;
    }

    QueryOutcome q;
    if (duration_seconds > 0) {
        q = co_await conn->async_exec_params(
            "INSERT INTO ip_bans (network, reason, expires_at, active, created_at, updated_at) "
            "VALUES ($1::cidr, $2, NOW() + ($3::bigint * INTERVAL '1 second'), TRUE, NOW(), NOW()) "
            "ON CONFLICT (network) DO UPDATE "
            "SET reason = EXCLUDED.reason, expires_at = EXCLUDED.expires_at, active = TRUE, updated_at = NOW() "
            "RETURNING COALESCE(EXTRACT(EPOCH FROM expires_at)::BIGINT, 0)",
            {
                PgParam::text(*normalized),
                PgParam::text(reason),
                PgParam::text(std::to_string(duration_seconds)),
            });
    } else {
        q = co_await conn->async_exec_params(
            "INSERT INTO ip_bans (network, reason, expires_at, active, created_at, updated_at) "
            "VALUES ($1::cidr, $2, NULL, TRUE, NOW(), NOW()) "
            "ON CONFLICT (network) DO UPDATE "
            "SET reason = EXCLUDED.reason, expires_at = NULL, active = TRUE, updated_at = NOW() "
            "RETURNING COALESCE(EXTRACT(EPOCH FROM expires_at)::BIGINT, 0)",
            {
                PgParam::text(*normalized),
                PgParam::text(reason),
            });
    }

    if (!q.ok) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = q.error;
        co_return out;
    }

    out.status = LedgerStatus::Ok;
    out.target = *normalized;
    if (PQntuples(q.result.get()) > 0) {
        out.expires_at_unix = parse_i64(pg_cell_str(q.result.get(), 0, 0)).value_or(0);
    }
    release_connection(std::move(conn));
    co_return out;
}

asio::awaitable<BanMutationResult> LedgerDb::unban_ip(std::string canonical_cidr) {
    BanMutationResult out{};
    const auto normalized = BanCache::normalize_cidr(canonical_cidr);
    if (!normalized) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "Invalid IP or CIDR network";
        co_return out;
    }

    auto conn = co_await acquire_connection();
    if (!conn) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = "Failed to connect to PostgreSQL";
        co_return out;
    }

    const auto q = co_await conn->async_exec_params(
        "UPDATE ip_bans SET active = FALSE, updated_at = NOW() WHERE network = $1::cidr",
        {PgParam::text(*normalized)});
    if (!q.ok) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = q.error;
        co_return out;
    }

    out.status = LedgerStatus::Ok;
    out.target = *normalized;
    release_connection(std::move(conn));
    co_return out;
}

asio::awaitable<SellerReputationInfo> LedgerDb::get_seller_reputation(std::string seller_id) {
    SellerReputationInfo info{};
    info.seller_id = seller_id;
    if (!is_valid_uuid(seller_id)) {
        co_return info;
    }

    auto conn = co_await acquire_connection();
    if (!conn) {
        co_return info;
    }

    const auto q = co_await conn->async_exec_params(
        "SELECT "
        "  (SELECT COUNT(*)::int FROM user_ratings WHERE seller_id = $1::uuid), "
        "  (SELECT COALESCE(ROUND(AVG(stars)::numeric, 2), 0)::text FROM user_ratings WHERE seller_id = $1::uuid), "
        "  (SELECT COUNT(*)::int FROM abuse_reports WHERE target_user_id = $1::uuid AND status = 'OPEN'), "
        "  EXISTS (SELECT 1 FROM user_bans WHERE user_id = $1::uuid AND active = TRUE "
        "          AND (expires_at IS NULL OR expires_at > NOW())), "
        "  (SELECT COUNT(*)::int FROM receipts WHERE seller_id = $1::uuid AND is_trailer = FALSE)",
        {PgParam::text(seller_id)});

    if (q.ok && PQntuples(q.result.get()) > 0) {
        info.rating_count = static_cast<std::int32_t>(
            parse_i64(pg_cell_str(q.result.get(), 0, 0)).value_or(0));
        info.avg_rating = parse_f64(pg_cell_str(q.result.get(), 0, 1)).value_or(0.0);
        info.open_report_count = static_cast<std::int32_t>(
            parse_i64(pg_cell_str(q.result.get(), 0, 2)).value_or(0));
        info.is_banned = (pg_cell_str(q.result.get(), 0, 3) == "t");
        info.verified_sales_count = static_cast<std::int32_t>(
            parse_i64(pg_cell_str(q.result.get(), 0, 4)).value_or(0));
        info.reputation_tag = compute_reputation_tag(
            info.is_banned, info.open_report_count, info.avg_rating, info.rating_count);
    }

    release_connection(std::move(conn));
    co_return info;
}

asio::awaitable<std::vector<SellerReputationInfo>> LedgerDb::get_sellers_reputation(
    std::vector<std::string> seller_ids) {
    std::vector<SellerReputationInfo> results;
    results.reserve(seller_ids.size());
    for (auto& sid : seller_ids) {
        results.push_back(co_await get_seller_reputation(std::move(sid)));
    }
    co_return results;
}

asio::awaitable<CreateRatingResult> LedgerDb::create_user_rating(
    std::string receipt_id,
    std::string buyer_id,
    std::int32_t stars,
    std::string comment) {
    CreateRatingResult out{};
    if (!is_valid_uuid(receipt_id) || !is_valid_uuid(buyer_id)) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "receipt_id and buyer_id must be valid UUIDs";
        co_return out;
    }
    if (stars < 1 || stars > 5) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "stars must be between 1 and 5";
        co_return out;
    }
    if (comment.size() > 1000U) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "comment exceeds 1000 characters";
        co_return out;
    }

    auto conn = co_await acquire_connection();
    if (!conn) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = "Failed to connect to PostgreSQL";
        co_return out;
    }

    const auto rec_q = co_await conn->async_exec_params(
        "SELECT seller_id::text FROM receipts WHERE receipt_id = $1::uuid AND buyer_id = $2::uuid",
        {PgParam::text(receipt_id), PgParam::text(buyer_id)});
    if (!rec_q.ok) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = rec_q.error;
        co_return out;
    }
    if (PQntuples(rec_q.result.get()) == 0) {
        out.status = LedgerStatus::NotFound;
        out.error_message = "Verified purchase receipt not found for buyer";
        release_connection(std::move(conn));
        co_return out;
    }

    const std::string seller_id = pg_cell_str(rec_q.result.get(), 0, 0);
    const auto ins_q = co_await conn->async_exec_params(
        "INSERT INTO user_ratings (receipt_id, buyer_id, seller_id, stars, comment) "
        "VALUES ($1::uuid, $2::uuid, $3::uuid, $4::int, $5) "
        "RETURNING id::text",
        {
            PgParam::text(receipt_id),
            PgParam::text(buyer_id),
            PgParam::text(seller_id),
            PgParam::text(std::to_string(stars)),
            PgParam::text(comment),
        });

    if (!ins_q.ok) {
        if (ins_q.sqlstate == "23505") {
            out.status = LedgerStatus::Conflict;
            out.error_message = "This receipt has already been rated";
            release_connection(std::move(conn));
            co_return out;
        }
        out.status = LedgerStatus::DatabaseError;
        out.error_message = ins_q.error;
        co_return out;
    }

    out.rating_id = pg_cell_str(ins_q.result.get(), 0, 0);
    out.seller_id = seller_id;
    release_connection(std::move(conn));

    out.seller_reputation = co_await get_seller_reputation(seller_id);
    out.status = LedgerStatus::Ok;
    co_return out;
}

asio::awaitable<CreateReportResult> LedgerDb::create_abuse_report(
    std::string reporter_id,
    std::string target_user_id,
    std::string pack_id,
    std::string receipt_id,
    std::string category,
    std::string details) {
    CreateReportResult out{};
    if (!is_valid_uuid(reporter_id) || !is_valid_uuid(target_user_id)) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "reporter_id and target_user_id must be valid UUIDs";
        co_return out;
    }
    if (!pack_id.empty() && !is_valid_uuid(pack_id)) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "pack_id must be a valid UUID when provided";
        co_return out;
    }
    if (!receipt_id.empty() && !is_valid_uuid(receipt_id)) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "receipt_id must be a valid UUID when provided";
        co_return out;
    }
    if (category.empty() || category.size() > 64U) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "category must be 1..64 characters";
        co_return out;
    }
    if (details.size() > 2000U) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "details exceeds 2000 characters";
        co_return out;
    }

    auto conn = co_await acquire_connection();
    if (!conn) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = "Failed to connect to PostgreSQL";
        co_return out;
    }

    const auto q = co_await conn->async_exec_params(
        "INSERT INTO abuse_reports (reporter_id, target_user_id, pack_id, receipt_id, category, details) "
        "VALUES ($1::uuid, $2::uuid, $3::uuid, $4::uuid, $5, $6) "
        "RETURNING id::text",
        {
            PgParam::text(reporter_id),
            PgParam::text(target_user_id),
            pack_id.empty() ? PgParam::null_val() : PgParam::text(pack_id),
            receipt_id.empty() ? PgParam::null_val() : PgParam::text(receipt_id),
            PgParam::text(category),
            PgParam::text(details),
        });
    if (!q.ok) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = q.error;
        co_return out;
    }

    out.status = LedgerStatus::Ok;
    out.report_id = pg_cell_str(q.result.get(), 0, 0);
    release_connection(std::move(conn));
    co_return out;
}

asio::awaitable<AdminReportsQueryResult> LedgerDb::list_abuse_reports(std::string status_filter) {
    AdminReportsQueryResult out{};
    const std::string upper_filter = normalize_media_type(status_filter.empty() ? "ALL" : status_filter);
    if (status_filter.empty()) {
        // Default: return all when empty
    } else if (upper_filter != "OPEN" && upper_filter != "RESOLVED" &&
               upper_filter != "DISMISSED" && upper_filter != "ALL") {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "status filter must be OPEN, RESOLVED, DISMISSED, or ALL";
        co_return out;
    }

    auto conn = co_await acquire_connection();
    if (!conn) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = "Failed to connect to PostgreSQL";
        co_return out;
    }

    QueryOutcome q;
    const bool apply_filter = !status_filter.empty() && upper_filter != "ALL";
    if (apply_filter) {
        q = co_await conn->async_exec_params(
            "SELECT id::text, reporter_id::text, target_user_id::text, "
            "COALESCE(pack_id::text, ''), COALESCE(receipt_id::text, ''), "
            "category, details, status, resolution_note, "
            "COALESCE(to_char(resolved_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), ''), "
            "to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') "
            "FROM abuse_reports "
            "WHERE status = $1 "
            "ORDER BY created_at DESC LIMIT 200",
            {PgParam::text(upper_filter)});
    } else {
        q = co_await conn->async_exec(
            "SELECT id::text, reporter_id::text, target_user_id::text, "
            "COALESCE(pack_id::text, ''), COALESCE(receipt_id::text, ''), "
            "category, details, status, resolution_note, "
            "COALESCE(to_char(resolved_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), ''), "
            "to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') "
            "FROM abuse_reports "
            "ORDER BY created_at DESC LIMIT 200");
    }

    if (!q.ok) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = q.error;
        co_return out;
    }

    const int rows = PQntuples(q.result.get());
    out.reports.reserve(static_cast<std::size_t>(rows));
    for (int i = 0; i < rows; ++i) {
        out.reports.push_back(AbuseReportRecord{
            .id = pg_cell_str(q.result.get(), i, 0),
            .reporter_id = pg_cell_str(q.result.get(), i, 1),
            .target_user_id = pg_cell_str(q.result.get(), i, 2),
            .pack_id = pg_cell_str(q.result.get(), i, 3),
            .receipt_id = pg_cell_str(q.result.get(), i, 4),
            .category = pg_cell_str(q.result.get(), i, 5),
            .details = pg_cell_str(q.result.get(), i, 6),
            .status = pg_cell_str(q.result.get(), i, 7),
            .resolution_note = pg_cell_str(q.result.get(), i, 8),
            .resolved_at_utc = pg_cell_str(q.result.get(), i, 9),
            .created_at_utc = pg_cell_str(q.result.get(), i, 10),
        });
    }

    out.status = LedgerStatus::Ok;
    release_connection(std::move(conn));
    co_return out;
}

asio::awaitable<ResolveReportResult> LedgerDb::resolve_abuse_report(
    std::string report_id,
    std::string new_status,
    std::string resolution_note) {
    ResolveReportResult out{};
    if (!is_valid_uuid(report_id)) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "report_id must be a valid UUID";
        co_return out;
    }
    const std::string status_upper = normalize_media_type(new_status);
    if (status_upper != "RESOLVED" && status_upper != "DISMISSED") {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "status must be RESOLVED or DISMISSED";
        co_return out;
    }

    auto conn = co_await acquire_connection();
    if (!conn) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = "Failed to connect to PostgreSQL";
        co_return out;
    }

    const auto q = co_await conn->async_exec_params(
        "UPDATE abuse_reports "
        "SET status = $2, resolution_note = $3, resolved_at = NOW() "
        "WHERE id = $1::uuid "
        "RETURNING id::text",
        {
            PgParam::text(report_id),
            PgParam::text(status_upper),
            PgParam::text(resolution_note),
        });
    if (!q.ok) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = q.error;
        co_return out;
    }
    if (PQntuples(q.result.get()) == 0) {
        out.status = LedgerStatus::NotFound;
        out.error_message = "Abuse report not found";
        release_connection(std::move(conn));
        co_return out;
    }

    out.status = LedgerStatus::Ok;
    out.report_id = pg_cell_str(q.result.get(), 0, 0);
    out.resolved_status = status_upper;
    release_connection(std::move(conn));
    co_return out;
}

asio::awaitable<CreateAdminMessageResult> LedgerDb::create_admin_message(
    std::string target_user_id,
    std::string title,
    std::string body) {
    CreateAdminMessageResult out{};
    if (!target_user_id.empty() && !is_valid_uuid(target_user_id)) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "target_user_id must be empty (broadcast) or a valid UUID";
        co_return out;
    }
    if (title.empty() || body.empty()) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "title and body must not be empty";
        co_return out;
    }

    auto conn = co_await acquire_connection();
    if (!conn) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = "Failed to connect to PostgreSQL";
        co_return out;
    }

    const auto q = co_await conn->async_exec_params(
        "INSERT INTO admin_messages (target_user_id, title, body) "
        "VALUES ($1::uuid, $2, $3) "
        "RETURNING id::text, to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"')",
        {
            target_user_id.empty() ? PgParam::null_val() : PgParam::text(target_user_id),
            PgParam::text(title),
            PgParam::text(body),
        });
    if (!q.ok) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = q.error;
        co_return out;
    }

    out.status = LedgerStatus::Ok;
    out.message = AdminMessageRecord{
        .id = pg_cell_str(q.result.get(), 0, 0),
        .target_user_id = target_user_id,
        .is_broadcast = target_user_id.empty(),
        .title = std::move(title),
        .body = std::move(body),
        .created_at_utc = pg_cell_str(q.result.get(), 0, 1),
    };
    release_connection(std::move(conn));
    co_return out;
}

asio::awaitable<UserMessagesQueryResult> LedgerDb::get_user_messages(std::string user_id) {
    UserMessagesQueryResult out{};
    if (!is_valid_uuid(user_id)) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "user_id must be a valid UUID";
        co_return out;
    }

    auto conn = co_await acquire_connection();
    if (!conn) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = "Failed to connect to PostgreSQL";
        co_return out;
    }

    const auto q = co_await conn->async_exec_params(
        "SELECT id::text, COALESCE(target_user_id::text, ''), title, body, "
        "to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') "
        "FROM admin_messages "
        "WHERE target_user_id = $1::uuid OR target_user_id IS NULL "
        "ORDER BY created_at DESC LIMIT 50",
        {PgParam::text(user_id)});
    if (!q.ok) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = q.error;
        co_return out;
    }

    const int rows = PQntuples(q.result.get());
    out.messages.reserve(static_cast<std::size_t>(rows));
    for (int i = 0; i < rows; ++i) {
        std::string target = pg_cell_str(q.result.get(), i, 1);
        const bool is_bc = target.empty();
        out.messages.push_back(AdminMessageRecord{
            .id = pg_cell_str(q.result.get(), i, 0),
            .target_user_id = std::move(target),
            .is_broadcast = is_bc,
            .title = pg_cell_str(q.result.get(), i, 2),
            .body = pg_cell_str(q.result.get(), i, 3),
            .created_at_utc = pg_cell_str(q.result.get(), i, 4),
        });
    }

    out.status = LedgerStatus::Ok;
    release_connection(std::move(conn));
    co_return out;
}

asio::awaitable<DbTelemetryStats> LedgerDb::get_telemetry_stats() {
    DbTelemetryStats out{};
    auto conn = co_await acquire_connection();
    if (!conn) {
        out.pg_ok = false;
        out.error_message = "Failed to connect to PostgreSQL";
        co_return out;
    }

    const auto t0 = std::chrono::steady_clock::now();
    const auto ping_q = co_await conn->async_exec("SELECT 1");
    const auto t1 = std::chrono::steady_clock::now();
    out.pg_ping_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
    if (!ping_q.ok) {
        out.pg_ok = false;
        out.error_message = ping_q.error;
        co_return out;
    }
    out.pg_ok = true;

    const auto vol_q = co_await conn->async_exec(
        "SELECT "
        "  COALESCE((SELECT SUM(ll.amount_cents)::bigint FROM ledger_lines ll "
        "            JOIN accounts a ON a.id = ll.account_id "
        "            WHERE a.code LIKE 'USER_WALLET_%' AND ll.amount_cents > 0 "
        "              AND ll.created_at >= NOW() - INTERVAL '24 hours'), 0), "
        "  COALESCE((SELECT (-SUM(ll.amount_cents))::bigint FROM ledger_lines ll "
        "            JOIN accounts a ON a.id = ll.account_id "
        "            WHERE a.code = 'SYS_REV_FEE' "
        "              AND ll.created_at >= NOW() - INTERVAL '24 hours'), 0), "
        "  COALESCE((SELECT SUM(ll.amount_cents)::bigint FROM ledger_lines ll "
        "            JOIN accounts a ON a.id = ll.account_id "
        "            WHERE a.code LIKE 'USER_WALLET_%' AND ll.amount_cents > 0), 0), "
        "  COALESCE((SELECT (-SUM(ll.amount_cents))::bigint FROM ledger_lines ll "
        "            JOIN accounts a ON a.id = ll.account_id "
        "            WHERE a.code = 'SYS_REV_FEE'), 0), "
        "  COALESCE((SELECT COUNT(*)::bigint FROM abuse_reports WHERE status = 'OPEN'), 0)");
    if (vol_q.ok && PQntuples(vol_q.result.get()) > 0) {
        out.volume_24h_cents = parse_i64(pg_cell_str(vol_q.result.get(), 0, 0)).value_or(0);
        out.revenue_24h_cents = parse_i64(pg_cell_str(vol_q.result.get(), 0, 1)).value_or(0);
        out.volume_all_time_cents = parse_i64(pg_cell_str(vol_q.result.get(), 0, 2)).value_or(0);
        out.revenue_all_time_cents = parse_i64(pg_cell_str(vol_q.result.get(), 0, 3)).value_or(0);
        out.open_reports_count = parse_i64(pg_cell_str(vol_q.result.get(), 0, 4)).value_or(0);
    }

    const auto ip_q = co_await conn->async_exec(
        "SELECT host(network) || '/' || masklen(network), reason, "
        "COALESCE(to_char(expires_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), ''), "
        "COALESCE(EXTRACT(EPOCH FROM expires_at)::BIGINT, 0), "
        "to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') "
        "FROM ip_bans "
        "WHERE active = TRUE AND (expires_at IS NULL OR expires_at > NOW()) "
        "ORDER BY created_at DESC");
    if (ip_q.ok) {
        const int rows = PQntuples(ip_q.result.get());
        out.active_ip_bans.reserve(static_cast<std::size_t>(rows));
        for (int i = 0; i < rows; ++i) {
            out.active_ip_bans.push_back(ActiveIpBanRecord{
                .network = pg_cell_str(ip_q.result.get(), i, 0),
                .reason = pg_cell_str(ip_q.result.get(), i, 1),
                .expires_at_utc = pg_cell_str(ip_q.result.get(), i, 2),
                .expires_at_unix = parse_i64(pg_cell_str(ip_q.result.get(), i, 3)).value_or(0),
                .created_at_utc = pg_cell_str(ip_q.result.get(), i, 4),
            });
        }
    }

    const auto user_q = co_await conn->async_exec(
        "SELECT user_id::text, reason, "
        "COALESCE(to_char(expires_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), ''), "
        "COALESCE(EXTRACT(EPOCH FROM expires_at)::BIGINT, 0), "
        "to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') "
        "FROM user_bans "
        "WHERE active = TRUE AND (expires_at IS NULL OR expires_at > NOW()) "
        "ORDER BY created_at DESC");
    if (user_q.ok) {
        const int rows = PQntuples(user_q.result.get());
        out.active_user_bans.reserve(static_cast<std::size_t>(rows));
        for (int i = 0; i < rows; ++i) {
            out.active_user_bans.push_back(ActiveUserBanRecord{
                .user_id = pg_cell_str(user_q.result.get(), i, 0),
                .reason = pg_cell_str(user_q.result.get(), i, 1),
                .expires_at_utc = pg_cell_str(user_q.result.get(), i, 2),
                .expires_at_unix = parse_i64(pg_cell_str(user_q.result.get(), i, 3)).value_or(0),
                .created_at_utc = pg_cell_str(user_q.result.get(), i, 4),
            });
        }
    }

    release_connection(std::move(conn));
    co_return out;
}

asio::awaitable<BuyerOwnedQueryResult> LedgerDb::get_buyer_owned_packs(std::string buyer_user_id) {
    co_return co_await get_user_library(std::move(buyer_user_id), LibraryFilter::Active);
}

asio::awaitable<BuyerOwnedQueryResult> LedgerDb::get_user_library(
    std::string user_id,
    LibraryFilter filter) {
    BuyerOwnedQueryResult out{};
    if (!is_valid_uuid(user_id)) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "Invalid user_id UUID";
        co_return out;
    }

    auto conn = co_await acquire_connection();
    if (!conn) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = "Failed to connect to PostgreSQL";
        co_return out;
    }

    const char* archive_clause = "";
    if (filter == LibraryFilter::Active) {
        archive_clause = "AND e.archived_at IS NULL ";
    } else if (filter == LibraryFilter::Archived) {
        archive_clause = "AND e.archived_at IS NOT NULL ";
    }

    const std::string sql =
        std::string(
            "SELECT "
            "    e.pack_id::text, "
            "    e.seller_id::text, "
            "    COALESCE(NULLIF(pl.title, ''), NULLIF(e.pack_title, ''), COALESCE(r.pack_title, '')), "
            "    COALESCE(pl.artist, ''), "
            "    COALESCE(pl.media_type, COALESCE(r.media_type, 'MUSIC')), "
            "    e.source, "
            "    (e.archived_at IS NOT NULL), "
            "    COALESCE(to_char(e.archived_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), ''), "
            "    to_char(e.created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), "
            "    COALESCE(r.download_count, 1), "
            "    COALESCE(r.amount_cents, 0) "
            "FROM user_library_entitlements e "
            "LEFT JOIN pack_listings pl ON pl.pack_id = e.pack_id "
            "LEFT JOIN LATERAL ( "
            "    SELECT pack_title, media_type, download_count, amount_cents "
            "    FROM receipts "
            "    WHERE buyer_id = e.user_id AND pack_id = e.pack_id AND is_trailer = FALSE "
            "    ORDER BY created_at DESC LIMIT 1 "
            ") r ON TRUE "
            "WHERE e.user_id = $1::uuid ") +
        archive_clause +
        "ORDER BY COALESCE(e.archived_at, e.created_at) DESC, e.pack_id";

    const auto q = co_await conn->async_exec_params(sql.c_str(), {PgParam::text(user_id)});
    if (!q.ok) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = q.error;
        release_connection(std::move(conn));
        co_return out;
    }

    const int n = PQntuples(q.result.get());
    out.owned_packs.reserve(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i) {
        const std::string src = pg_cell_str(q.result.get(), i, 5);
        const bool is_creator = (src == "creator");
        const bool is_archived = (pg_cell_str(q.result.get(), i, 6) == "t");
        const auto dl_cnt = static_cast<std::int32_t>(parse_i64(pg_cell_str(q.result.get(), i, 9)).value_or(1));
        const auto orig_amt = parse_i64(pg_cell_str(q.result.get(), i, 10)).value_or(0);
        const std::int32_t rem_free = is_creator
            ? 3
            : std::max<std::int32_t>(0, 3 - dl_cnt);
        const std::int64_t next_fee = (is_creator || rem_free > 0 || orig_amt <= 0)
            ? 0LL
            : std::max<std::int64_t>(10LL, (orig_amt * 10LL) / 100LL);

        out.owned_packs.push_back(OwnedPackRecord{
            .pack_id = pg_cell_str(q.result.get(), i, 0),
            .seller_id = pg_cell_str(q.result.get(), i, 1),
            .pack_title = pg_cell_str(q.result.get(), i, 2),
            .artist = pg_cell_str(q.result.get(), i, 3),
            .media_type = pg_cell_str(q.result.get(), i, 4),
            .source = src.empty() ? std::string("purchase") : src,
            .is_creator = is_creator,
            .is_archived = is_archived,
            .archived_at_utc = pg_cell_str(q.result.get(), i, 7),
            .created_at_utc = pg_cell_str(q.result.get(), i, 8),
            .download_count = dl_cnt,
            .remaining_free_downloads = rem_free,
            .next_redownload_fee_cents = next_fee,
        });
    }

    release_connection(std::move(conn));
    out.status = LedgerStatus::Ok;
    co_return out;
}

asio::awaitable<LibraryMutationResult> LedgerDb::set_library_pack_archived(
    std::string user_id,
    std::string pack_id,
    bool archived) {
    LibraryMutationResult out{};
    out.user_id = user_id;
    out.pack_id = pack_id;
    out.is_archived = archived;

    if (!is_valid_uuid(user_id) || !is_valid_uuid(pack_id)) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "user_id and pack_id must be valid UUIDs";
        co_return out;
    }

    auto conn = co_await acquire_connection();
    if (!conn) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = "Failed to connect to PostgreSQL";
        co_return out;
    }

    const char* sql = archived
        ? "UPDATE user_library_entitlements "
          "SET archived_at = COALESCE(archived_at, NOW()), updated_at = NOW() "
          "WHERE user_id = $1::uuid AND pack_id = $2::uuid "
          "RETURNING source, COALESCE(to_char(archived_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), '')"
        : "UPDATE user_library_entitlements "
          "SET archived_at = NULL, updated_at = NOW() "
          "WHERE user_id = $1::uuid AND pack_id = $2::uuid "
          "RETURNING source, ''::text";

    const auto q = co_await conn->async_exec_params(sql, {PgParam::text(user_id), PgParam::text(pack_id)});
    if (!q.ok) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = q.error;
        release_connection(std::move(conn));
        co_return out;
    }
    if (PQntuples(q.result.get()) == 0) {
        out.status = LedgerStatus::NotFound;
        out.error_message = "Pack is not in user's library";
        release_connection(std::move(conn));
        co_return out;
    }

    out.source = pg_cell_str(q.result.get(), 0, 0);
    out.archived_at_utc = pg_cell_str(q.result.get(), 0, 1);
    out.status = LedgerStatus::Ok;
    release_connection(std::move(conn));
    co_return out;
}

asio::awaitable<CatalogPacksQueryResult> LedgerDb::list_catalog_packs(
    std::string viewer_user_id,
    std::string media_type_filter,
    std::string search_query,
    std::string seller_filter,
    std::vector<std::string> required_tags) {
    CatalogPacksQueryResult out{};
    if (!viewer_user_id.empty() && !is_valid_uuid(viewer_user_id)) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "viewer_user_id must be a valid UUID when provided";
        co_return out;
    }
    if (!seller_filter.empty() && !is_valid_uuid(seller_filter)) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "seller_id must be a valid UUID when provided";
        co_return out;
    }

    std::string media_norm;
    if (!media_type_filter.empty()) {
        media_norm = normalize_media_type(media_type_filter);
        if (media_norm == "ALL") {
            media_norm.clear();
        } else if (media_norm != "MUSIC" && media_norm != "MOVIE") {
            out.status = LedgerStatus::InvalidInput;
            out.error_message = "media_type must be MUSIC, MOVIE, or ALL";
            co_return out;
        }
    }

    auto conn = co_await acquire_connection();
    if (!conn) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = "Failed to connect to PostgreSQL";
        co_return out;
    }

    const auto q = co_await conn->async_exec_params(
        "SELECT "
        "    pl.pack_id::text, "
        "    pl.seller_id::text, "
        "    pl.title, "
        "    pl.artist, "
        "    pl.media_type, "
        "    pl.is_trailer, "
        "    COALESCE(pl.trailer_pack_id::text, ''), "
        "    pl.price_cents, "
        "    pl.cover_art_b64, "
        "    COALESCE(array_to_json(pl.tags)::text, '[]'), "
        "    COALESCE(pl.series_id::text, ''), "
        "    COALESCE(s.title, ''), "
        "    COALESCE(pl.episode_number, 0), "
        "    COALESCE(EXTRACT(EPOCH FROM pl.created_at)::bigint, 0), "
        "    (e.pack_id IS NOT NULL), "
        "    COALESCE(e.source, ''), "
        "    (e.archived_at IS NOT NULL), "
        "    COALESCE(pl.description, ''), "
        "    COALESCE(pl.preview_track_rel_path, ''), "
        "    COALESCE(pl.file_name, ''), "
        "    COALESCE(pl.file_count, 1), "
        "    COALESCE(array_to_json(pl.track_names)::text, '[]'), "
        "    COALESCE(pl.is_mounted, TRUE) "
        "FROM pack_listings pl "
        "LEFT JOIN series s ON s.id = pl.series_id "
        "LEFT JOIN user_library_entitlements e "
        "  ON ($1::uuid IS NOT NULL AND e.user_id = $1::uuid AND e.pack_id = pl.pack_id) "
        "WHERE pl.is_trailer = FALSE "
        "  AND ($2::text IS NULL OR pl.media_type = $2::text) "
        "  AND ($3::uuid IS NULL OR pl.seller_id = $3::uuid) "
        "ORDER BY pl.created_at DESC LIMIT 200",
        {
            viewer_user_id.empty() ? PgParam::null_val() : PgParam::text(viewer_user_id),
            media_norm.empty() ? PgParam::null_val() : PgParam::text(media_norm),
            seller_filter.empty() ? PgParam::null_val() : PgParam::text(seller_filter),
        });
    if (!q.ok) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = q.error;
        release_connection(std::move(conn));
        co_return out;
    }

    const std::string search_lower = to_lower_ascii(search_query);
    const int n = PQntuples(q.result.get());
    out.packs.reserve(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i) {
        CatalogPackRecord rec{};
        rec.pack_id = pg_cell_str(q.result.get(), i, 0);
        rec.seller_id = pg_cell_str(q.result.get(), i, 1);
        rec.title = pg_cell_str(q.result.get(), i, 2);
        rec.artist = pg_cell_str(q.result.get(), i, 3);
        rec.media_type = pg_cell_str(q.result.get(), i, 4);
        rec.is_trailer = (pg_cell_str(q.result.get(), i, 5) == "t");
        rec.trailer_pack_id = pg_cell_str(q.result.get(), i, 6);
        rec.price_cents = parse_i64(pg_cell_str(q.result.get(), i, 7)).value_or(0);
        rec.cover_art_b64 = pg_cell_str(q.result.get(), i, 8);
        const std::string tags_json = pg_cell_str(q.result.get(), i, 9);
        if (!tags_json.empty()) {
            (void)glz::read<glz::opts{.error_on_unknown_keys = false}>(rec.tags, tags_json);
        }
        rec.series_id = pg_cell_str(q.result.get(), i, 10);
        rec.series_title = pg_cell_str(q.result.get(), i, 11);
        rec.episode_number = static_cast<std::int32_t>(parse_i64(pg_cell_str(q.result.get(), i, 12)).value_or(0));
        rec.created_at_unix = parse_i64(pg_cell_str(q.result.get(), i, 13)).value_or(0);

        const bool ent_exists = (pg_cell_str(q.result.get(), i, 14) == "t");
        const std::string ent_source = pg_cell_str(q.result.get(), i, 15);
        const bool ent_archived = (pg_cell_str(q.result.get(), i, 16) == "t");
        rec.description = pg_cell_str(q.result.get(), i, 17);
        rec.preview_track_rel_path = pg_cell_str(q.result.get(), i, 18);
        rec.file_name = pg_cell_str(q.result.get(), i, 19);
        rec.file_count = static_cast<std::uint32_t>(std::max<std::int64_t>(
            1, parse_i64(pg_cell_str(q.result.get(), i, 20)).value_or(1)));
        const std::string tracks_json = pg_cell_str(q.result.get(), i, 21);
        if (!tracks_json.empty()) {
            (void)glz::read<glz::opts{.error_on_unknown_keys = false}>(rec.track_names, tracks_json);
        }
        rec.is_mounted = (pg_cell_str(q.result.get(), i, 22) != "f");

        if (!viewer_user_id.empty()) {
            const bool is_self_creator = (rec.seller_id == viewer_user_id);
            rec.is_owned = ent_exists || is_self_creator;
            rec.is_creator = (ent_source == "creator") || is_self_creator;
            rec.is_archived = ent_exists ? ent_archived : false;
        }

        if (!search_lower.empty()) {
            bool matched = to_lower_ascii(rec.title).find(search_lower) != std::string::npos ||
                           to_lower_ascii(rec.artist).find(search_lower) != std::string::npos ||
                           to_lower_ascii(rec.series_title).find(search_lower) != std::string::npos;
            if (!matched) {
                for (const auto& tg : rec.tags) {
                    if (to_lower_ascii(tg).find(search_lower) != std::string::npos) {
                        matched = true;
                        break;
                    }
                }
            }
            if (!matched) {
                continue;
            }
        }

        if (!required_tags.empty()) {
            bool all_tags_ok = true;
            for (const auto& req_t : required_tags) {
                const std::string req_l = to_lower_ascii(req_t);
                bool found_t = false;
                for (const auto& pt : rec.tags) {
                    if (to_lower_ascii(pt) == req_l) {
                        found_t = true;
                        break;
                    }
                }
                if (!found_t) {
                    all_tags_ok = false;
                    break;
                }
            }
            if (!all_tags_ok) {
                continue;
            }
        }

        out.packs.push_back(std::move(rec));
    }

    release_connection(std::move(conn));
    out.status = LedgerStatus::Ok;
    co_return out;
}

asio::awaitable<std::unordered_map<std::string, PackDiscoveryMetrics>> LedgerDb::get_pack_discovery_metrics(
    std::vector<std::string> pack_ids) {
    std::unordered_map<std::string, PackDiscoveryMetrics> out;
    std::vector<std::string> valid_ids;
    valid_ids.reserve(pack_ids.size());
    for (auto& pid : pack_ids) {
        if (is_valid_uuid(pid) &&
            std::find(valid_ids.begin(), valid_ids.end(), pid) == valid_ids.end()) {
            valid_ids.push_back(std::move(pid));
        }
    }
    if (valid_ids.empty()) {
        co_return out;
    }

    auto conn = co_await acquire_connection();
    if (!conn) {
        co_return out;
    }

    const std::string pg_ids_literal = format_pg_text_array(valid_ids);
    const auto q = co_await conn->async_exec_params(
        "SELECT "
        "    p.pid::text, "
        "    COALESCE(array_to_json(pl.tags)::text, '[]'), "
        "    COALESCE(EXTRACT(EPOCH FROM pl.created_at)::bigint, 0), "
        "    COALESCE(FLOOR(EXTRACT(EPOCH FROM pl.created_at) * 1000000)::bigint, 0), "
        "    COALESCE((SELECT COUNT(*)::int FROM receipts r "
        "              WHERE r.pack_id = p.pid AND r.is_trailer = FALSE "
        "                AND r.created_at >= NOW() - INTERVAL '7 days'), 0), "
        "    COALESCE((SELECT COUNT(*)::int FROM receipts r "
        "              WHERE r.pack_id = p.pid AND r.is_trailer = FALSE), 0), "
        "    COALESCE((SELECT ROUND(AVG(ur.stars)::numeric, 4)::text "
        "              FROM user_ratings ur "
        "              JOIN receipts r ON r.receipt_id = ur.receipt_id "
        "              WHERE r.pack_id = p.pid AND r.is_trailer = FALSE), '0'), "
        "    COALESCE((SELECT COUNT(*)::int "
        "              FROM user_ratings ur "
        "              JOIN receipts r ON r.receipt_id = ur.receipt_id "
        "              WHERE r.pack_id = p.pid AND r.is_trailer = FALSE), 0), "
        "    COALESCE(pl.series_id::text, ''), "
        "    COALESCE(s.title, ''), "
        "    COALESCE(pl.episode_number, 0) "
        "FROM unnest($1::uuid[]) AS p(pid) "
        "LEFT JOIN pack_listings pl ON pl.pack_id = p.pid "
        "LEFT JOIN series s ON s.id = pl.series_id",
        {PgParam::text(pg_ids_literal)});

    if (q.ok) {
        const int n = PQntuples(q.result.get());
        for (int i = 0; i < n; ++i) {
            PackDiscoveryMetrics m{};
            m.pack_id = pg_cell_str(q.result.get(), i, 0);
            const std::string tags_json = pg_cell_str(q.result.get(), i, 1);
            if (!tags_json.empty()) {
                (void)glz::read<glz::opts{.error_on_unknown_keys = false}>(m.tags, tags_json);
            }
            m.created_at_unix = parse_i64(pg_cell_str(q.result.get(), i, 2)).value_or(0);
            m.created_at_us = parse_i64(pg_cell_str(q.result.get(), i, 3)).value_or(0);
            m.sales_7d = static_cast<std::int32_t>(parse_i64(pg_cell_str(q.result.get(), i, 4)).value_or(0));
            m.total_sales = static_cast<std::int32_t>(parse_i64(pg_cell_str(q.result.get(), i, 5)).value_or(0));
            m.avg_rating = parse_f64(pg_cell_str(q.result.get(), i, 6)).value_or(0.0);
            m.rating_count = static_cast<std::int32_t>(parse_i64(pg_cell_str(q.result.get(), i, 7)).value_or(0));
            m.series_id = pg_cell_str(q.result.get(), i, 8);
            m.series_title = pg_cell_str(q.result.get(), i, 9);
            m.episode_number = static_cast<std::int32_t>(parse_i64(pg_cell_str(q.result.get(), i, 10)).value_or(0));
            m.bayesian_rating = compute_bayesian_rating(m.avg_rating, m.rating_count);
            m.trending_score = compute_trending_score(m.sales_7d, m.avg_rating, m.rating_count);
            out.emplace(m.pack_id, std::move(m));
        }
    }

    release_connection(std::move(conn));
    co_return out;
}

asio::awaitable<CreateSeriesResult> LedgerDb::create_series(CreateSeriesInput input) {
    CreateSeriesResult out{};
    if (!is_valid_uuid(input.creator_id) || input.title.empty() || input.title.size() > 200U) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "creator_id must be a valid UUID and title must be 1..200 characters";
        co_return out;
    }
    if (input.description.size() > 2000U) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "description exceeds 2000 characters";
        co_return out;
    }
    if (input.cover_url.size() > 131072U) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "cover_url exceeds 128 KiB limit";
        co_return out;
    }

    const std::string media_type = input.media_type.empty()
        ? std::string("MUSIC")
        : normalize_media_type(input.media_type);
    if (media_type != "MUSIC" && media_type != "MOVIE" && media_type != "MIXED") {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "media_type must be MUSIC, MOVIE, or MIXED";
        co_return out;
    }

    auto conn = co_await acquire_connection();
    if (!conn) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = "Failed to connect to PostgreSQL";
        co_return out;
    }

    const auto q = co_await conn->async_exec_params(
        "INSERT INTO series (creator_id, title, description, cover_url, media_type) "
        "VALUES ($1::uuid, $2, $3, $4, $5) "
        "RETURNING id::text, to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"')",
        {
            PgParam::text(input.creator_id),
            PgParam::text(input.title),
            PgParam::text(input.description),
            PgParam::text(input.cover_url),
            PgParam::text(media_type),
        });
    if (!q.ok || PQntuples(q.result.get()) != 1) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = q.ok ? "Failed to insert series row" : q.error;
        release_connection(std::move(conn));
        co_return out;
    }

    out.status = LedgerStatus::Ok;
    out.series = SeriesRecord{
        .id = pg_cell_str(q.result.get(), 0, 0),
        .creator_id = std::move(input.creator_id),
        .title = std::move(input.title),
        .description = std::move(input.description),
        .cover_url = std::move(input.cover_url),
        .media_type = media_type,
        .episode_count = 0,
        .follower_count = 0,
        .is_following = false,
        .created_at_utc = pg_cell_str(q.result.get(), 0, 1),
    };
    release_connection(std::move(conn));
    co_return out;
}

asio::awaitable<SeriesListResult> LedgerDb::list_series(
    std::string viewer_user_id,
    std::string creator_filter,
    std::string media_type_filter) {
    SeriesListResult out{};
    if (!viewer_user_id.empty() && !is_valid_uuid(viewer_user_id)) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "viewer_user_id must be a valid UUID when provided";
        co_return out;
    }
    if (!creator_filter.empty() && !is_valid_uuid(creator_filter)) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "creator_id must be a valid UUID when provided";
        co_return out;
    }

    std::string media_norm;
    if (!media_type_filter.empty()) {
        media_norm = normalize_media_type(media_type_filter);
        if (media_norm == "ALL") {
            media_norm.clear();
        } else if (media_norm != "MUSIC" && media_norm != "MOVIE" && media_norm != "MIXED") {
            out.status = LedgerStatus::InvalidInput;
            out.error_message = "media_type must be MUSIC, MOVIE, MIXED, or ALL";
            co_return out;
        }
    }

    auto conn = co_await acquire_connection();
    if (!conn) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = "Failed to connect to PostgreSQL";
        co_return out;
    }

    const auto q = co_await conn->async_exec_params(
        "SELECT "
        "    s.id::text, "
        "    s.creator_id::text, "
        "    s.title, "
        "    s.description, "
        "    s.cover_url, "
        "    s.media_type, "
        "    (SELECT COUNT(*)::int FROM pack_listings pl "
        "     WHERE pl.series_id = s.id AND pl.is_trailer = FALSE), "
        "    (SELECT COUNT(*)::int FROM series_followers sf WHERE sf.series_id = s.id), "
        "    CASE WHEN $1::uuid IS NULL THEN FALSE "
        "         ELSE EXISTS (SELECT 1 FROM series_followers sf2 "
        "                      WHERE sf2.series_id = s.id AND sf2.user_id = $1::uuid) END, "
        "    to_char(s.created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), "
        "    COALESCE((SELECT pl2.pack_id::text FROM pack_listings pl2 "
        "              WHERE pl2.series_id = s.id AND pl2.is_trailer = FALSE "
        "              ORDER BY COALESCE(pl2.episode_number, 0) DESC, pl2.created_at DESC LIMIT 1), ''), "
        "    COALESCE((SELECT pl3.title FROM pack_listings pl3 "
        "              WHERE pl3.series_id = s.id AND pl3.is_trailer = FALSE "
        "              ORDER BY COALESCE(pl3.episode_number, 0) DESC, pl3.created_at DESC LIMIT 1), '') "
        "FROM series s "
        "WHERE ($2::uuid IS NULL OR s.creator_id = $2::uuid) "
        "  AND ($3::text IS NULL OR s.media_type = $3::text) "
        "ORDER BY 8 DESC, s.created_at DESC LIMIT 100",
        {
            viewer_user_id.empty() ? PgParam::null_val() : PgParam::text(viewer_user_id),
            creator_filter.empty() ? PgParam::null_val() : PgParam::text(creator_filter),
            media_norm.empty() ? PgParam::null_val() : PgParam::text(media_norm),
        });
    if (!q.ok) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = q.error;
        release_connection(std::move(conn));
        co_return out;
    }

    const int n = PQntuples(q.result.get());
    out.series.reserve(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i) {
        out.series.push_back(SeriesRecord{
            .id = pg_cell_str(q.result.get(), i, 0),
            .creator_id = pg_cell_str(q.result.get(), i, 1),
            .title = pg_cell_str(q.result.get(), i, 2),
            .description = pg_cell_str(q.result.get(), i, 3),
            .cover_url = pg_cell_str(q.result.get(), i, 4),
            .media_type = pg_cell_str(q.result.get(), i, 5),
            .episode_count = static_cast<std::int32_t>(parse_i64(pg_cell_str(q.result.get(), i, 6)).value_or(0)),
            .follower_count = static_cast<std::int32_t>(parse_i64(pg_cell_str(q.result.get(), i, 7)).value_or(0)),
            .is_following = (pg_cell_str(q.result.get(), i, 8) == "t"),
            .created_at_utc = pg_cell_str(q.result.get(), i, 9),
            .latest_pack_id = pg_cell_str(q.result.get(), i, 10),
            .latest_pack_title = pg_cell_str(q.result.get(), i, 11),
        });
    }

    out.status = LedgerStatus::Ok;
    release_connection(std::move(conn));
    co_return out;
}

asio::awaitable<SeriesFollowResult> LedgerDb::set_series_follow(
    std::string series_id,
    std::string user_id,
    bool follow) {
    SeriesFollowResult out{};
    out.series_id = series_id;
    out.user_id = user_id;
    out.is_following = follow;

    if (!is_valid_uuid(series_id) || !is_valid_uuid(user_id)) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "series_id and user_id must be valid UUIDs";
        co_return out;
    }

    auto conn = co_await acquire_connection();
    if (!conn) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = "Failed to connect to PostgreSQL";
        co_return out;
    }

    const auto exists_q = co_await conn->async_exec_params(
        "SELECT 1 FROM series WHERE id = $1::uuid",
        {PgParam::text(series_id)});
    if (!exists_q.ok) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = exists_q.error;
        release_connection(std::move(conn));
        co_return out;
    }
    if (PQntuples(exists_q.result.get()) == 0) {
        out.status = LedgerStatus::NotFound;
        out.error_message = "Series not found";
        release_connection(std::move(conn));
        co_return out;
    }

    QueryOutcome mut_q;
    if (follow) {
        mut_q = co_await conn->async_exec_params(
            "INSERT INTO series_followers (series_id, user_id) VALUES ($1::uuid, $2::uuid) "
            "ON CONFLICT (series_id, user_id) DO NOTHING",
            {PgParam::text(series_id), PgParam::text(user_id)});
    } else {
        mut_q = co_await conn->async_exec_params(
            "DELETE FROM series_followers WHERE series_id = $1::uuid AND user_id = $2::uuid",
            {PgParam::text(series_id), PgParam::text(user_id)});
    }
    if (!mut_q.ok) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = mut_q.error;
        release_connection(std::move(conn));
        co_return out;
    }

    const auto cnt_q = co_await conn->async_exec_params(
        "SELECT COUNT(*)::int FROM series_followers WHERE series_id = $1::uuid",
        {PgParam::text(series_id)});
    if (cnt_q.ok && PQntuples(cnt_q.result.get()) > 0) {
        out.follower_count = static_cast<std::int32_t>(parse_i64(pg_cell_str(cnt_q.result.get(), 0, 0)).value_or(0));
    }

    out.status = LedgerStatus::Ok;
    release_connection(std::move(conn));
    co_return out;
}

asio::awaitable<NotificationsQueryResult> LedgerDb::get_user_notifications(
    std::string user_id,
    bool unread_only) {
    NotificationsQueryResult out{};
    if (!is_valid_uuid(user_id)) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "user_id must be a valid UUID";
        co_return out;
    }

    auto conn = co_await acquire_connection();
    if (!conn) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = "Failed to connect to PostgreSQL";
        co_return out;
    }

    const auto cnt_q = co_await conn->async_exec_params(
        "SELECT COUNT(*)::int FROM notifications WHERE user_id = $1::uuid AND is_read = FALSE",
        {PgParam::text(user_id)});
    if (!cnt_q.ok) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = cnt_q.error;
        release_connection(std::move(conn));
        co_return out;
    }
    if (PQntuples(cnt_q.result.get()) > 0) {
        out.unread_count = static_cast<std::int32_t>(parse_i64(pg_cell_str(cnt_q.result.get(), 0, 0)).value_or(0));
    }

    const char* list_sql = unread_only
        ? "SELECT id::text, user_id::text, COALESCE(series_id::text, ''), COALESCE(pack_id::text, ''), "
          "       message, is_read, to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') "
          "FROM notifications "
          "WHERE user_id = $1::uuid AND is_read = FALSE "
          "ORDER BY created_at DESC LIMIT 50"
        : "SELECT id::text, user_id::text, COALESCE(series_id::text, ''), COALESCE(pack_id::text, ''), "
          "       message, is_read, to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') "
          "FROM notifications "
          "WHERE user_id = $1::uuid "
          "ORDER BY created_at DESC LIMIT 50";

    const auto q = co_await conn->async_exec_params(list_sql, {PgParam::text(user_id)});
    if (!q.ok) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = q.error;
        release_connection(std::move(conn));
        co_return out;
    }

    const int n = PQntuples(q.result.get());
    out.notifications.reserve(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i) {
        out.notifications.push_back(NotificationRecord{
            .id = pg_cell_str(q.result.get(), i, 0),
            .user_id = pg_cell_str(q.result.get(), i, 1),
            .series_id = pg_cell_str(q.result.get(), i, 2),
            .pack_id = pg_cell_str(q.result.get(), i, 3),
            .message = pg_cell_str(q.result.get(), i, 4),
            .is_read = (pg_cell_str(q.result.get(), i, 5) == "t"),
            .created_at_utc = pg_cell_str(q.result.get(), i, 6),
        });
    }

    out.status = LedgerStatus::Ok;
    release_connection(std::move(conn));
    co_return out;
}

asio::awaitable<MarkNotificationsReadResult> LedgerDb::mark_notifications_read(
    std::string user_id,
    std::string notification_id) {
    MarkNotificationsReadResult out{};
    if (!is_valid_uuid(user_id)) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "user_id must be a valid UUID";
        co_return out;
    }
    if (!notification_id.empty() && !is_valid_uuid(notification_id)) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "notification_id must be a valid UUID when provided";
        co_return out;
    }

    auto conn = co_await acquire_connection();
    if (!conn) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = "Failed to connect to PostgreSQL";
        co_return out;
    }

    QueryOutcome upd_q;
    if (!notification_id.empty()) {
        upd_q = co_await conn->async_exec_params(
            "UPDATE notifications SET is_read = TRUE "
            "WHERE user_id = $1::uuid AND id = $2::uuid AND is_read = FALSE",
            {PgParam::text(user_id), PgParam::text(notification_id)});
    } else {
        upd_q = co_await conn->async_exec_params(
            "UPDATE notifications SET is_read = TRUE "
            "WHERE user_id = $1::uuid AND is_read = FALSE",
            {PgParam::text(user_id)});
    }
    if (!upd_q.ok) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = upd_q.error;
        release_connection(std::move(conn));
        co_return out;
    }

    const char* affected = PQcmdTuples(upd_q.result.get());
    if (affected != nullptr && *affected != '\0') {
        out.marked_count = static_cast<std::int32_t>(parse_i64(affected).value_or(0));
    }

    const auto cnt_q = co_await conn->async_exec_params(
        "SELECT COUNT(*)::int FROM notifications WHERE user_id = $1::uuid AND is_read = FALSE",
        {PgParam::text(user_id)});
    if (cnt_q.ok && PQntuples(cnt_q.result.get()) > 0) {
        out.unread_count = static_cast<std::int32_t>(parse_i64(pg_cell_str(cnt_q.result.get(), 0, 0)).value_or(0));
    }

    out.status = LedgerStatus::Ok;
    release_connection(std::move(conn));
    co_return out;
}

bool LedgerDb::ensure_schema_sync() {
    PGconn* conn = PQconnectdb(conninfo_.c_str());
    if (!conn || PQstatus(conn) != CONNECTION_OK) {
        if (conn) {
            PQfinish(conn);
        }
        return false;
    }

    static constexpr const char* kSyncSql =
        "CREATE TABLE IF NOT EXISTS users ("
        "    id           UUID PRIMARY KEY,"
        "    display_name TEXT NOT NULL DEFAULT 'KAARBIT Member',"
        "    email        TEXT NOT NULL DEFAULT '',"
        "    created_at   TIMESTAMPTZ NOT NULL DEFAULT NOW(),"
        "    updated_at   TIMESTAMPTZ NOT NULL DEFAULT NOW()"
        ");"
        "CREATE INDEX IF NOT EXISTS idx_users_created_at ON users (created_at DESC);"
        "ALTER TABLE pack_listings "
        "    ADD COLUMN IF NOT EXISTS description TEXT NOT NULL DEFAULT '',"
        "    ADD COLUMN IF NOT EXISTS preview_track_rel_path TEXT NOT NULL DEFAULT '',"
        "    ADD COLUMN IF NOT EXISTS file_name TEXT NOT NULL DEFAULT '',"
        "    ADD COLUMN IF NOT EXISTS file_count INTEGER NOT NULL DEFAULT 1,"
        "    ADD COLUMN IF NOT EXISTS track_names TEXT[] NOT NULL DEFAULT '{}',"
        "    ADD COLUMN IF NOT EXISTS is_mounted BOOLEAN NOT NULL DEFAULT TRUE;";

    PGresult* res = PQexec(conn, kSyncSql);
    const bool ok = (res != nullptr &&
                     (PQresultStatus(res) == PGRES_COMMAND_OK ||
                      PQresultStatus(res) == PGRES_TUPLES_OK));
    if (res) {
        PQclear(res);
    }
    PQfinish(conn);
    return ok;
}

asio::awaitable<UserMutationResult> LedgerDb::register_user(
    std::string user_id,
    std::string display_name,
    std::string email) {
    UserMutationResult out{};
    const std::string resolved_id = user_id.empty() ? generate_uuid_v4() : to_lower_ascii(user_id);
    if (!is_valid_uuid(resolved_id)) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "user_id must be a valid UUID";
        co_return out;
    }
    if (display_name.size() > 120U || email.size() > 200U) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "display_name or email exceeds length limit";
        co_return out;
    }
    const std::string resolved_name = display_name.empty() ? std::string("KAARBIT Member") : display_name;

    auto conn = co_await acquire_connection();
    if (!conn) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = "Failed to connect to PostgreSQL";
        co_return out;
    }

    const auto q = co_await conn->async_exec_params(
        "INSERT INTO users (id, display_name, email, updated_at) "
        "VALUES ($1::uuid, $2, $3, NOW()) "
        "ON CONFLICT (id) DO UPDATE SET "
        "display_name = CASE WHEN EXCLUDED.display_name <> '' THEN EXCLUDED.display_name ELSE users.display_name END, "
        "email = CASE WHEN EXCLUDED.email <> '' THEN EXCLUDED.email ELSE users.email END, "
        "updated_at = NOW() "
        "RETURNING id::text, display_name, email, "
        "to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"')",
        {PgParam::text(resolved_id), PgParam::text(resolved_name), PgParam::text(email)});
    if (!q.ok || PQntuples(q.result.get()) == 0) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = q.error.empty() ? "Failed to register user" : q.error;
        release_connection(std::move(conn));
        co_return out;
    }

    out.user = UserRecord{
        .id = pg_cell_str(q.result.get(), 0, 0),
        .display_name = pg_cell_str(q.result.get(), 0, 1),
        .email = pg_cell_str(q.result.get(), 0, 2),
        .created_at_utc = pg_cell_str(q.result.get(), 0, 3),
    };
    out.status = LedgerStatus::Ok;
    release_connection(std::move(conn));
    co_return out;
}

asio::awaitable<UserMutationResult> LedgerDb::get_user(std::string user_id) {
    UserMutationResult out{};
    if (!is_valid_uuid(user_id)) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "user_id must be a valid UUID";
        co_return out;
    }

    auto conn = co_await acquire_connection();
    if (!conn) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = "Failed to connect to PostgreSQL";
        co_return out;
    }

    const auto q = co_await conn->async_exec_params(
        "SELECT id::text, display_name, email, "
        "to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') "
        "FROM users WHERE id = $1::uuid",
        {PgParam::text(user_id)});
    if (!q.ok) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = q.error;
        release_connection(std::move(conn));
        co_return out;
    }
    if (PQntuples(q.result.get()) == 0) {
        out.status = LedgerStatus::SessionInvalidated;
        out.error_message = "user_not_found";
        release_connection(std::move(conn));
        co_return out;
    }

    out.user = UserRecord{
        .id = pg_cell_str(q.result.get(), 0, 0),
        .display_name = pg_cell_str(q.result.get(), 0, 1),
        .email = pg_cell_str(q.result.get(), 0, 2),
        .created_at_utc = pg_cell_str(q.result.get(), 0, 3),
    };
    out.status = LedgerStatus::Ok;
    release_connection(std::move(conn));
    co_return out;
}

asio::awaitable<UserExistsResult> LedgerDb::user_exists(std::string user_id) {
    UserExistsResult out{};
    if (!is_valid_uuid(user_id)) {
        out.ok = true;
        out.exists = false;
        co_return out;
    }

    auto conn = co_await acquire_connection();
    if (!conn) {
        out.ok = false;
        out.error_message = "Failed to connect to PostgreSQL";
        co_return out;
    }

    const auto q = co_await conn->async_exec_params(
        "SELECT 1 FROM users WHERE id = $1::uuid",
        {PgParam::text(user_id)});
    if (!q.ok) {
        out.ok = false;
        out.error_message = q.error;
        release_connection(std::move(conn));
        co_return out;
    }

    out.ok = true;
    out.exists = (PQntuples(q.result.get()) > 0);
    release_connection(std::move(conn));
    co_return out;
}

asio::awaitable<bool> LedgerDb::set_pack_mounted(
    std::string seller_id,
    std::string pack_id,
    bool mounted) {
    if (!is_valid_uuid(seller_id) || !is_valid_uuid(pack_id)) {
        co_return false;
    }

    auto conn = co_await acquire_connection();
    if (!conn) {
        co_return false;
    }

    const auto q = co_await conn->async_exec_params(
        "UPDATE pack_listings SET is_mounted = $3::boolean, updated_at = NOW() "
        "WHERE pack_id = $1::uuid AND seller_id = $2::uuid",
        {
            PgParam::text(pack_id),
            PgParam::text(seller_id),
            PgParam::text(mounted ? "true" : "false"),
        });
    release_connection(std::move(conn));
    co_return q.ok;
}

asio::awaitable<CatalogPacksQueryResult> LedgerDb::list_mounted_packs_for_sellers(
    std::vector<std::string> seller_ids) {
    CatalogPacksQueryResult out{};
    std::vector<std::string> valid_sellers;
    valid_sellers.reserve(seller_ids.size());
    for (auto& sid : seller_ids) {
        if (is_valid_uuid(sid) &&
            std::find(valid_sellers.begin(), valid_sellers.end(), sid) == valid_sellers.end()) {
            valid_sellers.push_back(std::move(sid));
        }
    }
    if (valid_sellers.empty()) {
        out.status = LedgerStatus::Ok;
        co_return out;
    }

    auto conn = co_await acquire_connection();
    if (!conn) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = "Failed to connect to PostgreSQL";
        co_return out;
    }

    const std::string pg_sellers = format_pg_text_array(valid_sellers);
    const auto q = co_await conn->async_exec_params(
        "SELECT "
        "    pl.pack_id::text, "
        "    pl.seller_id::text, "
        "    pl.title, "
        "    pl.artist, "
        "    pl.media_type, "
        "    pl.is_trailer, "
        "    COALESCE(pl.trailer_pack_id::text, ''), "
        "    pl.price_cents, "
        "    COALESCE(pl.cover_art_b64, ''), "
        "    COALESCE(array_to_json(pl.tags)::text, '[]'), "
        "    COALESCE(pl.series_id::text, ''), "
        "    COALESCE(s.title, ''), "
        "    COALESCE(pl.episode_number, 0), "
        "    COALESCE(EXTRACT(EPOCH FROM pl.created_at)::bigint, 0), "
        "    COALESCE(pl.description, ''), "
        "    COALESCE(pl.preview_track_rel_path, ''), "
        "    COALESCE(pl.file_name, ''), "
        "    COALESCE(pl.file_count, 1), "
        "    COALESCE(array_to_json(pl.track_names)::text, '[]') "
        "FROM pack_listings pl "
        "LEFT JOIN series s ON s.id = pl.series_id "
        "WHERE pl.is_trailer = FALSE "
        "  AND COALESCE(pl.is_mounted, TRUE) = TRUE "
        "  AND pl.seller_id = ANY($1::uuid[]) "
        "ORDER BY pl.created_at DESC",
        {PgParam::text(pg_sellers)});
    if (!q.ok) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = q.error;
        release_connection(std::move(conn));
        co_return out;
    }

    const int n = PQntuples(q.result.get());
    out.packs.reserve(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i) {
        CatalogPackRecord rec{};
        rec.pack_id = pg_cell_str(q.result.get(), i, 0);
        rec.seller_id = pg_cell_str(q.result.get(), i, 1);
        rec.title = pg_cell_str(q.result.get(), i, 2);
        rec.artist = pg_cell_str(q.result.get(), i, 3);
        rec.media_type = pg_cell_str(q.result.get(), i, 4);
        rec.is_trailer = (pg_cell_str(q.result.get(), i, 5) == "t");
        rec.trailer_pack_id = pg_cell_str(q.result.get(), i, 6);
        rec.price_cents = parse_i64(pg_cell_str(q.result.get(), i, 7)).value_or(0);
        rec.cover_art_b64 = pg_cell_str(q.result.get(), i, 8);
        const std::string tags_json = pg_cell_str(q.result.get(), i, 9);
        if (!tags_json.empty()) {
            (void)glz::read<glz::opts{.error_on_unknown_keys = false}>(rec.tags, tags_json);
        }
        rec.series_id = pg_cell_str(q.result.get(), i, 10);
        rec.series_title = pg_cell_str(q.result.get(), i, 11);
        rec.episode_number = static_cast<std::int32_t>(parse_i64(pg_cell_str(q.result.get(), i, 12)).value_or(0));
        rec.created_at_unix = parse_i64(pg_cell_str(q.result.get(), i, 13)).value_or(0);
        rec.description = pg_cell_str(q.result.get(), i, 14);
        rec.preview_track_rel_path = pg_cell_str(q.result.get(), i, 15);
        rec.file_name = pg_cell_str(q.result.get(), i, 16);
        rec.file_count = static_cast<std::uint32_t>(std::max<std::int64_t>(
            1, parse_i64(pg_cell_str(q.result.get(), i, 17)).value_or(1)));
        const std::string tracks_json = pg_cell_str(q.result.get(), i, 18);
        if (!tracks_json.empty()) {
            (void)glz::read<glz::opts{.error_on_unknown_keys = false}>(rec.track_names, tracks_json);
        }
        rec.is_mounted = true;
        out.packs.push_back(std::move(rec));
    }

    release_connection(std::move(conn));
    out.status = LedgerStatus::Ok;
    co_return out;
}

} // namespace control_plane
