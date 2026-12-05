BEGIN;

CREATE TABLE IF NOT EXISTS ip_bans (
    network    CIDR PRIMARY KEY,
    reason     TEXT NOT NULL DEFAULT '',
    expires_at TIMESTAMPTZ NULL,
    active     BOOLEAN NOT NULL DEFAULT TRUE,
    created_at TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    updated_at TIMESTAMPTZ NOT NULL DEFAULT NOW()
);

CREATE INDEX IF NOT EXISTS idx_ip_bans_network_gist
    ON ip_bans USING GiST (network inet_ops);

CREATE TABLE IF NOT EXISTS user_bans (
    user_id    UUID PRIMARY KEY,
    reason     TEXT NOT NULL DEFAULT '',
    expires_at TIMESTAMPTZ NULL,
    active     BOOLEAN NOT NULL DEFAULT TRUE,
    created_at TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    updated_at TIMESTAMPTZ NOT NULL DEFAULT NOW()
);

CREATE TABLE IF NOT EXISTS user_ratings (
    id         UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    receipt_id UUID NOT NULL UNIQUE REFERENCES receipts(receipt_id) ON DELETE RESTRICT,
    buyer_id   UUID NOT NULL,
    seller_id  UUID NOT NULL,
    stars      INT NOT NULL CHECK (stars BETWEEN 1 AND 5),
    comment    TEXT NOT NULL DEFAULT '',
    created_at TIMESTAMPTZ NOT NULL DEFAULT NOW()
);

CREATE INDEX IF NOT EXISTS idx_user_ratings_seller
    ON user_ratings (seller_id);

CREATE TABLE IF NOT EXISTS abuse_reports (
    id              UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    reporter_id     UUID NOT NULL,
    target_user_id  UUID NOT NULL,
    pack_id         UUID NULL,
    receipt_id      UUID NULL,
    category        VARCHAR(64) NOT NULL,
    details         TEXT NOT NULL DEFAULT '',
    status          VARCHAR(32) NOT NULL DEFAULT 'OPEN' CHECK (status IN ('OPEN', 'RESOLVED', 'DISMISSED')),
    resolution_note TEXT NOT NULL DEFAULT '',
    resolved_at     TIMESTAMPTZ NULL,
    created_at      TIMESTAMPTZ NOT NULL DEFAULT NOW()
);

CREATE INDEX IF NOT EXISTS idx_abuse_reports_status_created
    ON abuse_reports (status, created_at DESC);

CREATE INDEX IF NOT EXISTS idx_abuse_reports_target
    ON abuse_reports (target_user_id);

CREATE TABLE IF NOT EXISTS admin_messages (
    id             UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    target_user_id UUID NULL,
    title          TEXT NOT NULL,
    body           TEXT NOT NULL,
    created_at     TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    read_at        TIMESTAMPTZ NULL
);

CREATE INDEX IF NOT EXISTS idx_admin_messages_target_created
    ON admin_messages (target_user_id, created_at DESC);

COMMIT;
