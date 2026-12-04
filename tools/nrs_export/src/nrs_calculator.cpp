#include "nrs_export/nrs_calculator.hpp"

#include <glaze/json.hpp>

#include <cstdint>
#include <fstream>
#include <limits>
#include <string>
#include <string_view>

namespace nrs_export {

namespace {

std::string_view trim_ascii(std::string_view sv) noexcept {
    while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t' || sv.front() == '\r' || sv.front() == '\n')) {
        sv.remove_prefix(1);
    }
    while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t' || sv.back() == '\r' || sv.back() == '\n')) {
        sv.remove_suffix(1);
    }
    return sv;
}

} // namespace

std::optional<std::int64_t> parse_fx_rate_scaled_1e4(std::string_view text) noexcept {
    const std::string_view s = trim_ascii(text);
    if (s.empty() || s.size() > 24U) {
        return std::nullopt;
    }

    std::int64_t int_part = 0;
    std::int64_t frac_part = 0;
    int frac_digits = 0;
    bool seen_dot = false;
    bool seen_digit = false;

    for (const char c : s) {
        if (c >= '0' && c <= '9') {
            seen_digit = true;
            const std::int64_t digit = static_cast<std::int64_t>(c - '0');
            if (!seen_dot) {
                if (int_part > (std::numeric_limits<std::int64_t>::max() / 100000LL)) {
                    return std::nullopt;
                }
                int_part = (int_part * 10LL) + digit;
            } else if (frac_digits < 4) {
                frac_part = (frac_part * 10LL) + digit;
                ++frac_digits;
            }
        } else if (c == '.' && !seen_dot) {
            seen_dot = true;
        } else {
            return std::nullopt;
        }
    }

    if (!seen_digit) {
        return std::nullopt;
    }
    while (frac_digits < 4) {
        frac_part *= 10LL;
        ++frac_digits;
    }
    return (int_part * 10000LL) + frac_part;
}

std::int64_t usd_cents_to_ngn_kobo(std::int64_t usd_cents, std::int64_t fx_scaled_1e4) noexcept {
    // 1 USD cent * fx_rate_ngn = (fx_scaled_1e4 / 10000) NGN kobo.
    // Split quotient/remainder to avoid int64 overflow on large amounts.
    const std::int64_t q = usd_cents / 10000LL;
    const std::int64_t r = usd_cents % 10000LL;
    const std::int64_t rem_prod = r * fx_scaled_1e4;
    const std::int64_t rem_kobo =
        (rem_prod >= 0LL) ? ((rem_prod + 5000LL) / 10000LL) : ((rem_prod - 5000LL) / 10000LL);
    return (q * fx_scaled_1e4) + rem_kobo;
}

std::string format_minor_units(std::int64_t minor_units) {
    const bool negative = minor_units < 0;
    const std::uint64_t abs_val = negative
        ? (static_cast<std::uint64_t>(-(minor_units + 1)) + 1ULL)
        : static_cast<std::uint64_t>(minor_units);

    const std::uint64_t major = abs_val / 100ULL;
    const std::uint64_t minor = abs_val % 100ULL;

    std::string out;
    if (negative) {
        out.push_back('-');
    }
    out += std::to_string(major);
    out.push_back('.');
    if (minor < 10ULL) {
        out.push_back('0');
    }
    out += std::to_string(minor);
    return out;
}

std::string format_bps_percent(std::int64_t bps) {
    const bool negative = bps < 0;
    const std::uint64_t abs_val = negative
        ? (static_cast<std::uint64_t>(-(bps + 1)) + 1ULL)
        : static_cast<std::uint64_t>(bps);

    const std::uint64_t whole = abs_val / 100ULL;
    const std::uint64_t frac = abs_val % 100ULL;

    std::string out;
    if (negative) {
        out.push_back('-');
    }
    out += std::to_string(whole);
    out.push_back('.');
    if (frac < 10ULL) {
        out.push_back('0');
    }
    out += std::to_string(frac);
    out.push_back('%');
    return out;
}

std::string csv_escape(std::string_view field) {
    bool needs_quotes = false;
    for (const char c : field) {
        if (c == ',' || c == '"' || c == '\n' || c == '\r') {
            needs_quotes = true;
            break;
        }
    }
    if (!needs_quotes) {
        return std::string(field);
    }

    std::string out;
    out.reserve(field.size() + 4U);
    out.push_back('"');
    for (const char c : field) {
        if (c == '"') {
            out.push_back('"');
        }
        out.push_back(c);
    }
    out.push_back('"');
    return out;
}

std::vector<ThresholdStatus> evaluate_thresholds(std::int64_t rolling_12m_gross_turnover_ngn_kobo) {
    struct ThresholdDef {
        std::string_view code;
        std::string_view name;
        std::int64_t limit_kobo;
    };

    static constexpr ThresholdDef kDefs[] = {
        {"VAT_50M", "VAT Registration Threshold (N50M)", kThresholdVatKobo},
        {"CIT_SMALL_COMPANY_100M", "Small Company 0% CIT Threshold (N100M)", kThresholdCitSmallCoKobo},
        {"CAMA_AUDIT_EXEMPTION_120M", "CAMA Audit Exemption Threshold (N120M)", kThresholdCamaAuditKobo},
    };

    const std::int64_t turnover =
        (rolling_12m_gross_turnover_ngn_kobo > 0LL) ? rolling_12m_gross_turnover_ngn_kobo : 0LL;

    std::vector<ThresholdStatus> out;
    out.reserve(3U);

    for (const auto& def : kDefs) {
        // limit_kobo is a multiple of 10,000,000,000 so (limit_kobo / 10000) is exact.
        const std::int64_t divisor = def.limit_kobo / 10000LL;
        const std::int64_t bps = turnover / divisor;

        std::string status = "OK";
        if (turnover >= def.limit_kobo) {
            status = "BREACHED";
        } else if (bps >= kProximityWarningPct * 100LL) {
            status = "WARNING_PROXIMITY";
        }

        out.push_back(ThresholdStatus{
            .code = std::string(def.code),
            .name = std::string(def.name),
            .threshold_ngn_kobo = def.limit_kobo,
            .threshold_ngn = format_minor_units(def.limit_kobo),
            .turnover_ngn_kobo = turnover,
            .turnover_ngn = format_minor_units(turnover),
            .utilization_bps = bps,
            .utilization_pct = format_bps_percent(bps),
            .status = std::move(status),
        });
    }
    return out;
}

std::vector<WhtComplianceFlag> evaluate_wht_flags(const std::vector<WhtMonthlyRecord>& records) {
    std::vector<WhtComplianceFlag> flags;
    for (const auto& rec : records) {
        const bool is_opex = (rec.source == "OPERATING_EXPENSE");
        const bool missing_tin = is_opex && rec.vendor_tin.empty();
        const bool exceeds_2m = rec.amount_ngn_kobo > kWhtMonthlyThresholdKobo;

        if (!missing_tin && !exceeds_2m) {
            continue;
        }

        std::string reason;
        if (missing_tin) {
            reason = "MISSING_TIN";
        }
        if (exceeds_2m) {
            if (!reason.empty()) {
                reason.push_back('+');
            }
            reason += "EXCEEDS_2M_NGN_MONTHLY";
            if (!is_opex && rec.vendor_tin.empty()) {
                reason += "+MISSING_TIN";
            }
        }

        flags.push_back(WhtComplianceFlag{
            .source = rec.source,
            .party_name = rec.party_name,
            .vendor_tin = rec.vendor_tin,
            .month_yyyy_mm = rec.month_yyyy_mm,
            .amount_usd_cents = rec.amount_usd_cents,
            .amount_ngn_kobo = rec.amount_ngn_kobo,
            .amount_ngn = format_minor_units(rec.amount_ngn_kobo),
            .missing_tin = missing_tin || (!is_opex && rec.vendor_tin.empty()),
            .exceeds_2m_monthly = exceeds_2m,
            .reason = std::move(reason),
        });
    }
    return flags;
}

bool write_pnl_csv(
    const std::filesystem::path& output_path,
    const PnlReportData& pnl,
    std::string& out_error) {
    std::ofstream ofs(output_path, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        out_error = "Failed to open P&L CSV for write: " + output_path.string();
        return false;
    }

    auto write_row = [&](std::string_view section,
                         std::string_view line_item,
                         std::int64_t usd_cents,
                         std::int64_t ngn_kobo) {
        ofs << csv_escape(section) << ','
            << csv_escape(line_item) << ','
            << usd_cents << ','
            << format_minor_units(usd_cents) << ','
            << ngn_kobo << ','
            << format_minor_units(ngn_kobo) << '\n';
    };

    ofs << "section,line_item,amount_usd_cents,amount_usd,amount_ngn_kobo,amount_ngn\n";
    write_row("REVENUE", "MoR Settlements (Gross Pack Sales)",
              pnl.gross_revenue_usd_cents, pnl.gross_revenue_ngn_kobo);
    write_row("COGS", "Creator Royalties (85%)",
              -pnl.creator_royalties_cogs_usd_cents, -pnl.creator_royalties_cogs_ngn_kobo);
    write_row("COGS", "Opt-In Relay Incentives (3% from Platform Fee)",
              -pnl.relay_incentives_cogs_usd_cents, -pnl.relay_incentives_cogs_ngn_kobo);
    write_row("SUBTOTAL", "Gross Profit (Net Platform Fee)",
              pnl.gross_profit_usd_cents, pnl.gross_profit_ngn_kobo);

    for (const auto& cat : pnl.opex_by_category) {
        write_row("OPEX", "Operating Expenses - " + cat.category,
                  -cat.amount_usd_cents, -cat.amount_ngn_kobo);
    }
    write_row("OPEX", "Total Operating Expenses",
              -pnl.total_opex_usd_cents, -pnl.total_opex_ngn_kobo);
    write_row("NET_PROFIT", "Net Taxable Profit",
              pnl.net_taxable_profit_usd_cents, pnl.net_taxable_profit_ngn_kobo);
    write_row("MEMO", "MoR Cash Settlements (Paddle Wallet Top-Ups)",
              pnl.mor_cash_settlements_usd_cents, pnl.mor_cash_settlements_ngn_kobo);
    write_row("MEMO", "Deferred Revenue (Unredeemed User Wallet Credits)",
              pnl.deferred_wallet_liability_usd_cents, pnl.deferred_wallet_liability_ngn_kobo);

    ofs.flush();
    if (!ofs) {
        out_error = "Failed to flush P&L CSV: " + output_path.string();
        return false;
    }
    return true;
}

bool write_general_ledger_csv(
    const std::filesystem::path& output_path,
    const std::vector<GeneralLedgerRow>& rows,
    const LedgerParityAudit& parity,
    std::string& out_error) {
    std::ofstream ofs(output_path, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        out_error = "Failed to open General Ledger CSV for write: " + output_path.string();
        return false;
    }

    ofs << "entry_date,journal_entry_id,reference_type,reference_id,account_code,account_type,"
           "debit_usd_cents,credit_usd_cents,net_usd_cents,fx_rate_ngn,"
           "debit_ngn_kobo,credit_ngn_kobo,net_ngn_kobo,description\n";

    for (const auto& r : rows) {
        ofs << csv_escape(r.entry_date) << ','
            << csv_escape(r.journal_entry_id) << ','
            << csv_escape(r.reference_type) << ','
            << csv_escape(r.reference_id) << ','
            << csv_escape(r.account_code) << ','
            << csv_escape(r.account_type) << ','
            << r.debit_usd_cents << ','
            << r.credit_usd_cents << ','
            << r.net_usd_cents << ','
            << csv_escape(r.fx_rate_ngn) << ','
            << r.debit_ngn_kobo << ','
            << r.credit_ngn_kobo << ','
            << r.net_ngn_kobo << ','
            << csv_escape(r.description) << '\n';
    }

    const std::int64_t net_ngn_kobo = parity.total_debit_ngn_kobo - parity.total_credit_ngn_kobo;
    ofs << "TOTAL,TRIAL_BALANCE_CHECK,AUDIT,"
        << (parity.balanced ? "ZERO_SUM_VERIFIED" : "UNBALANCED")
        << ",ALL_ACCOUNTS,ALL,"
        << parity.total_debit_usd_cents << ','
        << parity.total_credit_usd_cents << ','
        << parity.global_sum_usd_cents << ','
        << "ROW_SNAPSHOT,"
        << parity.total_debit_ngn_kobo << ','
        << parity.total_credit_ngn_kobo << ','
        << net_ngn_kobo << ','
        << "Double-entry zero-sum parity verification\n";

    ofs.flush();
    if (!ofs) {
        out_error = "Failed to flush General Ledger CSV: " + output_path.string();
        return false;
    }
    return true;
}

bool write_compliance_summary_json(
    const std::filesystem::path& output_path,
    const ComplianceSummary& summary,
    std::string& out_error) {
    std::string json_text;
    const auto err = glz::write<glz::opts{.prettify = true}>(summary, json_text);
    if (err) {
        out_error = "Failed to serialize compliance summary JSON";
        return false;
    }

    std::ofstream ofs(output_path, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        out_error = "Failed to open compliance summary JSON for write: " + output_path.string();
        return false;
    }
    ofs.write(json_text.data(), static_cast<std::streamsize>(json_text.size()));
    ofs.put('\n');
    ofs.flush();
    if (!ofs) {
        out_error = "Failed to flush compliance summary JSON: " + output_path.string();
        return false;
    }
    return true;
}

bool write_compliance_summary_csv(
    const std::filesystem::path& output_path,
    const ComplianceSummary& summary,
    std::string& out_error) {
    std::ofstream ofs(output_path, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        out_error = "Failed to open compliance summary CSV for write: " + output_path.string();
        return false;
    }

    ofs << "record_type,code_or_source,name_or_party,tin,month,threshold_ngn,amount_ngn,utilization_pct,status_or_reason\n";
    for (const auto& t : summary.thresholds) {
        ofs << "THRESHOLD,"
            << csv_escape(t.code) << ','
            << csv_escape(t.name) << ','
            << ','
            << "ROLLING_12M,"
            << csv_escape(t.threshold_ngn) << ','
            << csv_escape(t.turnover_ngn) << ','
            << csv_escape(t.utilization_pct) << ','
            << csv_escape(t.status) << '\n';
    }
    for (const auto& w : summary.wht_flags) {
        ofs << "WHT_FLAG,"
            << csv_escape(w.source) << ','
            << csv_escape(w.party_name) << ','
            << csv_escape(w.vendor_tin) << ','
            << csv_escape(w.month_yyyy_mm) << ','
            << "2000000.00,"
            << csv_escape(w.amount_ngn) << ','
            << ','
            << csv_escape(w.reason) << '\n';
    }

    ofs.flush();
    if (!ofs) {
        out_error = "Failed to flush compliance summary CSV: " + output_path.string();
        return false;
    }
    return true;
}

} // namespace nrs_export
