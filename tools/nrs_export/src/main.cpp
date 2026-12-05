#include "nrs_export/nrs_calculator.hpp"

#include <libpq-fe.h>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <vector>

namespace {

struct PgConnDeleter {
    void operator()(PGconn* conn) const noexcept {
        if (conn != nullptr) {
            PQfinish(conn);
        }
    }
};

struct PgResultDeleter {
    void operator()(PGresult* res) const noexcept {
        if (res != nullptr) {
            PQclear(res);
        }
    }
};

using PgConnPtr = std::unique_ptr<PGconn, PgConnDeleter>;
using PgResultPtr = std::unique_ptr<PGresult, PgResultDeleter>;

std::string get_env_or(const char* name, std::string_view fallback) {
#if defined(_MSC_VER)
    char* raw = nullptr;
    std::size_t len = 0;
    if (_dupenv_s(&raw, &len, name) == 0 && raw != nullptr) {
        std::string value(raw);
        std::free(raw);
        if (!value.empty()) {
            return value;
        }
    }
#else
    if (const char* raw = std::getenv(name); raw != nullptr && *raw != '\0') {
        return std::string(raw);
    }
#endif
    return std::string(fallback);
}

std::optional<std::int64_t> parse_i64(std::string_view text) noexcept {
    if (text.empty()) {
        return std::nullopt;
    }
    std::int64_t value = 0;
    const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (ec != std::errc{} || ptr != text.data() + text.size()) {
        return std::nullopt;
    }
    return value;
}

void print_usage(const char* argv0) {
    std::cout << "Usage: " << (argv0 ? argv0 : "kaarbit-nrs-export")
              << " [--conninfo <libpq_conninfo>] [--out-dir <directory>]\n"
              << "Defaults:\n"
              << "  --conninfo  $KAARBIT_PG_CONNINFO or \"host=127.0.0.1 port=5432 dbname=kaarbit user=postgres\"\n"
              << "  --out-dir   .\n";
}

} // namespace

int main(int argc, char** argv) {
    try {
        std::string conninfo = get_env_or(
            "KAARBIT_PG_CONNINFO",
            "host=127.0.0.1 port=5432 dbname=kaarbit user=postgres");
        std::filesystem::path out_dir = ".";

        for (int i = 1; i < argc; ++i) {
            const std::string_view arg(argv[i]);
            if (arg == "-h" || arg == "--help") {
                print_usage(argv[0]);
                return 0;
            }
            if (arg == "--conninfo" && i + 1 < argc) {
                conninfo = argv[++i];
            } else if (arg == "--out-dir" && i + 1 < argc) {
                out_dir = argv[++i];
            } else {
                std::cerr << "Unknown or incomplete argument: " << arg << '\n';
                print_usage(argv[0]);
                return 1;
            }
        }

        std::error_code dir_ec;
        std::filesystem::create_directories(out_dir, dir_ec);
        if (dir_ec) {
            std::cerr << "Failed to create output directory " << out_dir << ": " << dir_ec.message() << '\n';
            return 1;
        }

        PgConnPtr conn(PQconnectdb(conninfo.c_str()));
        if (!conn || PQstatus(conn.get()) != CONNECTION_OK) {
            std::cerr << "PostgreSQL connection failed: "
                      << (conn ? PQerrorMessage(conn.get()) : "out of memory") << '\n';
            return 1;
        }

        // Snapshot isolation so all exported CSVs & compliance metrics agree on one point in time.
        PgResultPtr begin_res(PQexec(conn.get(), "BEGIN TRANSACTION ISOLATION LEVEL REPEATABLE READ READ ONLY"));
        if (!begin_res || PQresultStatus(begin_res.get()) != PGRES_COMMAND_OK) {
            std::cerr << "Failed to start REPEATABLE READ transaction: "
                      << PQerrorMessage(conn.get()) << '\n';
            return 1;
        }

        // 1. Fetch General Ledger lines + rolling 12-month flag + UTC timestamp.
        PgResultPtr gl_res(PQexec(
            conn.get(),
            "SELECT "
            "  TO_CHAR(je.created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') AS entry_date, "
            "  je.id::text AS journal_entry_id, "
            "  je.reference_type, "
            "  je.reference_id, "
            "  a.code AS account_code, "
            "  a.type::text AS account_type, "
            "  ll.amount_cents::text, "
            "  je.fx_rate_ngn::text, "
            "  je.description, "
            "  CASE WHEN je.created_at >= NOW() - INTERVAL '12 months' THEN 1 ELSE 0 END AS in_12m, "
            "  TO_CHAR(je.created_at AT TIME ZONE 'UTC', 'YYYY-MM') AS month_yyyy_mm, "
            "  TO_CHAR(NOW() AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') AS snapshot_utc "
            "FROM ledger_lines ll "
            "JOIN journal_entries je ON je.id = ll.journal_entry_id "
            "JOIN accounts a ON a.id = ll.account_id "
            "ORDER BY je.created_at ASC, je.id ASC, ll.id ASC"));
        if (!gl_res || PQresultStatus(gl_res.get()) != PGRES_TUPLES_OK) {
            std::cerr << "General ledger query failed: " << PQerrorMessage(conn.get()) << '\n';
            return 1;
        }

        std::string snapshot_utc = "1970-01-01T00:00:00Z";
        const int gl_rows_count = PQntuples(gl_res.get());
        if (gl_rows_count > 0) {
            snapshot_utc = PQgetvalue(gl_res.get(), 0, 11);
        } else {
            PgResultPtr now_res(PQexec(conn.get(), "SELECT TO_CHAR(NOW() AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"')"));
            if (now_res && PQresultStatus(now_res.get()) == PGRES_TUPLES_OK && PQntuples(now_res.get()) == 1) {
                snapshot_utc = PQgetvalue(now_res.get(), 0, 0);
            }
        }

        std::vector<nrs_export::GeneralLedgerRow> gl_rows;
        gl_rows.reserve(static_cast<std::size_t>(gl_rows_count));

        std::unordered_map<std::string, std::int64_t> per_journal_sum;
        nrs_export::LedgerParityAudit parity{};
        parity.total_ledger_lines = gl_rows_count;

        nrs_export::PnlReportData pnl{};
        std::int64_t rolling_12m_recognized_kobo = 0;
        std::int64_t rolling_12m_mor_settlements_kobo = 0;

        // Aggregate creator payouts and monthly royalty accruals for WHT flagging.
        // Key: (source, account_code, month_yyyy_mm)
        using PartyMonthKey = std::tuple<std::string, std::string, std::string>;
        std::map<PartyMonthKey, std::pair<std::int64_t, std::int64_t>> creator_monthly_totals;

        for (int row = 0; row < gl_rows_count; ++row) {
            const std::string entry_date = PQgetvalue(gl_res.get(), row, 0);
            const std::string je_id = PQgetvalue(gl_res.get(), row, 1);
            const std::string ref_type = PQgetvalue(gl_res.get(), row, 2);
            const std::string ref_id = PQgetvalue(gl_res.get(), row, 3);
            const std::string acct_code = PQgetvalue(gl_res.get(), row, 4);
            const std::string acct_type = PQgetvalue(gl_res.get(), row, 5);
            const auto amount_cents_opt = parse_i64(PQgetvalue(gl_res.get(), row, 6));
            const std::string fx_rate_str = PQgetvalue(gl_res.get(), row, 7);
            const auto fx_scaled_opt = nrs_export::parse_fx_rate_scaled_1e4(fx_rate_str);
            const std::string desc = PQgetvalue(gl_res.get(), row, 8);
            const bool in_12m = (std::string_view(PQgetvalue(gl_res.get(), row, 9)) == "1");
            const std::string month_yyyy_mm = PQgetvalue(gl_res.get(), row, 10);

            if (!amount_cents_opt || !fx_scaled_opt) {
                std::cerr << "Invalid numeric value in ledger row " << row << '\n';
                return 1;
            }

            const std::int64_t amount_cents = *amount_cents_opt;
            const std::int64_t fx_scaled = *fx_scaled_opt;

            const std::int64_t debit_cents = (amount_cents > 0LL) ? amount_cents : 0LL;
            const std::int64_t credit_cents = (amount_cents < 0LL) ? (-amount_cents) : 0LL;
            const std::int64_t debit_kobo = nrs_export::usd_cents_to_ngn_kobo(debit_cents, fx_scaled);
            const std::int64_t credit_kobo = nrs_export::usd_cents_to_ngn_kobo(credit_cents, fx_scaled);
            const std::int64_t net_kobo = debit_kobo - credit_kobo;

            gl_rows.push_back(nrs_export::GeneralLedgerRow{
                .entry_date = entry_date,
                .journal_entry_id = je_id,
                .reference_type = ref_type,
                .reference_id = ref_id,
                .account_code = acct_code,
                .account_type = acct_type,
                .debit_usd_cents = debit_cents,
                .credit_usd_cents = credit_cents,
                .net_usd_cents = amount_cents,
                .fx_rate_ngn = fx_rate_str,
                .debit_ngn_kobo = debit_kobo,
                .credit_ngn_kobo = credit_kobo,
                .net_ngn_kobo = net_kobo,
                .description = desc,
            });

            per_journal_sum[je_id] += amount_cents;
            parity.global_sum_usd_cents += amount_cents;
            parity.total_debit_usd_cents += debit_cents;
            parity.total_credit_usd_cents += credit_cents;
            parity.total_debit_ngn_kobo += debit_kobo;
            parity.total_credit_ngn_kobo += credit_kobo;

            // P&L & IFRS-for-SMEs classification.
            if (ref_type == "WALLET_TOPUP" &&
                (acct_code == "SYS_PADDLE_CASH" || acct_code == "SYS_PAYSTACK_CASH") &&
                amount_cents > 0LL) {
                pnl.mor_cash_settlements_usd_cents += amount_cents;
                pnl.mor_cash_settlements_ngn_kobo += debit_kobo;
                if (in_12m) {
                    rolling_12m_mor_settlements_kobo += debit_kobo;
                }
            } else if (ref_type == "PACK_PURCHASE" &&
                       std::string_view(acct_code).starts_with("USER_WALLET_") &&
                       amount_cents > 0LL) {
                pnl.gross_revenue_usd_cents += amount_cents;
                pnl.gross_revenue_ngn_kobo += debit_kobo;
                if (in_12m) {
                    rolling_12m_recognized_kobo += debit_kobo;
                }
            } else if (ref_type == "PACK_PURCHASE" &&
                       std::string_view(acct_code).starts_with("CREATOR_PAYABLE_") &&
                       amount_cents < 0LL) {
                pnl.creator_royalties_cogs_usd_cents += credit_cents;
                pnl.creator_royalties_cogs_ngn_kobo += credit_kobo;
                auto& entry = creator_monthly_totals[{"CREATOR_ROYALTY_ACCRUAL", acct_code, month_yyyy_mm}];
                entry.first += credit_cents;
                entry.second += credit_kobo;
            } else if (ref_type == "RELAY_REWARD" && acct_code == "SYS_REV_FEE" && amount_cents > 0LL) {
                pnl.relay_incentives_cogs_usd_cents += amount_cents;
                pnl.relay_incentives_cogs_ngn_kobo += debit_kobo;
            } else if (ref_type == "CREATOR_PAYOUT" &&
                       std::string_view(acct_code).starts_with("CREATOR_PAYABLE_") &&
                       amount_cents > 0LL) {
                auto& entry = creator_monthly_totals[{"CREATOR_PAYOUT", acct_code, month_yyyy_mm}];
                entry.first += debit_cents;
                entry.second += debit_kobo;
            }

            if (std::string_view(acct_code).starts_with("USER_WALLET_")) {
                pnl.deferred_wallet_liability_usd_cents += (-amount_cents);
                pnl.deferred_wallet_liability_ngn_kobo += (-net_kobo);
            }
        }

        parity.total_journal_entries = static_cast<std::int64_t>(per_journal_sum.size());
        for (const auto& [je_id, sum] : per_journal_sum) {
            (void)je_id;
            if (sum != 0LL) {
                ++parity.unbalanced_journal_count;
            }
        }
        parity.balanced =
            (parity.global_sum_usd_cents == 0LL) &&
            (parity.unbalanced_journal_count == 0LL) &&
            (parity.total_debit_usd_cents == parity.total_credit_usd_cents);

        if (!parity.balanced) {
            std::cerr << "CRITICAL AUDIT FAILURE: Double-entry ledger is unbalanced! "
                      << "global_sum_usd_cents=" << parity.global_sum_usd_cents
                      << ", unbalanced_journal_count=" << parity.unbalanced_journal_count << '\n';
            return 2;
        }

        // 2. Fetch Operating Expenses (each row converted using its own fx_rate_ngn).
        PgResultPtr opex_res(PQexec(
            conn.get(),
            "SELECT "
            "  category, "
            "  vendor_name, "
            "  COALESCE(TRIM(vendor_tin), '') AS vendor_tin, "
            "  amount_cents::text, "
            "  fx_rate_ngn::text, "
            "  TO_CHAR(incurred_at AT TIME ZONE 'UTC', 'YYYY-MM') AS month_yyyy_mm "
            "FROM operating_expenses "
            "ORDER BY incurred_at ASC, id ASC"));
        if (!opex_res || PQresultStatus(opex_res.get()) != PGRES_TUPLES_OK) {
            std::cerr << "Operating expenses query failed: " << PQerrorMessage(conn.get()) << '\n';
            return 1;
        }

        std::map<std::string, std::pair<std::int64_t, std::int64_t>> opex_cat_map;
        using VendorMonthKey = std::tuple<std::string, std::string, std::string>;
        std::map<VendorMonthKey, std::pair<std::int64_t, std::int64_t>> opex_vendor_map;

        const int opex_count = PQntuples(opex_res.get());
        for (int row = 0; row < opex_count; ++row) {
            const std::string category = PQgetvalue(opex_res.get(), row, 0);
            const std::string vendor_name = PQgetvalue(opex_res.get(), row, 1);
            const std::string vendor_tin = PQgetvalue(opex_res.get(), row, 2);
            const auto amount_cents_opt = parse_i64(PQgetvalue(opex_res.get(), row, 3));
            const auto fx_scaled_opt = nrs_export::parse_fx_rate_scaled_1e4(PQgetvalue(opex_res.get(), row, 4));
            const std::string month_yyyy_mm = PQgetvalue(opex_res.get(), row, 5);

            if (!amount_cents_opt || !fx_scaled_opt) {
                std::cerr << "Invalid numeric value in operating_expenses row " << row << '\n';
                return 1;
            }

            const std::int64_t usd_cents = *amount_cents_opt;
            const std::int64_t ngn_kobo = nrs_export::usd_cents_to_ngn_kobo(usd_cents, *fx_scaled_opt);

            auto& cat_entry = opex_cat_map[category];
            cat_entry.first += usd_cents;
            cat_entry.second += ngn_kobo;

            pnl.total_opex_usd_cents += usd_cents;
            pnl.total_opex_ngn_kobo += ngn_kobo;

            auto& vend_entry = opex_vendor_map[{vendor_name, vendor_tin, month_yyyy_mm}];
            vend_entry.first += usd_cents;
            vend_entry.second += ngn_kobo;
        }

        (void)PQexec(conn.get(), "COMMIT");

        for (const auto& [category, totals] : opex_cat_map) {
            pnl.opex_by_category.push_back(nrs_export::OpexCategoryTotal{
                .category = category,
                .amount_usd_cents = totals.first,
                .amount_ngn_kobo = totals.second,
            });
        }

        pnl.gross_profit_usd_cents =
            pnl.gross_revenue_usd_cents - pnl.creator_royalties_cogs_usd_cents - pnl.relay_incentives_cogs_usd_cents;
        pnl.gross_profit_ngn_kobo =
            pnl.gross_revenue_ngn_kobo - pnl.creator_royalties_cogs_ngn_kobo - pnl.relay_incentives_cogs_ngn_kobo;

        pnl.net_taxable_profit_usd_cents = pnl.gross_profit_usd_cents - pnl.total_opex_usd_cents;
        pnl.net_taxable_profit_ngn_kobo = pnl.gross_profit_ngn_kobo - pnl.total_opex_ngn_kobo;

        std::vector<nrs_export::WhtMonthlyRecord> wht_records;
        for (const auto& [key, totals] : opex_vendor_map) {
            wht_records.push_back(nrs_export::WhtMonthlyRecord{
                .source = "OPERATING_EXPENSE",
                .party_name = std::get<0>(key),
                .vendor_tin = std::get<1>(key),
                .month_yyyy_mm = std::get<2>(key),
                .amount_usd_cents = totals.first,
                .amount_ngn_kobo = totals.second,
            });
        }
        for (const auto& [key, totals] : creator_monthly_totals) {
            wht_records.push_back(nrs_export::WhtMonthlyRecord{
                .source = std::get<0>(key),
                .party_name = std::get<1>(key),
                .vendor_tin = "",
                .month_yyyy_mm = std::get<2>(key),
                .amount_usd_cents = totals.first,
                .amount_ngn_kobo = totals.second,
            });
        }

        const std::int64_t rolling_gross_kobo =
            std::max(rolling_12m_recognized_kobo, rolling_12m_mor_settlements_kobo);

        nrs_export::ComplianceSummary summary{
            .generated_at_utc = snapshot_utc,
            .ledger_parity = parity,
            .rolling_12m_recognized_turnover_ngn_kobo = rolling_12m_recognized_kobo,
            .rolling_12m_mor_settlements_ngn_kobo = rolling_12m_mor_settlements_kobo,
            .rolling_12m_gross_turnover_ngn_kobo = rolling_gross_kobo,
            .rolling_12m_gross_turnover_ngn = nrs_export::format_minor_units(rolling_gross_kobo),
            .thresholds = nrs_export::evaluate_thresholds(rolling_gross_kobo),
            .wht_flags = nrs_export::evaluate_wht_flags(wht_records),
        };

        const auto pnl_path = out_dir / "pnl_report.csv";
        const auto gl_path = out_dir / "general_ledger.csv";
        const auto json_path = out_dir / "compliance_summary.json";
        const auto csv_summary_path = out_dir / "compliance_summary.csv";

        std::string write_err;
        if (!nrs_export::write_pnl_csv(pnl_path, pnl, write_err) ||
            !nrs_export::write_general_ledger_csv(gl_path, gl_rows, parity, write_err) ||
            !nrs_export::write_compliance_summary_json(json_path, summary, write_err) ||
            !nrs_export::write_compliance_summary_csv(csv_summary_path, summary, write_err)) {
            std::cerr << write_err << '\n';
            return 1;
        }

        std::cout << "=== KAARBIT NRS / CAC IFRS-for-SMEs Export (" << snapshot_utc << ") ===\n"
                  << "Ledger Parity     : BALANCED (" << parity.total_journal_entries
                  << " journal entries, " << parity.total_ledger_lines
                  << " lines, SUM=" << parity.global_sum_usd_cents << " cents)\n"
                  << "Gross Revenue     : $" << nrs_export::format_minor_units(pnl.gross_revenue_usd_cents)
                  << " | NGN " << nrs_export::format_minor_units(pnl.gross_revenue_ngn_kobo) << '\n'
                  << "Creator Royalties : -$" << nrs_export::format_minor_units(pnl.creator_royalties_cogs_usd_cents)
                  << " | -NGN " << nrs_export::format_minor_units(pnl.creator_royalties_cogs_ngn_kobo) << '\n'
                  << "Relay Incentives  : -$" << nrs_export::format_minor_units(pnl.relay_incentives_cogs_usd_cents)
                  << " | -NGN " << nrs_export::format_minor_units(pnl.relay_incentives_cogs_ngn_kobo) << '\n'
                  << "Operating Expenses: -$" << nrs_export::format_minor_units(pnl.total_opex_usd_cents)
                  << " | -NGN " << nrs_export::format_minor_units(pnl.total_opex_ngn_kobo) << '\n'
                  << "Net Taxable Profit: $" << nrs_export::format_minor_units(pnl.net_taxable_profit_usd_cents)
                  << " | NGN " << nrs_export::format_minor_units(pnl.net_taxable_profit_ngn_kobo) << '\n'
                  << "Rolling 12M Gross : NGN " << summary.rolling_12m_gross_turnover_ngn << '\n'
                  << "Threshold Watchdog:\n";
        for (const auto& t : summary.thresholds) {
            std::cout << "  - [" << t.status << "] " << t.name
                      << " (" << t.utilization_pct << " of NGN " << t.threshold_ngn << ")\n";
        }
        std::cout << "WHT Compliance Flags (" << summary.wht_flags.size() << "):\n";
        for (const auto& w : summary.wht_flags) {
            std::cout << "  - [" << w.reason << "] " << w.source << " | " << w.party_name
                      << " | month=" << w.month_yyyy_mm << " | NGN " << w.amount_ngn << '\n';
        }
        std::cout << "Outputs written to: " << std::filesystem::absolute(out_dir).string() << '\n';
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "Fatal NRS export error: " << ex.what() << '\n';
        return 1;
    }
}
