BEGIN;

ALTER TABLE pack_listings
    ADD COLUMN IF NOT EXISTS tags TEXT[] NOT NULL DEFAULT '{}',
    ADD COLUMN IF NOT EXISTS created_at TIMESTAMPTZ NOT NULL DEFAULT NOW();

CREATE INDEX IF NOT EXISTS idx_pack_listings_tags_gin
    ON pack_listings USING GIN (tags);

CREATE INDEX IF NOT EXISTS idx_pack_listings_created_at
    ON pack_listings (created_at DESC);

CREATE INDEX IF NOT EXISTS idx_receipts_pack_created
    ON receipts (pack_id, created_at DESC)
    WHERE is_trailer = FALSE;

COMMIT;
