BEGIN;

INSERT INTO accounts (owner_user_id, code, type, currency)
VALUES
    (NULL, 'SYS_PAYSTACK_CASH', 'ASSET', 'USD')
ON CONFLICT (code) DO NOTHING;

CREATE TABLE IF NOT EXISTS creator_bank_accounts (
    id             UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    creator_id     UUID NOT NULL UNIQUE,
    bank_code      VARCHAR(32) NOT NULL,
    account_number VARCHAR(32) NOT NULL,
    account_name   TEXT NOT NULL DEFAULT '',
    recipient_code VARCHAR(64) NOT NULL DEFAULT '',
    status         VARCHAR(32) NOT NULL DEFAULT 'VERIFIED'
                   CHECK (status IN ('VERIFIED', 'NEEDS_UPDATE')),
    updated_at     TIMESTAMPTZ NOT NULL DEFAULT NOW()
);

CREATE TABLE IF NOT EXISTS payouts (
    id             UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    creator_id     UUID NOT NULL,
    amount_kobo    BIGINT NOT NULL CHECK (amount_kobo > 0),
    amount_cents   BIGINT NOT NULL DEFAULT 0 CHECK (amount_cents >= 0),
    currency       CHAR(3) NOT NULL DEFAULT 'NGN',
    reference      VARCHAR(128) NOT NULL UNIQUE,
    transfer_code  VARCHAR(128) NOT NULL DEFAULT '',
    status         VARCHAR(32) NOT NULL DEFAULT 'QUEUED'
                   CHECK (status IN ('QUEUED', 'SUBMITTING', 'PENDING', 'PAID', 'FAILED', 'REVERSED')),
    attempts       INTEGER NOT NULL DEFAULT 0 CHECK (attempts >= 0),
    funds_locked   BOOLEAN NOT NULL DEFAULT FALSE,
    next_retry_at  TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    failure_reason TEXT NOT NULL DEFAULT '',
    created_at     TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    updated_at     TIMESTAMPTZ NOT NULL DEFAULT NOW()
);

CREATE INDEX IF NOT EXISTS idx_payouts_creator_created
    ON payouts (creator_id, created_at DESC);

CREATE INDEX IF NOT EXISTS idx_payouts_queued_retry
    ON payouts (status, next_retry_at ASC);

CREATE INDEX IF NOT EXISTS idx_payouts_status_updated
    ON payouts (status, updated_at ASC);

COMMIT;
