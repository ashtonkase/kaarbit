BEGIN;

CREATE TYPE account_type AS ENUM ('ASSET', 'LIABILITY', 'EQUITY', 'REVENUE', 'EXPENSE');

CREATE TABLE accounts (
    id              BIGSERIAL PRIMARY KEY,
    owner_user_id   UUID NULL,                  -- NULL for system accounts
    code            VARCHAR(64) UNIQUE NOT NULL,-- e.g., 'SYS_PADDLE_CASH', 'USER_WALLET_<uuid>', 'CREATOR_PAYABLE_<uuid>', 'SYS_REV_FEE'
    type            account_type NOT NULL,
    currency        CHAR(3) NOT NULL DEFAULT 'USD',
    created_at      TIMESTAMPTZ NOT NULL DEFAULT NOW()
);

CREATE TABLE journal_entries (
    id              UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    reference_type  VARCHAR(32) NOT NULL,       -- 'WALLET_TOPUP', 'PACK_PURCHASE', 'RELAY_REWARD', 'CREATOR_PAYOUT', 'OPEX'
    reference_id    VARCHAR(128) UNIQUE NOT NULL,
    fx_rate_ngn     NUMERIC(12,4) NOT NULL,     -- CBN official rate on transaction date
    description     TEXT NOT NULL,
    created_at      TIMESTAMPTZ NOT NULL DEFAULT NOW()
);

CREATE TABLE ledger_lines (
    id                BIGSERIAL PRIMARY KEY,
    journal_entry_id  UUID NOT NULL REFERENCES journal_entries(id) ON DELETE RESTRICT,
    account_id        BIGINT NOT NULL REFERENCES accounts(id) ON DELETE RESTRICT,
    amount_cents      BIGINT NOT NULL CHECK (amount_cents <> 0), -- Positive = Debit, Negative = Credit
    created_at        TIMESTAMPTZ NOT NULL DEFAULT NOW()
);

CREATE INDEX idx_ledger_lines_journal_entry_id ON ledger_lines (journal_entry_id);
CREATE INDEX idx_ledger_lines_account_id ON ledger_lines (account_id);

CREATE TABLE receipts (
    receipt_id        UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    buyer_id          UUID NOT NULL,
    seller_id         UUID NOT NULL,
    pack_id           UUID NOT NULL,
    relay_user_id     UUID NULL,                -- Populated if fulfilled by Opt-In Relay Node (earns 3% from Platform 15% cut)
    amount_cents      BIGINT NOT NULL,
    ed25519_signature BYTEA NOT NULL,           -- Signed by Control Plane; verified offline by Seller/Relay
    created_at        TIMESTAMPTZ NOT NULL DEFAULT NOW()
);

CREATE TABLE operating_expenses (
    id                BIGSERIAL PRIMARY KEY,
    category          VARCHAR(64) NOT NULL,     -- 'VPS', 'CODE_SIGNING', 'LEGAL', 'DOMAIN'
    vendor_name       VARCHAR(128) NOT NULL,
    vendor_tin        VARCHAR(32) NULL,         -- For Nigerian WHT compliance flagging
    amount_cents      BIGINT NOT NULL,
    fx_rate_ngn       NUMERIC(12,4) NOT NULL,
    incurred_at       TIMESTAMPTZ NOT NULL DEFAULT NOW()
);

-- Append-only ledger invariant: forbid UPDATE or DELETE on ledger_lines.
CREATE OR REPLACE FUNCTION prevent_ledger_line_mutation()
RETURNS TRIGGER AS $$
BEGIN
    RAISE EXCEPTION 'ledger_lines is append-only; % is not allowed', TG_OP;
END;
$$ LANGUAGE plpgsql;

CREATE TRIGGER trg_ledger_lines_no_mutation
BEFORE UPDATE OR DELETE ON ledger_lines
FOR EACH ROW
EXECUTE FUNCTION prevent_ledger_line_mutation();

-- Double-entry invariant: SUM(amount_cents) must equal 0 per journal_entry_id at commit.
CREATE OR REPLACE FUNCTION enforce_journal_entry_zero_sum()
RETURNS TRIGGER AS $$
DECLARE
    v_sum BIGINT;
BEGIN
    SELECT COALESCE(SUM(amount_cents), 0)
      INTO v_sum
      FROM ledger_lines
     WHERE journal_entry_id = NEW.journal_entry_id;

    IF v_sum <> 0 THEN
        RAISE EXCEPTION 'Journal entry % is unbalanced: SUM(amount_cents) = % (expected 0)',
            NEW.journal_entry_id, v_sum;
    END IF;

    RETURN NULL;
END;
$$ LANGUAGE plpgsql;

CREATE CONSTRAINT TRIGGER trg_ledger_lines_zero_sum
AFTER INSERT ON ledger_lines
DEFERRABLE INITIALLY DEFERRED
FOR EACH ROW
EXECUTE FUNCTION enforce_journal_entry_zero_sum();

COMMIT;
