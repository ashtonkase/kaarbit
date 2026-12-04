---
trigger: glob
globs: "sql/**, server/src/ledger_db.*, tools/nrs_export/**"
description: "Double-entry PostgreSQL ledger invariants, integer-cent math, and Nigerian NRS/CAC reporting rules"
---
# Double-Entry Ledger & Tax Compliance Rules

- **Integer Cents Only:** Store all monetary values as `BIGINT` USD cents. Floating-point types (`float`, `double`) are strictly banned in financial calculations.
- **Zero-Sum Invariant:** Every `journal_entry_id` must execute inside a `SERIALIZABLE` PostgreSQL transaction where `SUM(ledger_lines.amount_cents) == 0`. Never allow `UPDATE` or `DELETE` on `ledger_lines` (append-only reversals only).
- **Non-Withdrawable Credits:** Buyer wallet balances (`USER_WALLET_<uuid>`) are strictly non-withdrawable store credits. Creators are paid 85% royalties via `CREATOR_PAYABLE_<uuid>`. Opt-In Relay rewards (3%) must deduct from `SYS_REV_FEE` (platform's 15% cut), never from the creator's 85%.
- **Nigerian Compliance Metadata:** Every `journal_entries` and `operating_expenses` row must record `fx_rate_ngn` (CBN official rate on transaction date) so `tools/nrs_export` can accurately track rolling 12-month NGN turnover against the ₦50M (VAT), ₦100M (CIT), and ₦120M (CAMA Audit) thresholds.
