#pragma once

#include "server/ledger_db.hpp"

#include <boost/asio/as_tuple.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/use_awaitable.hpp>
#include <libpq-fe.h>

#include <charconv>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace control_plane {

namespace db_internal {

namespace asio = boost::asio;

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

inline std::optional<std::int64_t> parse_i64(std::string_view text) noexcept {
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

inline std::optional<double> parse_f64(std::string_view text) noexcept {
    if (text.empty()) {
        return std::nullopt;
    }
    double value = 0.0;
    const char* begin = text.data();
    const char* end = begin + text.size();
    const auto [ptr, ec] = std::from_chars(begin, end, value);
    if (ec != std::errc{} || ptr != end) {
        return std::nullopt;
    }
    return value;
}

inline bool is_retryable_sqlstate(std::string_view sqlstate) noexcept {
    return sqlstate == "40001" || sqlstate == "40P01";
}

inline std::string pg_cell_str(PGresult* res, int row, int col) {
    if (res == nullptr || PQgetisnull(res, row, col) != 0) {
        return {};
    }
    const char* raw = PQgetvalue(res, row, col);
    return raw ? std::string(raw) : std::string{};
}

inline bool is_valid_decimal_rate(std::string_view rate) noexcept {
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

constexpr int kMaxSerializableRetries = 40;

} // namespace db_internal

class AsyncPgConnection {
public:
    explicit AsyncPgConnection(boost::asio::any_io_executor ex)
        : sock_(std::move(ex)) {}

    ~AsyncPgConnection() {
        close();
    }

    AsyncPgConnection(const AsyncPgConnection&) = delete;
    AsyncPgConnection& operator=(const AsyncPgConnection&) = delete;

    void close() noexcept {
        boost::system::error_code ec;
        if (sock_.is_open()) {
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

    boost::asio::awaitable<std::string> async_connect(std::string_view conninfo) {
        namespace asio = boost::asio;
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

    boost::asio::awaitable<db_internal::QueryOutcome> async_exec_params(
        const char* sql,
        const std::vector<db_internal::PgParam>& params) {
        namespace asio = boost::asio;
        db_internal::QueryOutcome outcome{};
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

        db_internal::PgResultPtr first_result;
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

            db_internal::PgResultPtr res(PQgetResult(conn_));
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

    boost::asio::awaitable<db_internal::QueryOutcome> async_exec(const char* sql) {
        static const std::vector<db_internal::PgParam> kEmpty;
        co_return co_await async_exec_params(sql, kEmpty);
    }

private:
    std::string sync_socket_handle() {
        namespace asio = boost::asio;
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
    boost::asio::ip::tcp::socket sock_;
    int bound_fd_{-1};
};

namespace db_internal {

inline asio::awaitable<std::optional<std::int64_t>> ensure_account_id(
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

inline asio::awaitable<std::optional<std::int64_t>> query_credit_balance_cents(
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

} // namespace db_internal

} // namespace control_plane
