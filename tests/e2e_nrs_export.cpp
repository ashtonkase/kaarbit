#include "nrs_export/nrs_calculator.hpp"

#include <glaze/json.hpp>
#include <libpq-fe.h>

#ifdef _WIN32
#include <windows.h>
#endif

#include <charconv>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace {

void require(bool condition, std::string_view message) {
    if (!condition) {
        throw std::runtime_error("ASSERTION FAILED: " + std::string(message));
    }
}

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

std::vector<std::string> parse_csv_line(std::string_view line) {
    std::vector<std::string> fields;
    std::string cur;
    bool in_quotes = false;
    for (std::size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (in_quotes) {
            if (c == '"') {
                if (i + 1U < line.size() && line[i + 1U] == '"') {
                    cur.push_back('"');
                    ++i;
                } else {
                    in_quotes = false;
                }
            } else {
                cur.push_back(c);
            }
        } else {
            if (c == '"') {
                in_quotes = true;
            } else if (c == ',') {
                fields.push_back(std::move(cur));
                cur.clear();
            } else if (c != '\r') {
                cur.push_back(c);
            }
        }
    }
    fields.push_back(std::move(cur));
    return fields;
}

std::vector<std::vector<std::string>> read_csv_file(const std::filesystem::path& path) {
    std::ifstream ifs(path);
    require(static_cast<bool>(ifs), "Failed to open generated CSV: " + path.string());
    std::vector<std::vector<std::string>> rows;
    std::string line;
    while (std::getline(ifs, line)) {
        if (!line.empty()) {
            rows.push_back(parse_csv_line(line));
        }
    }
    return rows;
}

std::string read_text_file(const std::filesystem::path& path) {
    std::ifstream ifs(path, std::ios::binary);
    require(static_cast<bool>(ifs), "Failed to open generated file: " + path.string());
    return std::string((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
}

int run_cli_process(const std::filesystem::path& exe_path, const std::string& args) {
#ifdef _WIN32
    std::string cmd = "\"" + exe_path.string() + "\" " + args;
    STARTUPINFOA si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::vector<char> cmd_buf(cmd.begin(), cmd.end());
    cmd_buf.push_back('\0');

    const BOOL ok = CreateProcessA(
        nullptr,
        cmd_buf.data(),
        nullptr,
        nullptr,
        FALSE,
        0,
        nullptr,
        nullptr,
        &si,
        &pi);
    require(ok != FALSE, "CreateProcessA failed for " + exe_path.string());

    const DWORD wait_rc = WaitForSingleObject(pi.hProcess, 30000);
    require(wait_rc == WAIT_OBJECT_0, "kaarbit-nrs-export timed out");

    DWORD exit_code = 1;
    require(GetExitCodeProcess(pi.hProcess, &exit_code) != FALSE, "GetExitCodeProcess failed");
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return static_cast<int>(exit_code);
#else
    const std::string cmd = "\"" + exe_path.string() + "\" " + args;
    return std::system(cmd.c_str());
#endif
}

void test_integer_fx_and_thresholds() {
    // 1. Exact fixed-point FX conversion (half-up rounding, zero floats).
    const auto fx_1600 = nrs_export::parse_fx_rate_scaled_1e4("1600.0000");
    require(fx_1600.has_value() && *fx_1600 == 16000000LL, "FX 1600.0000 parse mismatch");
    require(nrs_export::usd_cents_to_ngn_kobo(1000LL, *fx_1600) == 1600000LL,
            "$10.00 @ 1600 must be 16,000.00 NGN (1,600,000 kobo)");

    const auto fx_frac = nrs_export::parse_fx_rate_scaled_1e4("1543.255");
    require(fx_frac.has_value() && *fx_frac == 15432550LL, "FX 1543.255 parse mismatch");
    // 100 cents ($1.00) * 1543.2550 = 1543.255 NGN = 154325.5 kobo -> 154326 kobo
    require(nrs_export::usd_cents_to_ngn_kobo(100LL, *fx_frac) == 154326LL,
            "Fractional FX half-up rounding mismatch");

    // 2. Threshold watchdog boundaries (N50M VAT, N100M CIT, N120M CAMA).
    {
        const auto t0 = nrs_export::evaluate_thresholds(0LL);
        require(t0.size() == 3U && t0[0].status == "OK" && t0[1].status == "OK" && t0[2].status == "OK",
                "0 NGN turnover must be OK");

        const auto t_39m = nrs_export::evaluate_thresholds(39'999'999LL * 100LL);
        require(t_39m[0].status == "OK", "39.99M NGN must be OK for VAT");

        const auto t_40m = nrs_export::evaluate_thresholds(40'000'000LL * 100LL);
        require(t_40m[0].code == "VAT_50M" && t_40m[0].status == "WARNING_PROXIMITY",
                "40M NGN (80%) must trigger WARNING_PROXIMITY for VAT_50M");
        require(t_40m[1].status == "OK", "40M NGN must be OK for CIT_SMALL_COMPANY_100M");

        const auto t_50m = nrs_export::evaluate_thresholds(50'000'000LL * 100LL);
        require(t_50m[0].status == "BREACHED", "50M NGN must BREACH VAT_50M");

        const auto t_80m = nrs_export::evaluate_thresholds(80'000'000LL * 100LL);
        require(t_80m[0].status == "BREACHED" && t_80m[1].status == "WARNING_PROXIMITY",
                "80M NGN must trigger WARNING_PROXIMITY for CIT_SMALL_COMPANY_100M");

        const auto t_100m = nrs_export::evaluate_thresholds(100'000'000LL * 100LL);
        require(t_100m[1].status == "BREACHED" && t_100m[2].status == "WARNING_PROXIMITY",
                "100M NGN must BREACH CIT_100M and warn on CAMA_120M");

        const auto t_120m = nrs_export::evaluate_thresholds(120'000'000LL * 100LL);
        require(t_120m[2].status == "BREACHED", "120M NGN must BREACH CAMA_AUDIT_EXEMPTION_120M");
    }

    // 3. WHT boundary tests (exact 2,000,000.00 NGN vs 2,000,000.01 NGN and missing TIN).
    {
        const std::vector<nrs_export::WhtMonthlyRecord> recs = {
            {"OPERATING_EXPENSE", "Exact2MWithTin", "TIN-111", "2026-12", 125000LL, 200'000'000LL},
            {"OPERATING_EXPENSE", "Over2MWithTin", "TIN-222", "2026-12", 125001LL, 200'000'001LL},
            {"OPERATING_EXPENSE", "SmallNoTin", "", "2026-12", 1000LL, 160'000LL},
        };
        const auto flags = nrs_export::evaluate_wht_flags(recs);
        require(flags.size() == 2U, "Expected exactly 2 WHT flags");
        require(flags[0].party_name == "Over2MWithTin" && flags[0].exceeds_2m_monthly && !flags[0].missing_tin,
                "Over 2M vendor must be flagged EXCEEDS_2M_NGN_MONTHLY");
        require(flags[1].party_name == "SmallNoTin" && flags[1].missing_tin && !flags[1].exceeds_2m_monthly,
                "Missing TIN vendor must be flagged MISSING_TIN");
    }
}

void test_live_cli_export(const std::filesystem::path& cli_exe) {
    const std::string conninfo = "host=127.0.0.1 port=5432 dbname=kaarbit user=postgres";
    PgConnPtr conn(PQconnectdb(conninfo.c_str()));
    require(conn && PQstatus(conn.get()) == CONNECTION_OK, "Failed to connect to PostgreSQL kaarbit");

    struct OpexGuard {
        PGconn* c{nullptr};
        ~OpexGuard() {
            if (c) {
                PgResultPtr res(PQexec(c, "DELETE FROM operating_expenses WHERE vendor_name LIKE '__test_nrs_%'"));
            }
        }
    } opex_guard{conn.get()};

    // Clean any leftover test rows first, then insert 3 deterministic test rows.
    {
        PgResultPtr del_res(PQexec(conn.get(), "DELETE FROM operating_expenses WHERE vendor_name LIKE '__test_nrs_%'"));
        require(del_res && PQresultStatus(del_res.get()) == PGRES_COMMAND_OK, "Failed pre-clean of test opex");

        PgResultPtr ins_res(PQexec(
            conn.get(),
            "INSERT INTO operating_expenses (category, vendor_name, vendor_tin, amount_cents, fx_rate_ngn) VALUES "
            "('VPS', '__test_nrs_hetzner_ok', 'TIN-12345678-0001', 5000, 1600.0000), "
            "('DOMAIN', '__test_nrs_no_tin_vendor', NULL, 10000, 1650.0000), "
            "('LEGAL', '__test_nrs_high_value_vendor', 'TIN-99887766-0001', 150000, 1600.0000)"));
        require(ins_res && PQresultStatus(ins_res.get()) == PGRES_COMMAND_OK, "Failed to insert test opex rows");
    }

    const auto out_dir = std::filesystem::temp_directory_path() / "kaarbit_e2e_nrs_export_out";
    std::error_code ec;
    std::filesystem::remove_all(out_dir, ec);

    struct DirGuard {
        std::filesystem::path dir;
        ~DirGuard() {
            std::error_code rm_ec;
            std::filesystem::remove_all(dir, rm_ec);
        }
    } dir_guard{out_dir};

    const std::string cli_args =
        "--conninfo \"" + conninfo + "\" --out-dir \"" + out_dir.string() + "\"";
    const int exit_code = run_cli_process(cli_exe, cli_args);
    require(exit_code == 0, "kaarbit-nrs-export exited with non-zero code: " + std::to_string(exit_code));

    const auto pnl_path = out_dir / "pnl_report.csv";
    const auto gl_path = out_dir / "general_ledger.csv";
    const auto json_path = out_dir / "compliance_summary.json";
    const auto csv_summary_path = out_dir / "compliance_summary.csv";

    require(std::filesystem::exists(pnl_path), "pnl_report.csv missing");
    require(std::filesystem::exists(gl_path), "general_ledger.csv missing");
    require(std::filesystem::exists(json_path), "compliance_summary.json missing");
    require(std::filesystem::exists(csv_summary_path), "compliance_summary.csv missing");

    // 1. Validate pnl_report.csv arithmetic in both USD cents and NGN kobo.
    {
        const auto rows = read_csv_file(pnl_path);
        require(rows.size() >= 8U, "pnl_report.csv has too few rows");
        require(rows[0][0] == "section" && rows[0][2] == "amount_usd_cents" && rows[0][4] == "amount_ngn_kobo",
                "Unexpected pnl_report.csv header");

        std::int64_t gross_rev_usd = 0, gross_rev_ngn = 0;
        std::int64_t roy_usd = 0, roy_ngn = 0;
        std::int64_t relay_usd = 0, relay_ngn = 0;
        std::int64_t gross_profit_usd = 0, gross_profit_ngn = 0;
        std::int64_t total_opex_usd = 0, total_opex_ngn = 0;
        std::int64_t net_profit_usd = 0, net_profit_ngn = 0;

        for (std::size_t i = 1; i < rows.size(); ++i) {
            const auto& r = rows[i];
            require(r.size() == 6U, "pnl_report.csv row column count mismatch");
            const auto usd = parse_i64(r[2]);
            const auto ngn = parse_i64(r[4]);
            require(usd.has_value() && ngn.has_value(), "Non-integer amount in pnl_report.csv");

            if (r[1] == "MoR Settlements (Gross Pack Sales)") {
                gross_rev_usd = *usd;
                gross_rev_ngn = *ngn;
            } else if (r[1] == "Creator Royalties (85%)") {
                roy_usd = *usd;
                roy_ngn = *ngn;
            } else if (r[1] == "Opt-In Relay Incentives (3% from Platform Fee)") {
                relay_usd = *usd;
                relay_ngn = *ngn;
            } else if (r[1] == "Gross Profit (Net Platform Fee)") {
                gross_profit_usd = *usd;
                gross_profit_ngn = *ngn;
            } else if (r[1] == "Total Operating Expenses") {
                total_opex_usd = *usd;
                total_opex_ngn = *ngn;
            } else if (r[1] == "Net Taxable Profit") {
                net_profit_usd = *usd;
                net_profit_ngn = *ngn;
            }
        }

        require(gross_rev_usd + roy_usd + relay_usd == gross_profit_usd,
                "P&L USD Gross Profit identity failed");
        require(gross_rev_ngn + roy_ngn + relay_ngn == gross_profit_ngn,
                "P&L NGN Gross Profit identity failed");
        require(gross_profit_usd + total_opex_usd == net_profit_usd,
                "P&L USD Net Taxable Profit identity failed");
        require(gross_profit_ngn + total_opex_ngn == net_profit_ngn,
                "P&L NGN Net Taxable Profit identity failed");
        // Test OPEX rows sum to $1,650.00 (165,000 cents) and NGN 2,645,000.00 (264,500,000 kobo)
        // because row 2 uses fx_rate_ngn=1650.0000.
        require(-total_opex_usd >= 165000LL, "OPEX USD must include test rows");
        require(-total_opex_ngn >= 264'500'000LL, "OPEX NGN must reflect per-row fx_rate_ngn");
    }

    // 2. Independently verify general_ledger.csv zero-sum parity across every journal entry & line.
    {
        const auto rows = read_csv_file(gl_path);
        require(rows.size() >= 3U, "general_ledger.csv must have header + data + TOTAL footer");
        const auto& footer = rows.back();
        require(footer.size() == 14U && footer[0] == "TOTAL" && footer[3] == "ZERO_SUM_VERIFIED",
                "Missing ZERO_SUM_VERIFIED footer in general_ledger.csv");

        std::int64_t sum_debits_usd = 0;
        std::int64_t sum_credits_usd = 0;
        std::int64_t sum_net_usd = 0;
        std::unordered_map<std::string, std::int64_t> je_sums;

        for (std::size_t i = 1; i + 1U < rows.size(); ++i) {
            const auto& r = rows[i];
            require(r.size() == 14U, "general_ledger.csv row column count mismatch");
            const auto d = parse_i64(r[6]);
            const auto c = parse_i64(r[7]);
            const auto n = parse_i64(r[8]);
            require(d && c && n, "Non-integer USD cents in general_ledger.csv");
            require(*d - *c == *n, "Row debit - credit != net in general_ledger.csv");
            sum_debits_usd += *d;
            sum_credits_usd += *c;
            sum_net_usd += *n;
            je_sums[r[1]] += *n;
        }

        require(sum_net_usd == 0LL, "general_ledger.csv net USD sum != 0");
        require(sum_debits_usd == sum_credits_usd, "general_ledger.csv total debits != total credits");
        for (const auto& [je_id, s] : je_sums) {
            (void)je_id;
            require(s == 0LL, "Unbalanced journal entry found in general_ledger.csv");
        }
        require(parse_i64(footer[6]) == sum_debits_usd && parse_i64(footer[7]) == sum_credits_usd,
                "Footer totals mismatch in general_ledger.csv");
    }

    // 3. Parse compliance_summary.json and verify thresholds & WHT flags.
    {
        const std::string json_raw = read_text_file(json_path);
        nrs_export::ComplianceSummary summary{};
        const auto parse_err = glz::read_json(summary, json_raw);
        require(!parse_err, "Failed to parse compliance_summary.json");
        require(summary.ledger_parity.balanced, "compliance_summary.json reports unbalanced ledger");
        require(summary.ledger_parity.global_sum_usd_cents == 0LL, "global_sum_usd_cents must be 0");
        require(summary.thresholds.size() == 3U, "Expected 3 Nigerian 2026 thresholds");

        bool saw_no_tin = false;
        bool saw_high_val = false;
        bool saw_hetzner_ok = false;
        for (const auto& w : summary.wht_flags) {
            if (w.party_name == "__test_nrs_no_tin_vendor") {
                saw_no_tin = true;
                require(w.missing_tin && !w.exceeds_2m_monthly, "Unexpected flags on __test_nrs_no_tin_vendor");
            } else if (w.party_name == "__test_nrs_high_value_vendor") {
                saw_high_val = true;
                require(w.exceeds_2m_monthly && w.amount_ngn_kobo == 240'000'000LL,
                        "Unexpected flags/amount on __test_nrs_high_value_vendor");
            } else if (w.party_name == "__test_nrs_hetzner_ok") {
                saw_hetzner_ok = true;
            }
        }
        require(saw_no_tin, "__test_nrs_no_tin_vendor was not flagged");
        require(saw_high_val, "__test_nrs_high_value_vendor was not flagged");
        require(!saw_hetzner_ok, "__test_nrs_hetzner_ok must NOT be flagged");
    }

    // 4. Verify compliance_summary.csv contains threshold & WHT rows.
    {
        const std::string csv_text = read_text_file(csv_summary_path);
        require(csv_text.find("VAT_50M") != std::string::npos, "compliance_summary.csv missing VAT_50M");
        require(csv_text.find("CIT_SMALL_COMPANY_100M") != std::string::npos,
                "compliance_summary.csv missing CIT_SMALL_COMPANY_100M");
        require(csv_text.find("CAMA_AUDIT_EXEMPTION_120M") != std::string::npos,
                "compliance_summary.csv missing CAMA_AUDIT_EXEMPTION_120M");
        require(csv_text.find("__test_nrs_no_tin_vendor") != std::string::npos,
                "compliance_summary.csv missing __test_nrs_no_tin_vendor");
        require(csv_text.find("__test_nrs_high_value_vendor") != std::string::npos,
                "compliance_summary.csv missing __test_nrs_high_value_vendor");
    }
}

} // namespace

int main(int argc, char** argv) {
    try {
        require(argc >= 2 && argv[1] != nullptr && argv[1][0] != '\0',
                "Expected path to kaarbit-nrs-export executable as argv[1]");
        const std::filesystem::path cli_exe(argv[1]);
        require(std::filesystem::exists(cli_exe), "CLI executable does not exist: " + cli_exe.string());

        test_integer_fx_and_thresholds();
        test_live_cli_export(cli_exe);

        std::cout << "[PASS] Phase 5 NRS Export Acceptance Gate (e2e_nrs_export)\n"
                  << "  Integer FX & 50M/100M/120M boundaries = verified\n"
                  << "  WHT 2M/month & missing TIN flagging   = verified\n"
                  << "  Live DB -> CSV/JSON export & parity   = verified\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "[FAIL] e2e_nrs_export: " << ex.what() << '\n';
        return 1;
    }
}
