#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace nrs_export {

// Nigerian 2026 compliance thresholds in exact integer NGN kobo (1 NGN = 100 kobo).
// Strictly zero floating-point arithmetic anywhere in tools/nrs_export.
inline constexpr std::int64_t kKoboPerNgn = 100LL;
inline constexpr std::int64_t kThresholdVatKobo = 50'000'000LL * kKoboPerNgn;          // ₦50,000,000.00
inline constexpr std::int64_t kThresholdCitSmallCoKobo = 100'000'000LL * kKoboPerNgn; // ₦100,000,000.00
inline constexpr std::int64_t kThresholdCamaAuditKobo = 120'000'000LL * kKoboPerNgn;  // ₦120,000,000.00
inline constexpr std::int64_t kWhtMonthlyThresholdKobo = 2'000'000LL * kKoboPerNgn;   // ₦2,000,000.00 / month
inline constexpr std::int64_t kProximityWarningPct = 80LL;                            // >= 80% triggers proximity warning

struct GeneralLedgerRow {
    std::string entry_date;
    std::string journal_entry_id;
    std::string reference_type;
    std::string reference_id;
    std::string account_code;
    std::string account_type;
    std::int64_t debit_usd_cents{0};
    std::int64_t credit_usd_cents{0};
    std::int64_t net_usd_cents{0};
    std::string fx_rate_ngn;
    std::int64_t debit_ngn_kobo{0};
    std::int64_t credit_ngn_kobo{0};
    std::int64_t net_ngn_kobo{0};
    std::string description;
};

struct LedgerParityAudit {
    bool balanced{false};
    std::int64_t total_journal_entries{0};
    std::int64_t total_ledger_lines{0};
    std::int64_t unbalanced_journal_count{0};
    std::int64_t global_sum_usd_cents{0};
    std::int64_t total_debit_usd_cents{0};
    std::int64_t total_credit_usd_cents{0};
    std::int64_t total_debit_ngn_kobo{0};
    std::int64_t total_credit_ngn_kobo{0};
};

struct OpexCategoryTotal {
    std::string category;
    std::int64_t amount_usd_cents{0};
    std::int64_t amount_ngn_kobo{0};
};

struct PnlReportData {
    std::int64_t gross_revenue_usd_cents{0};
    std::int64_t gross_revenue_ngn_kobo{0};

    std::int64_t creator_royalties_cogs_usd_cents{0};
    std::int64_t creator_royalties_cogs_ngn_kobo{0};

    std::int64_t relay_incentives_cogs_usd_cents{0};
    std::int64_t relay_incentives_cogs_ngn_kobo{0};

    std::int64_t gross_profit_usd_cents{0};
    std::int64_t gross_profit_ngn_kobo{0};

    std::vector<OpexCategoryTotal> opex_by_category;
    std::int64_t total_opex_usd_cents{0};
    std::int64_t total_opex_ngn_kobo{0};

    std::int64_t net_taxable_profit_usd_cents{0};
    std::int64_t net_taxable_profit_ngn_kobo{0};

    std::int64_t mor_cash_settlements_usd_cents{0};
    std::int64_t mor_cash_settlements_ngn_kobo{0};

    std::int64_t deferred_wallet_liability_usd_cents{0};
    std::int64_t deferred_wallet_liability_ngn_kobo{0};
};

struct ThresholdStatus {
    std::string code;
    std::string name;
    std::int64_t threshold_ngn_kobo{0};
    std::string threshold_ngn;
    std::int64_t turnover_ngn_kobo{0};
    std::string turnover_ngn;
    std::int64_t utilization_bps{0}; // Basis points (10000 = 100.00%)
    std::string utilization_pct;
    std::string status; // "OK", "WARNING_PROXIMITY", "BREACHED"
};

struct WhtMonthlyRecord {
    std::string source; // "OPERATING_EXPENSE", "CREATOR_PAYOUT", "CREATOR_ROYALTY_ACCRUAL"
    std::string party_name;
    std::string vendor_tin;
    std::string month_yyyy_mm;
    std::int64_t amount_usd_cents{0};
    std::int64_t amount_ngn_kobo{0};
};

struct WhtComplianceFlag {
    std::string source;
    std::string party_name;
    std::string vendor_tin;
    std::string month_yyyy_mm;
    std::int64_t amount_usd_cents{0};
    std::int64_t amount_ngn_kobo{0};
    std::string amount_ngn;
    bool missing_tin{false};
    bool exceeds_2m_monthly{false};
    std::string reason;
};

struct ComplianceSummary {
    std::string generated_at_utc;
    LedgerParityAudit ledger_parity;
    std::int64_t rolling_12m_recognized_turnover_ngn_kobo{0};
    std::int64_t rolling_12m_mor_settlements_ngn_kobo{0};
    std::int64_t rolling_12m_gross_turnover_ngn_kobo{0};
    std::string rolling_12m_gross_turnover_ngn;
    std::vector<ThresholdStatus> thresholds;
    std::vector<WhtComplianceFlag> wht_flags;
};

// Exact integer fixed-point helpers (zero float/double).
std::optional<std::int64_t> parse_fx_rate_scaled_1e4(std::string_view text) noexcept;
std::int64_t usd_cents_to_ngn_kobo(std::int64_t usd_cents, std::int64_t fx_scaled_1e4) noexcept;
std::string format_minor_units(std::int64_t minor_units);
std::string format_bps_percent(std::int64_t bps);
std::string csv_escape(std::string_view field);

// Evaluators.
std::vector<ThresholdStatus> evaluate_thresholds(std::int64_t rolling_12m_gross_turnover_ngn_kobo);
std::vector<WhtComplianceFlag> evaluate_wht_flags(const std::vector<WhtMonthlyRecord>& records);

// Report writers.
bool write_pnl_csv(
    const std::filesystem::path& output_path,
    const PnlReportData& pnl,
    std::string& out_error);

bool write_general_ledger_csv(
    const std::filesystem::path& output_path,
    const std::vector<GeneralLedgerRow>& rows,
    const LedgerParityAudit& parity,
    std::string& out_error);

bool write_compliance_summary_json(
    const std::filesystem::path& output_path,
    const ComplianceSummary& summary,
    std::string& out_error);

bool write_compliance_summary_csv(
    const std::filesystem::path& output_path,
    const ComplianceSummary& summary,
    std::string& out_error);

} // namespace nrs_export
