BEGIN;

ALTER TABLE receipts
    ADD COLUMN IF NOT EXISTS download_count INTEGER NOT NULL DEFAULT 1,
    ADD COLUMN IF NOT EXISTS pack_title TEXT NOT NULL DEFAULT '';

CREATE INDEX IF NOT EXISTS idx_receipts_buyer_pack
    ON receipts (buyer_id, pack_id, created_at DESC);

CREATE INDEX IF NOT EXISTS idx_receipts_seller_created
    ON receipts (seller_id, created_at DESC);

CREATE INDEX IF NOT EXISTS idx_receipts_buyer_created
    ON receipts (buyer_id, created_at DESC);

CREATE TABLE IF NOT EXISTS redownload_events (
    id                 UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    receipt_id         UUID NOT NULL REFERENCES receipts(receipt_id) ON DELETE RESTRICT,
    buyer_id           UUID NOT NULL,
    seller_id          UUID NOT NULL,
    pack_id            UUID NOT NULL,
    pack_title         TEXT NOT NULL DEFAULT '',
    download_number    INTEGER NOT NULL CHECK (download_number >= 2),
    fee_cents          BIGINT NOT NULL DEFAULT 0 CHECK (fee_cents >= 0),
    seller_cents       BIGINT NOT NULL DEFAULT 0 CHECK (seller_cents >= 0),
    platform_fee_cents BIGINT NOT NULL DEFAULT 0 CHECK (platform_fee_cents >= 0),
    journal_entry_id   UUID NULL REFERENCES journal_entries(id) ON DELETE RESTRICT,
    created_at         TIMESTAMPTZ NOT NULL DEFAULT NOW()
);

CREATE INDEX IF NOT EXISTS idx_redownload_events_seller_created
    ON redownload_events (seller_id, created_at DESC);

CREATE INDEX IF NOT EXISTS idx_redownload_events_buyer_created
    ON redownload_events (buyer_id, created_at DESC);

CREATE INDEX IF NOT EXISTS idx_redownload_events_receipt
    ON redownload_events (receipt_id, created_at DESC);

COMMIT;
