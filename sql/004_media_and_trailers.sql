BEGIN;

ALTER TABLE receipts
    ADD COLUMN IF NOT EXISTS media_type VARCHAR(16) NOT NULL DEFAULT 'MUSIC',
    ADD COLUMN IF NOT EXISTS is_trailer BOOLEAN NOT NULL DEFAULT FALSE;

CREATE TABLE IF NOT EXISTS pack_listings (
    pack_id         UUID PRIMARY KEY,
    seller_id       UUID NOT NULL,
    title           TEXT NOT NULL,
    artist          TEXT NOT NULL DEFAULT '',
    media_type      VARCHAR(16) NOT NULL DEFAULT 'MUSIC' CHECK (media_type IN ('MUSIC', 'MOVIE')),
    is_trailer      BOOLEAN NOT NULL DEFAULT FALSE,
    trailer_pack_id UUID NULL,
    price_cents     BIGINT NOT NULL CHECK (price_cents >= 0),
    cover_art_b64   TEXT NOT NULL DEFAULT '',
    created_at      TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    updated_at      TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    CONSTRAINT chk_movie_requires_trailer
        CHECK (media_type <> 'MOVIE' OR is_trailer = TRUE OR trailer_pack_id IS NOT NULL)
);

CREATE INDEX IF NOT EXISTS idx_pack_listings_seller_media
    ON pack_listings (seller_id, media_type);

CREATE TABLE IF NOT EXISTS trailer_downloads (
    buyer_id        UUID NOT NULL,
    trailer_pack_id UUID NOT NULL,
    seller_id       UUID NOT NULL,
    download_count  INTEGER NOT NULL DEFAULT 1 CHECK (download_count >= 1),
    last_pulled_at  TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    created_at      TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    PRIMARY KEY (buyer_id, trailer_pack_id)
);

CREATE INDEX IF NOT EXISTS idx_trailer_downloads_seller
    ON trailer_downloads (seller_id);

CREATE TABLE IF NOT EXISTS trailer_download_events (
    id                 UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    receipt_id         UUID NOT NULL,
    buyer_id           UUID NOT NULL,
    seller_id          UUID NOT NULL,
    trailer_pack_id    UUID NOT NULL,
    pack_title         TEXT NOT NULL DEFAULT '',
    pull_number        INTEGER NOT NULL CHECK (pull_number >= 1),
    fee_cents          BIGINT NOT NULL DEFAULT 0 CHECK (fee_cents >= 0),
    seller_cents       BIGINT NOT NULL DEFAULT 0 CHECK (seller_cents >= 0),
    platform_fee_cents BIGINT NOT NULL DEFAULT 0 CHECK (platform_fee_cents >= 0),
    journal_entry_id   UUID NULL REFERENCES journal_entries(id) ON DELETE RESTRICT,
    created_at         TIMESTAMPTZ NOT NULL DEFAULT NOW()
);

CREATE INDEX IF NOT EXISTS idx_trailer_download_events_buyer_created
    ON trailer_download_events (buyer_id, created_at DESC);

CREATE INDEX IF NOT EXISTS idx_trailer_download_events_seller_created
    ON trailer_download_events (seller_id, created_at DESC);

COMMIT;
