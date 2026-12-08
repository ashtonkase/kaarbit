#include "server/ledger_db.hpp"
#include "ledger_db_internal.hpp"

#include <libpq-fe.h>

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace control_plane {

namespace asio = boost::asio;
using db_internal::PgParam;
using db_internal::ensure_account_id;
using db_internal::is_retryable_sqlstate;
using db_internal::is_valid_decimal_rate;
using db_internal::kMaxSerializableRetries;
using db_internal::parse_i64;
using db_internal::pg_cell_str;
using db_internal::query_credit_balance_cents;

namespace {

PayoutRecord parse_payout_row(PGresult* res, int row) {
    PayoutRecord rec{};
    rec.id = pg_cell_str(res, row, 0);
    rec.creator_id = pg_cell_str(res, row, 1);
    rec.amount_kobo = parse_i64(pg_cell_str(res, row, 2)).value_or(0);
    rec.amount_cents = parse_i64(pg_cell_str(res, row, 3)).value_or(0);
    rec.currency = pg_cell_str(res, row, 4);
    rec.reference = pg_cell_str(res, row, 5);
    rec.transfer_code = pg_cell_str(res, row, 6);
    rec.status = pg_cell_str(res, row, 7);
    rec.attempts = static_cast<std::int32_t>(parse_i64(pg_cell_str(res, row, 8)).value_or(0));
    rec.funds_locked = (pg_cell_str(res, row, 9) == "t");
    rec.next_retry_at_utc = pg_cell_str(res, row, 10);
    rec.failure_reason = pg_cell_str(res, row, 11);
    rec.created_at_utc = pg_cell_str(res, row, 12);
    rec.updated_at_utc = pg_cell_str(res, row, 13);
    if (PQnfields(res) > 14) {
        rec.recipient_code = pg_cell_str(res, row, 14);
    }
    return rec;
}

asio::awaitable<bool> insert_journal_and_two_lines(
    AsyncPgConnection& conn,
    const std::string& reference_type,
    const std::string& reference_id,
    const std::string& fx_rate_ngn,
    const std::string& description,
    std::int64_t debit_account_id,
    std::int64_t credit_account_id,
    std::int64_t amount_cents,
    std::string& out_error,
    std::string& out_sqlstate) {
    const auto je = co_await conn.async_exec_params(
        "INSERT INTO journal_entries (reference_type, reference_id, fx_rate_ngn, description) "
        "VALUES ($1, $2, $3::numeric(12,4), $4) "
        "ON CONFLICT (reference_id) DO NOTHING RETURNING id::text",
        {
            PgParam::text(reference_type),
            PgParam::text(reference_id),
            PgParam::text(fx_rate_ngn),
            PgParam::text(description),
        });
    if (!je.ok) {
        out_error = je.error;
        out_sqlstate = je.sqlstate;
        co_return false;
    }
    if (PQntuples(je.result.get()) == 0) {
        // Already recorded idempotently.
        co_return true;
    }
    const std::string je_id = pg_cell_str(je.result.get(), 0, 0);

    const auto lines = co_await conn.async_exec_params(
        "INSERT INTO ledger_lines (journal_entry_id, account_id, amount_cents) "
        "VALUES ($1::uuid, $2::bigint, $3::bigint), ($1::uuid, $4::bigint, $5::bigint)",
        {
            PgParam::text(je_id),
            PgParam::text(std::to_string(debit_account_id)),
            PgParam::text(std::to_string(amount_cents)),
            PgParam::text(std::to_string(credit_account_id)),
            PgParam::text(std::to_string(-amount_cents)),
        });
    if (!lines.ok) {
        out_error = lines.error;
        out_sqlstate = lines.sqlstate;
        co_return false;
    }
    co_return true;
}

std::string normalize_fx_rate(std::string fx) {
    return is_valid_decimal_rate(fx) ? fx : std::string("1600.0000");
}

} // namespace

asio::awaitable<CreatorBankAccountResult> LedgerDb::upsert_creator_bank_account(
    std::string creator_id,
    std::string bank_code,
    std::string account_number,
    std::string account_name,
    std::string recipient_code,
    std::string status) {
    CreatorBankAccountResult out{};
    if (!is_valid_uuid(creator_id) || bank_code.empty() || account_number.empty() ||
        recipient_code.empty() || (status != "VERIFIED" && status != "NEEDS_UPDATE")) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "creator_id, bank_code, account_number, and recipient_code are required";
        co_return out;
    }

    auto conn = co_await acquire_connection();
    if (!conn) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = "Failed to connect to PostgreSQL";
        co_return out;
    }

    const auto q = co_await conn->async_exec_params(
        "INSERT INTO creator_bank_accounts "
        "(creator_id, bank_code, account_number, account_name, recipient_code, status, updated_at) "
        "VALUES ($1::uuid, $2, $3, $4, $5, $6, NOW()) "
        "ON CONFLICT (creator_id) DO UPDATE SET "
        "  bank_code = EXCLUDED.bank_code, "
        "  account_number = EXCLUDED.account_number, "
        "  account_name = EXCLUDED.account_name, "
        "  recipient_code = EXCLUDED.recipient_code, "
        "  status = EXCLUDED.status, "
        "  updated_at = NOW() "
        "RETURNING id::text, creator_id::text, bank_code, account_number, account_name, recipient_code, status, "
        "to_char(updated_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"')",
        {
            PgParam::text(creator_id),
            PgParam::text(bank_code),
            PgParam::text(account_number),
            PgParam::text(account_name),
            PgParam::text(recipient_code),
            PgParam::text(status),
        });
    release_connection(std::move(conn));

    if (!q.ok || PQntuples(q.result.get()) == 0) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = q.error.empty() ? "Failed to save creator bank account" : q.error;
        co_return out;
    }

    out.status = LedgerStatus::Ok;
    out.account = CreatorBankAccountRecord{
        .id = pg_cell_str(q.result.get(), 0, 0),
        .creator_id = pg_cell_str(q.result.get(), 0, 1),
        .bank_code = pg_cell_str(q.result.get(), 0, 2),
        .account_number = pg_cell_str(q.result.get(), 0, 3),
        .account_name = pg_cell_str(q.result.get(), 0, 4),
        .recipient_code = pg_cell_str(q.result.get(), 0, 5),
        .status = pg_cell_str(q.result.get(), 0, 6),
        .updated_at_utc = pg_cell_str(q.result.get(), 0, 7),
    };
    co_return out;
}

asio::awaitable<CreatorBankAccountResult> LedgerDb::get_creator_bank_account(std::string creator_id) {
    CreatorBankAccountResult out{};
    if (!is_valid_uuid(creator_id)) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "creator_id must be a valid UUID";
        co_return out;
    }

    auto conn = co_await acquire_connection();
    if (!conn) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = "Failed to connect to PostgreSQL";
        co_return out;
    }

    const auto q = co_await conn->async_exec_params(
        "SELECT id::text, creator_id::text, bank_code, account_number, account_name, recipient_code, status, "
        "to_char(updated_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') "
        "FROM creator_bank_accounts WHERE creator_id = $1::uuid",
        {PgParam::text(creator_id)});
    release_connection(std::move(conn));

    if (!q.ok) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = q.error;
        co_return out;
    }
    if (PQntuples(q.result.get()) == 0) {
        out.status = LedgerStatus::NotFound;
        out.account.creator_id = creator_id;
        out.account.status = "UNCONFIGURED";
        co_return out;
    }

    out.status = LedgerStatus::Ok;
    out.account = CreatorBankAccountRecord{
        .id = pg_cell_str(q.result.get(), 0, 0),
        .creator_id = pg_cell_str(q.result.get(), 0, 1),
        .bank_code = pg_cell_str(q.result.get(), 0, 2),
        .account_number = pg_cell_str(q.result.get(), 0, 3),
        .account_name = pg_cell_str(q.result.get(), 0, 4),
        .recipient_code = pg_cell_str(q.result.get(), 0, 5),
        .status = pg_cell_str(q.result.get(), 0, 6),
        .updated_at_utc = pg_cell_str(q.result.get(), 0, 7),
    };
    co_return out;
}

asio::awaitable<PayoutMutationResult> LedgerDb::queue_payout(
    std::string creator_id,
    std::int64_t amount_kobo,
    std::int64_t amount_cents,
    std::string currency) {
    PayoutMutationResult out{};
    if (!is_valid_uuid(creator_id) || amount_kobo <= 0 || amount_cents <= 0) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "creator_id UUID, positive amount_kobo, and positive amount_cents are required";
        co_return out;
    }

    auto conn = co_await acquire_connection();
    if (!conn) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = "Failed to connect to PostgreSQL";
        co_return out;
    }

    const auto bank_q = co_await conn->async_exec_params(
        "SELECT status, recipient_code FROM creator_bank_accounts WHERE creator_id = $1::uuid",
        {PgParam::text(creator_id)});
    if (!bank_q.ok || PQntuples(bank_q.result.get()) == 0) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "Verified bank account is required before requesting a payout";
        release_connection(std::move(conn));
        co_return out;
    }
    const std::string bank_status = pg_cell_str(bank_q.result.get(), 0, 0);
    const std::string recipient_code = pg_cell_str(bank_q.result.get(), 0, 1);
    if (bank_status != "VERIFIED" || recipient_code.empty()) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "Bank account status is NEEDS_UPDATE; please re-verify before requesting payout";
        out.bank_needs_update = true;
        release_connection(std::move(conn));
        co_return out;
    }

    const std::string payable_code = "CREATOR_PAYABLE_" + creator_id;
    const auto bal_q = co_await conn->async_exec_params(
        "SELECT COALESCE(-SUM(ll.amount_cents), 0) "
        "FROM ledger_lines ll JOIN accounts a ON a.id = ll.account_id "
        "WHERE a.code = $1",
        {PgParam::text(payable_code)});
    const std::int64_t payable_cents = (bal_q.ok && PQntuples(bal_q.result.get()) > 0)
        ? parse_i64(pg_cell_str(bal_q.result.get(), 0, 0)).value_or(0)
        : 0;
    if (payable_cents < amount_cents) {
        out.status = LedgerStatus::InsufficientFunds;
        out.error_message = "Insufficient Creator Payable balance for requested payout";
        out.payable_cents = payable_cents;
        release_connection(std::move(conn));
        co_return out;
    }

    const std::string ref = "kbt_pay_" + generate_uuid_v4();
    const auto ins = co_await conn->async_exec_params(
        "INSERT INTO payouts (creator_id, amount_kobo, amount_cents, currency, reference, status) "
        "VALUES ($1::uuid, $2::bigint, $3::bigint, $4, $5, 'QUEUED') "
        "RETURNING id::text, creator_id::text, amount_kobo, amount_cents, currency, reference, "
        "transfer_code, status, attempts, funds_locked, "
        "to_char(next_retry_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), "
        "failure_reason, "
        "to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), "
        "to_char(updated_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"')",
        {
            PgParam::text(creator_id),
            PgParam::text(std::to_string(amount_kobo)),
            PgParam::text(std::to_string(amount_cents)),
            PgParam::text(currency.empty() ? std::string("NGN") : currency),
            PgParam::text(ref),
        });
    release_connection(std::move(conn));

    if (!ins.ok || PQntuples(ins.result.get()) == 0) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = ins.error.empty() ? "Failed to queue payout" : ins.error;
        co_return out;
    }

    out.status = LedgerStatus::Ok;
    out.payout = parse_payout_row(ins.result.get(), 0);
    out.payout.recipient_code = recipient_code;
    out.payable_cents = payable_cents;
    co_return out;
}

asio::awaitable<PayoutsListResult> LedgerDb::list_creator_payouts(std::string creator_id) {
    PayoutsListResult out{};
    if (!is_valid_uuid(creator_id)) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "creator_id must be a valid UUID";
        co_return out;
    }

    const auto bank_res = co_await get_creator_bank_account(creator_id);
    if (bank_res.status == LedgerStatus::Ok) {
        out.bank_account = bank_res.account;
    } else {
        out.bank_account.creator_id = creator_id;
        out.bank_account.status = "UNCONFIGURED";
    }

    const auto payable_res = co_await get_account_balance("CREATOR_PAYABLE_" + creator_id);
    if (payable_res.ok) {
        out.payable_cents = payable_res.credit_balance_cents;
    }
    const auto hold_res = co_await get_account_balance("CREATOR_PAYOUT_HOLD_" + creator_id);
    if (hold_res.ok) {
        out.payout_hold_cents = hold_res.credit_balance_cents;
    }

    auto conn = co_await acquire_connection();
    if (!conn) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = "Failed to connect to PostgreSQL";
        co_return out;
    }

    const auto q = co_await conn->async_exec_params(
        "SELECT id::text, creator_id::text, amount_kobo, amount_cents, currency, reference, "
        "transfer_code, status, attempts, funds_locked, "
        "to_char(next_retry_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), "
        "failure_reason, "
        "to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), "
        "to_char(updated_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') "
        "FROM payouts WHERE creator_id = $1::uuid ORDER BY created_at DESC LIMIT 100",
        {PgParam::text(creator_id)});
    release_connection(std::move(conn));

    if (!q.ok) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = q.error;
        co_return out;
    }

    const int n = PQntuples(q.result.get());
    out.payouts.reserve(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i) {
        out.payouts.push_back(parse_payout_row(q.result.get(), i));
    }
    out.status = LedgerStatus::Ok;
    co_return out;
}

asio::awaitable<ClaimedPayoutResult> LedgerDb::claim_next_queued_payout_for_submit(
    std::string fx_rate_ngn) {
    ClaimedPayoutResult out{};
    const std::string fx_rate = normalize_fx_rate(std::move(fx_rate_ngn));

    auto conn = co_await acquire_connection();
    if (!conn) {
        out.ok = false;
        out.error_message = "Failed to connect to PostgreSQL";
        co_return out;
    }

    for (int attempt = 0; attempt < kMaxSerializableRetries; ++attempt) {
        auto beg = co_await conn->async_exec("BEGIN ISOLATION LEVEL SERIALIZABLE");
        if (!beg.ok) {
            out.ok = false;
            out.error_message = beg.error;
            release_connection(std::move(conn));
            co_return out;
        }

        auto rollback_and_retry = [&](const std::string& err, const std::string& sqlstate) -> asio::awaitable<bool> {
            (void)co_await conn->async_exec("ROLLBACK");
            if (is_retryable_sqlstate(sqlstate)) {
                serializable_retry_count_.fetch_add(1, std::memory_order_relaxed);
                co_return true;
            }
            out.ok = false;
            out.error_message = err;
            release_connection(std::move(conn));
            co_return false;
        };

        const auto sel = co_await conn->async_exec(
            "SELECT p.id::text, p.creator_id::text, p.amount_kobo, p.amount_cents, p.currency, "
            "p.reference, p.transfer_code, p.status, p.attempts, p.funds_locked, "
            "to_char(p.next_retry_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), "
            "p.failure_reason, "
            "to_char(p.created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), "
            "to_char(p.updated_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), "
            "COALESCE(cba.recipient_code, '') "
            "FROM payouts p "
            "LEFT JOIN creator_bank_accounts cba ON cba.creator_id = p.creator_id AND cba.status = 'VERIFIED' "
            "WHERE p.status = 'QUEUED' AND p.next_retry_at <= NOW() "
            "ORDER BY p.next_retry_at ASC, p.created_at ASC "
            "LIMIT 1 FOR UPDATE OF p SKIP LOCKED");
        if (!sel.ok) {
            if (co_await rollback_and_retry(sel.error, sel.sqlstate)) continue;
            co_return out;
        }
        if (PQntuples(sel.result.get()) == 0) {
            (void)co_await conn->async_exec("COMMIT");
            release_connection(std::move(conn));
            out.found = false;
            out.ok = true;
            co_return out;
        }

        PayoutRecord rec = parse_payout_row(sel.result.get(), 0);
        if (rec.recipient_code.empty()) {
            (void)co_await conn->async_exec_params(
                "UPDATE payouts SET status = 'FAILED', failure_reason = 'Verified bank recipient missing', "
                "updated_at = NOW() WHERE id = $1::uuid",
                {PgParam::text(rec.id)});
            (void)co_await conn->async_exec("COMMIT");
            release_connection(std::move(conn));
            out.found = false;
            out.ok = true;
            co_return out;
        }

        std::string err;
        std::string sqlstate;
        if (!rec.funds_locked) {
            const auto payable_id = co_await ensure_account_id(
                *conn, rec.creator_id, "CREATOR_PAYABLE_" + rec.creator_id, "LIABILITY", err, sqlstate);
            if (!payable_id) {
                if (co_await rollback_and_retry(err, sqlstate)) continue;
                co_return out;
            }
            const auto hold_id = co_await ensure_account_id(
                *conn, rec.creator_id, "CREATOR_PAYOUT_HOLD_" + rec.creator_id, "LIABILITY", err, sqlstate);
            if (!hold_id) {
                if (co_await rollback_and_retry(err, sqlstate)) continue;
                co_return out;
            }
            const auto bal = co_await query_credit_balance_cents(*conn, *payable_id, err, sqlstate);
            if (!bal) {
                if (co_await rollback_and_retry(err, sqlstate)) continue;
                co_return out;
            }
            if (*bal < rec.amount_cents) {
                (void)co_await conn->async_exec_params(
                    "UPDATE payouts SET status = 'FAILED', failure_reason = 'Insufficient creator payable balance', "
                    "updated_at = NOW() WHERE id = $1::uuid",
                    {PgParam::text(rec.id)});
                (void)co_await conn->async_exec("COMMIT");
                release_connection(std::move(conn));
                out.found = false;
                out.ok = true;
                co_return out;
            }

            if (!co_await insert_journal_and_two_lines(
                    *conn,
                    "PAYOUT_HOLD",
                    "payout_hold_" + rec.id,
                    fx_rate,
                    "Lock funds in payout_hold for autonomous transfer " + rec.reference,
                    *payable_id,
                    *hold_id,
                    rec.amount_cents,
                    err,
                    sqlstate)) {
                if (co_await rollback_and_retry(err, sqlstate)) continue;
                co_return out;
            }
        }

        const auto upd = co_await conn->async_exec_params(
            "UPDATE payouts SET status = 'SUBMITTING', attempts = attempts + 1, funds_locked = TRUE, "
            "updated_at = NOW() WHERE id = $1::uuid "
            "RETURNING id::text, creator_id::text, amount_kobo, amount_cents, currency, reference, "
            "transfer_code, status, attempts, funds_locked, "
            "to_char(next_retry_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), "
            "failure_reason, "
            "to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), "
            "to_char(updated_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"')",
            {PgParam::text(rec.id)});
        if (!upd.ok) {
            if (co_await rollback_and_retry(upd.error, upd.sqlstate)) continue;
            co_return out;
        }

        const auto com = co_await conn->async_exec("COMMIT");
        if (!com.ok) {
            if (co_await rollback_and_retry(com.error, com.sqlstate)) continue;
            co_return out;
        }

        const std::string saved_recipient = rec.recipient_code;
        out.found = true;
        out.ok = true;
        out.payout = parse_payout_row(upd.result.get(), 0);
        out.payout.recipient_code = saved_recipient;
        release_connection(std::move(conn));
        co_return out;
    }

    release_connection(std::move(conn));
    out.ok = false;
    out.error_message = "Exceeded SERIALIZABLE retries claiming payout";
    co_return out;
}

asio::awaitable<bool> LedgerDb::approve_paystack_transfer(
    std::string reference,
    std::int64_t amount_kobo) {
    if (reference.empty() || amount_kobo <= 0) {
        co_return false;
    }

    auto conn = co_await acquire_connection();
    if (!conn) {
        co_return false;
    }

    const auto q = co_await conn->async_exec_params(
        "SELECT 1 FROM payouts "
        "WHERE reference = $1 AND amount_kobo = $2::bigint AND status IN ('SUBMITTING', 'PENDING') "
        "LIMIT 1",
        {PgParam::text(reference), PgParam::text(std::to_string(amount_kobo))});
    release_connection(std::move(conn));
    co_return q.ok && PQntuples(q.result.get()) > 0;
}

asio::awaitable<bool> LedgerDb::mark_payout_pending(
    std::string payout_id,
    std::string transfer_code) {
    if (!is_valid_uuid(payout_id)) {
        co_return false;
    }
    auto conn = co_await acquire_connection();
    if (!conn) {
        co_return false;
    }
    const auto q = co_await conn->async_exec_params(
        "UPDATE payouts SET status = 'PENDING', transfer_code = $2, updated_at = NOW() "
        "WHERE id = $1::uuid AND status IN ('SUBMITTING', 'QUEUED')",
        {PgParam::text(payout_id), PgParam::text(transfer_code)});
    release_connection(std::move(conn));
    co_return q.ok;
}

asio::awaitable<bool> LedgerDb::defer_payout_for_liquidity(
    std::string payout_id,
    std::string reason) {
    if (!is_valid_uuid(payout_id)) {
        co_return false;
    }
    auto conn = co_await acquire_connection();
    if (!conn) {
        co_return false;
    }
    const auto q = co_await conn->async_exec_params(
        "UPDATE payouts SET status = 'QUEUED', attempts = GREATEST(0, attempts - 1), "
        "next_retry_at = NOW() + INTERVAL '2 hours', failure_reason = $2, updated_at = NOW() "
        "WHERE id = $1::uuid",
        {PgParam::text(payout_id), PgParam::text(reason)});
    release_connection(std::move(conn));
    co_return q.ok;
}

asio::awaitable<PayoutMutationResult> LedgerDb::settle_payout_paid(
    std::string reference,
    std::string transfer_code,
    std::string fx_rate_ngn) {
    PayoutMutationResult out{};
    if (reference.empty()) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "reference is required";
        co_return out;
    }
    const std::string fx_rate = normalize_fx_rate(std::move(fx_rate_ngn));

    auto conn = co_await acquire_connection();
    if (!conn) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = "Failed to connect to PostgreSQL";
        co_return out;
    }

    for (int attempt = 0; attempt < kMaxSerializableRetries; ++attempt) {
        auto beg = co_await conn->async_exec("BEGIN ISOLATION LEVEL SERIALIZABLE");
        if (!beg.ok) {
            out.status = LedgerStatus::DatabaseError;
            out.error_message = beg.error;
            release_connection(std::move(conn));
            co_return out;
        }

        auto rollback_and_retry = [&](const std::string& err, const std::string& sqlstate) -> asio::awaitable<bool> {
            (void)co_await conn->async_exec("ROLLBACK");
            if (is_retryable_sqlstate(sqlstate)) {
                serializable_retry_count_.fetch_add(1, std::memory_order_relaxed);
                co_return true;
            }
            out.status = LedgerStatus::DatabaseError;
            out.error_message = err;
            release_connection(std::move(conn));
            co_return false;
        };

        const auto sel = co_await conn->async_exec_params(
            "SELECT id::text, creator_id::text, amount_kobo, amount_cents, currency, reference, "
            "transfer_code, status, attempts, funds_locked, "
            "to_char(next_retry_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), "
            "failure_reason, "
            "to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), "
            "to_char(updated_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') "
            "FROM payouts WHERE reference = $1 FOR UPDATE",
            {PgParam::text(reference)});
        if (!sel.ok) {
            if (co_await rollback_and_retry(sel.error, sel.sqlstate)) continue;
            co_return out;
        }
        if (PQntuples(sel.result.get()) == 0) {
            (void)co_await conn->async_exec("ROLLBACK");
            release_connection(std::move(conn));
            out.status = LedgerStatus::NotFound;
            out.error_message = "Payout reference not found";
            co_return out;
        }

        PayoutRecord rec = parse_payout_row(sel.result.get(), 0);
        if (rec.status == "PAID") {
            (void)co_await conn->async_exec("COMMIT");
            release_connection(std::move(conn));
            out.status = LedgerStatus::Ok;
            out.idempotent_replay = true;
            out.payout = std::move(rec);
            co_return out;
        }
        if (rec.status == "REVERSED" || rec.status == "FAILED") {
            (void)co_await conn->async_exec("COMMIT");
            release_connection(std::move(conn));
            out.status = LedgerStatus::Conflict;
            out.idempotent_replay = true;
            out.payout = std::move(rec);
            co_return out;
        }

        std::string err;
        std::string sqlstate;
        const auto cash_id = co_await ensure_account_id(
            *conn, std::nullopt, "SYS_PAYSTACK_CASH", "ASSET", err, sqlstate);
        if (!cash_id) {
            if (co_await rollback_and_retry(err, sqlstate)) continue;
            co_return out;
        }
        const std::string source_code = rec.funds_locked
            ? ("CREATOR_PAYOUT_HOLD_" + rec.creator_id)
            : ("CREATOR_PAYABLE_" + rec.creator_id);
        const auto source_id = co_await ensure_account_id(
            *conn, rec.creator_id, source_code, "LIABILITY", err, sqlstate);
        if (!source_id) {
            if (co_await rollback_and_retry(err, sqlstate)) continue;
            co_return out;
        }

        if (!co_await insert_journal_and_two_lines(
                *conn,
                "CREATOR_PAYOUT",
                "payout_paid_" + rec.id,
                fx_rate,
                "Paystack transfer settled for " + rec.reference,
                *source_id,
                *cash_id,
                rec.amount_cents,
                err,
                sqlstate)) {
            if (co_await rollback_and_retry(err, sqlstate)) continue;
            co_return out;
        }

        const auto upd = co_await conn->async_exec_params(
            "UPDATE payouts SET status = 'PAID', "
            "transfer_code = CASE WHEN $2 <> '' THEN $2 ELSE transfer_code END, "
            "funds_locked = FALSE, failure_reason = '', updated_at = NOW() "
            "WHERE id = $1::uuid "
            "RETURNING id::text, creator_id::text, amount_kobo, amount_cents, currency, reference, "
            "transfer_code, status, attempts, funds_locked, "
            "to_char(next_retry_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), "
            "failure_reason, "
            "to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), "
            "to_char(updated_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"')",
            {PgParam::text(rec.id), PgParam::text(transfer_code)});
        if (!upd.ok) {
            if (co_await rollback_and_retry(upd.error, upd.sqlstate)) continue;
            co_return out;
        }

        const auto com = co_await conn->async_exec("COMMIT");
        if (!com.ok) {
            if (co_await rollback_and_retry(com.error, com.sqlstate)) continue;
            co_return out;
        }

        out.status = LedgerStatus::Ok;
        out.payout = parse_payout_row(upd.result.get(), 0);
        release_connection(std::move(conn));
        co_return out;
    }

    release_connection(std::move(conn));
    out.status = LedgerStatus::DatabaseError;
    out.error_message = "Exceeded SERIALIZABLE retries settling payout";
    co_return out;
}

asio::awaitable<PayoutMutationResult> LedgerDb::handle_payout_failed(
    std::string reference,
    std::string reason,
    bool is_invalid_account,
    std::string fx_rate_ngn) {
    PayoutMutationResult out{};
    if (reference.empty()) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "reference is required";
        co_return out;
    }
    const std::string fx_rate = normalize_fx_rate(std::move(fx_rate_ngn));

    auto conn = co_await acquire_connection();
    if (!conn) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = "Failed to connect to PostgreSQL";
        co_return out;
    }

    for (int attempt = 0; attempt < kMaxSerializableRetries; ++attempt) {
        auto beg = co_await conn->async_exec("BEGIN ISOLATION LEVEL SERIALIZABLE");
        if (!beg.ok) {
            out.status = LedgerStatus::DatabaseError;
            out.error_message = beg.error;
            release_connection(std::move(conn));
            co_return out;
        }

        auto rollback_and_retry = [&](const std::string& err, const std::string& sqlstate) -> asio::awaitable<bool> {
            (void)co_await conn->async_exec("ROLLBACK");
            if (is_retryable_sqlstate(sqlstate)) {
                serializable_retry_count_.fetch_add(1, std::memory_order_relaxed);
                co_return true;
            }
            out.status = LedgerStatus::DatabaseError;
            out.error_message = err;
            release_connection(std::move(conn));
            co_return false;
        };

        const auto sel = co_await conn->async_exec_params(
            "SELECT id::text, creator_id::text, amount_kobo, amount_cents, currency, reference, "
            "transfer_code, status, attempts, funds_locked, "
            "to_char(next_retry_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), "
            "failure_reason, "
            "to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), "
            "to_char(updated_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') "
            "FROM payouts WHERE reference = $1 FOR UPDATE",
            {PgParam::text(reference)});
        if (!sel.ok) {
            if (co_await rollback_and_retry(sel.error, sel.sqlstate)) continue;
            co_return out;
        }
        if (PQntuples(sel.result.get()) == 0) {
            (void)co_await conn->async_exec("ROLLBACK");
            release_connection(std::move(conn));
            out.status = LedgerStatus::NotFound;
            out.error_message = "Payout reference not found";
            co_return out;
        }

        PayoutRecord rec = parse_payout_row(sel.result.get(), 0);
        if (rec.status == "PAID" || rec.status == "FAILED" || rec.status == "REVERSED") {
            (void)co_await conn->async_exec("COMMIT");
            release_connection(std::move(conn));
            out.status = LedgerStatus::Ok;
            out.idempotent_replay = true;
            out.payout = std::move(rec);
            co_return out;
        }

        const bool terminal_fail = is_invalid_account || rec.attempts >= 3;
        if (!terminal_fail) {
            // Transient bank error: generate a NEW reference and schedule exponential backoff.
            const std::string new_ref = "kbt_pay_" + generate_uuid_v4();
            const std::int64_t backoff_seconds =
                static_cast<std::int64_t>(1LL << std::clamp(rec.attempts, 0, 4)) * 300LL;
            const auto upd = co_await conn->async_exec_params(
                "UPDATE payouts SET status = 'QUEUED', reference = $2, transfer_code = '', "
                "failure_reason = $3, "
                "next_retry_at = NOW() + make_interval(secs => $4::double precision), "
                "updated_at = NOW() "
                "WHERE id = $1::uuid "
                "RETURNING id::text, creator_id::text, amount_kobo, amount_cents, currency, reference, "
                "transfer_code, status, attempts, funds_locked, "
                "to_char(next_retry_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), "
                "failure_reason, "
                "to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), "
                "to_char(updated_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"')",
                {
                    PgParam::text(rec.id),
                    PgParam::text(new_ref),
                    PgParam::text(reason),
                    PgParam::text(std::to_string(backoff_seconds)),
                });
            if (!upd.ok) {
                if (co_await rollback_and_retry(upd.error, upd.sqlstate)) continue;
                co_return out;
            }
            const auto com = co_await conn->async_exec("COMMIT");
            if (!com.ok) {
                if (co_await rollback_and_retry(com.error, com.sqlstate)) continue;
                co_return out;
            }
            out.status = LedgerStatus::Ok;
            out.payout = parse_payout_row(upd.result.get(), 0);
            release_connection(std::move(conn));
            co_return out;
        }

        std::string err;
        std::string sqlstate;
        if (rec.funds_locked) {
            const auto hold_id = co_await ensure_account_id(
                *conn, rec.creator_id, "CREATOR_PAYOUT_HOLD_" + rec.creator_id, "LIABILITY", err, sqlstate);
            if (!hold_id) {
                if (co_await rollback_and_retry(err, sqlstate)) continue;
                co_return out;
            }
            const auto payable_id = co_await ensure_account_id(
                *conn, rec.creator_id, "CREATOR_PAYABLE_" + rec.creator_id, "LIABILITY", err, sqlstate);
            if (!payable_id) {
                if (co_await rollback_and_retry(err, sqlstate)) continue;
                co_return out;
            }
            if (!co_await insert_journal_and_two_lines(
                    *conn,
                    "PAYOUT_REFUND",
                    "payout_refund_" + rec.id,
                    fx_rate,
                    "Refund payout_hold to creator payable after failure: " + reason,
                    *hold_id,
                    *payable_id,
                    rec.amount_cents,
                    err,
                    sqlstate)) {
                if (co_await rollback_and_retry(err, sqlstate)) continue;
                co_return out;
            }
        }

        if (is_invalid_account) {
            (void)co_await conn->async_exec_params(
                "UPDATE creator_bank_accounts SET status = 'NEEDS_UPDATE', updated_at = NOW() "
                "WHERE creator_id = $1::uuid",
                {PgParam::text(rec.creator_id)});
            (void)co_await conn->async_exec_params(
                "INSERT INTO notifications (user_id, message) VALUES ($1::uuid, $2)",
                {
                    PgParam::text(rec.creator_id),
                    PgParam::text("Your bank payout failed (" + reason +
                                  "). Funds were returned to your Creator Payable balance. Please update and re-verify your bank account."),
                });
            out.bank_needs_update = true;
        }

        const auto upd = co_await conn->async_exec_params(
            "UPDATE payouts SET status = 'FAILED', funds_locked = FALSE, failure_reason = $2, updated_at = NOW() "
            "WHERE id = $1::uuid "
            "RETURNING id::text, creator_id::text, amount_kobo, amount_cents, currency, reference, "
            "transfer_code, status, attempts, funds_locked, "
            "to_char(next_retry_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), "
            "failure_reason, "
            "to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), "
            "to_char(updated_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"')",
            {PgParam::text(rec.id), PgParam::text(reason)});
        if (!upd.ok) {
            if (co_await rollback_and_retry(upd.error, upd.sqlstate)) continue;
            co_return out;
        }

        const auto com = co_await conn->async_exec("COMMIT");
        if (!com.ok) {
            if (co_await rollback_and_retry(com.error, com.sqlstate)) continue;
            co_return out;
        }

        out.status = LedgerStatus::Ok;
        out.payout = parse_payout_row(upd.result.get(), 0);
        release_connection(std::move(conn));
        co_return out;
    }

    release_connection(std::move(conn));
    out.status = LedgerStatus::DatabaseError;
    out.error_message = "Exceeded SERIALIZABLE retries handling payout failure";
    co_return out;
}

asio::awaitable<PayoutMutationResult> LedgerDb::handle_payout_reversed(
    std::string reference,
    std::string reason,
    std::string fx_rate_ngn) {
    PayoutMutationResult out{};
    if (reference.empty()) {
        out.status = LedgerStatus::InvalidInput;
        out.error_message = "reference is required";
        co_return out;
    }
    const std::string fx_rate = normalize_fx_rate(std::move(fx_rate_ngn));

    auto conn = co_await acquire_connection();
    if (!conn) {
        out.status = LedgerStatus::DatabaseError;
        out.error_message = "Failed to connect to PostgreSQL";
        co_return out;
    }

    for (int attempt = 0; attempt < kMaxSerializableRetries; ++attempt) {
        auto beg = co_await conn->async_exec("BEGIN ISOLATION LEVEL SERIALIZABLE");
        if (!beg.ok) {
            out.status = LedgerStatus::DatabaseError;
            out.error_message = beg.error;
            release_connection(std::move(conn));
            co_return out;
        }

        auto rollback_and_retry = [&](const std::string& err, const std::string& sqlstate) -> asio::awaitable<bool> {
            (void)co_await conn->async_exec("ROLLBACK");
            if (is_retryable_sqlstate(sqlstate)) {
                serializable_retry_count_.fetch_add(1, std::memory_order_relaxed);
                co_return true;
            }
            out.status = LedgerStatus::DatabaseError;
            out.error_message = err;
            release_connection(std::move(conn));
            co_return false;
        };

        const auto sel = co_await conn->async_exec_params(
            "SELECT id::text, creator_id::text, amount_kobo, amount_cents, currency, reference, "
            "transfer_code, status, attempts, funds_locked, "
            "to_char(next_retry_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), "
            "failure_reason, "
            "to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), "
            "to_char(updated_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') "
            "FROM payouts WHERE reference = $1 FOR UPDATE",
            {PgParam::text(reference)});
        if (!sel.ok) {
            if (co_await rollback_and_retry(sel.error, sel.sqlstate)) continue;
            co_return out;
        }
        if (PQntuples(sel.result.get()) == 0) {
            (void)co_await conn->async_exec("ROLLBACK");
            release_connection(std::move(conn));
            out.status = LedgerStatus::NotFound;
            out.error_message = "Payout reference not found";
            co_return out;
        }

        PayoutRecord rec = parse_payout_row(sel.result.get(), 0);
        if (rec.status == "REVERSED") {
            (void)co_await conn->async_exec("COMMIT");
            release_connection(std::move(conn));
            out.status = LedgerStatus::Ok;
            out.idempotent_replay = true;
            out.payout = std::move(rec);
            co_return out;
        }

        std::string err;
        std::string sqlstate;
        const auto payable_id = co_await ensure_account_id(
            *conn, rec.creator_id, "CREATOR_PAYABLE_" + rec.creator_id, "LIABILITY", err, sqlstate);
        if (!payable_id) {
            if (co_await rollback_and_retry(err, sqlstate)) continue;
            co_return out;
        }

        if (rec.status == "PAID") {
            const auto cash_id = co_await ensure_account_id(
                *conn, std::nullopt, "SYS_PAYSTACK_CASH", "ASSET", err, sqlstate);
            if (!cash_id) {
                if (co_await rollback_and_retry(err, sqlstate)) continue;
                co_return out;
            }
            if (!co_await insert_journal_and_two_lines(
                    *conn,
                    "PAYOUT_REVERSAL",
                    "payout_reversal_" + rec.id,
                    fx_rate,
                    "Reverse settled payout to creator payable: " + reason,
                    *cash_id,
                    *payable_id,
                    rec.amount_cents,
                    err,
                    sqlstate)) {
                if (co_await rollback_and_retry(err, sqlstate)) continue;
                co_return out;
            }
        } else if (rec.funds_locked) {
            const auto hold_id = co_await ensure_account_id(
                *conn, rec.creator_id, "CREATOR_PAYOUT_HOLD_" + rec.creator_id, "LIABILITY", err, sqlstate);
            if (!hold_id) {
                if (co_await rollback_and_retry(err, sqlstate)) continue;
                co_return out;
            }
            if (!co_await insert_journal_and_two_lines(
                    *conn,
                    "PAYOUT_REVERSAL",
                    "payout_reversal_" + rec.id,
                    fx_rate,
                    "Reverse locked payout_hold to creator payable: " + reason,
                    *hold_id,
                    *payable_id,
                    rec.amount_cents,
                    err,
                    sqlstate)) {
                if (co_await rollback_and_retry(err, sqlstate)) continue;
                co_return out;
            }
        }

        (void)co_await conn->async_exec_params(
            "UPDATE creator_bank_accounts SET status = 'NEEDS_UPDATE', updated_at = NOW() "
            "WHERE creator_id = $1::uuid",
            {PgParam::text(rec.creator_id)});
        (void)co_await conn->async_exec_params(
            "INSERT INTO notifications (user_id, message) VALUES ($1::uuid, $2)",
            {
                PgParam::text(rec.creator_id),
                PgParam::text("Your bank payout was reversed (" + reason +
                              "). Funds were refunded to your Creator Payable balance. Please update your bank account details."),
            });

        const auto upd = co_await conn->async_exec_params(
            "UPDATE payouts SET status = 'REVERSED', funds_locked = FALSE, failure_reason = $2, updated_at = NOW() "
            "WHERE id = $1::uuid "
            "RETURNING id::text, creator_id::text, amount_kobo, amount_cents, currency, reference, "
            "transfer_code, status, attempts, funds_locked, "
            "to_char(next_retry_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), "
            "failure_reason, "
            "to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), "
            "to_char(updated_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"')",
            {PgParam::text(rec.id), PgParam::text(reason)});
        if (!upd.ok) {
            if (co_await rollback_and_retry(upd.error, upd.sqlstate)) continue;
            co_return out;
        }

        const auto com = co_await conn->async_exec("COMMIT");
        if (!com.ok) {
            if (co_await rollback_and_retry(com.error, com.sqlstate)) continue;
            co_return out;
        }

        out.status = LedgerStatus::Ok;
        out.bank_needs_update = true;
        out.payout = parse_payout_row(upd.result.get(), 0);
        release_connection(std::move(conn));
        co_return out;
    }

    release_connection(std::move(conn));
    out.status = LedgerStatus::DatabaseError;
    out.error_message = "Exceeded SERIALIZABLE retries reversing payout";
    co_return out;
}

asio::awaitable<std::vector<PayoutRecord>> LedgerDb::list_stuck_submitting_payouts(
    std::int64_t timeout_seconds) {
    std::vector<PayoutRecord> out;
    auto conn = co_await acquire_connection();
    if (!conn) {
        co_return out;
    }

    const auto q = co_await conn->async_exec_params(
        "SELECT p.id::text, p.creator_id::text, p.amount_kobo, p.amount_cents, p.currency, p.reference, "
        "p.transfer_code, p.status, p.attempts, p.funds_locked, "
        "to_char(p.next_retry_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), "
        "p.failure_reason, "
        "to_char(p.created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), "
        "to_char(p.updated_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), "
        "COALESCE(cba.recipient_code, '') "
        "FROM payouts p "
        "LEFT JOIN creator_bank_accounts cba ON cba.creator_id = p.creator_id "
        "WHERE p.status = 'SUBMITTING' "
        "  AND p.updated_at <= NOW() - make_interval(secs => $1::double precision) "
        "ORDER BY p.updated_at ASC LIMIT 25",
        {PgParam::text(std::to_string(std::max<std::int64_t>(0, timeout_seconds)))});
    release_connection(std::move(conn));

    if (!q.ok) {
        co_return out;
    }
    const int n = PQntuples(q.result.get());
    out.reserve(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i) {
        out.push_back(parse_payout_row(q.result.get(), i));
    }
    co_return out;
}

asio::awaitable<std::vector<PayoutRecord>> LedgerDb::list_stale_pending_payouts(
    std::int64_t min_age_seconds) {
    std::vector<PayoutRecord> out;
    auto conn = co_await acquire_connection();
    if (!conn) {
        co_return out;
    }

    const auto q = co_await conn->async_exec_params(
        "SELECT p.id::text, p.creator_id::text, p.amount_kobo, p.amount_cents, p.currency, p.reference, "
        "p.transfer_code, p.status, p.attempts, p.funds_locked, "
        "to_char(p.next_retry_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), "
        "p.failure_reason, "
        "to_char(p.created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), "
        "to_char(p.updated_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), "
        "COALESCE(cba.recipient_code, '') "
        "FROM payouts p "
        "LEFT JOIN creator_bank_accounts cba ON cba.creator_id = p.creator_id "
        "WHERE p.status = 'PENDING' "
        "  AND p.updated_at <= NOW() - make_interval(secs => $1::double precision) "
        "ORDER BY p.updated_at ASC LIMIT 50",
        {PgParam::text(std::to_string(std::max<std::int64_t>(0, min_age_seconds)))});
    release_connection(std::move(conn));

    if (!q.ok) {
        co_return out;
    }
    const int n = PQntuples(q.result.get());
    out.reserve(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i) {
        out.push_back(parse_payout_row(q.result.get(), i));
    }
    co_return out;
}

} // namespace control_plane
