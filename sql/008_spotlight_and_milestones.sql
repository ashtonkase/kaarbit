BEGIN;

CREATE TABLE IF NOT EXISTS wishlists (
    id          UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    user_id     UUID NOT NULL,
    item_type   VARCHAR(16) NOT NULL CHECK (item_type IN ('song', 'movie')),
    pack_id     UUID NOT NULL,
    track_index INTEGER NOT NULL DEFAULT 0 CHECK (track_index >= 0),
    created_at  TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    UNIQUE (user_id, pack_id, track_index)
);

CREATE INDEX IF NOT EXISTS idx_wishlists_pack_track
    ON wishlists (pack_id, track_index);

CREATE INDEX IF NOT EXISTS idx_wishlists_user_created
    ON wishlists (user_id, created_at DESC);

CREATE TABLE IF NOT EXISTS spotlight_signals (
    id          UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    signal_type VARCHAR(32) NOT NULL CHECK (signal_type IN ('wishlist', 'preview_complete', 'purchase')),
    user_id     UUID NOT NULL,
    pack_id     UUID NOT NULL,
    track_index INTEGER NOT NULL DEFAULT 0 CHECK (track_index >= 0),
    weight      INTEGER NOT NULL CHECK (weight > 0),
    created_at  TIMESTAMPTZ NOT NULL DEFAULT NOW()
);

CREATE INDEX IF NOT EXISTS idx_spotlight_signals_created
    ON spotlight_signals (created_at DESC);

CREATE INDEX IF NOT EXISTS idx_spotlight_signals_pack_track_created
    ON spotlight_signals (pack_id, track_index, created_at DESC);

CREATE INDEX IF NOT EXISTS idx_spotlight_signals_dedup
    ON spotlight_signals (signal_type, user_id, pack_id, track_index, created_at DESC);

CREATE TABLE IF NOT EXISTS spotlight_chart (
    id               UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    category         VARCHAR(16) NOT NULL CHECK (category IN ('song', 'movie')),
    rank             INTEGER NOT NULL CHECK (rank >= 0),
    previous_rank    INTEGER NULL,
    pack_id          UUID NOT NULL,
    track_index      INTEGER NOT NULL DEFAULT 0 CHECK (track_index >= 0),
    title            TEXT NOT NULL DEFAULT '',
    artist_id        UUID NOT NULL,
    demand_score     DOUBLE PRECISION NOT NULL DEFAULT 0.0,
    serving_mode     VARCHAR(32) NOT NULL DEFAULT 'CREATOR_DIRECT'
                     CHECK (serving_mode IN ('CREATOR_DIRECT', 'KAARBIT_HOSTED')),
    hosted_path      TEXT NOT NULL DEFAULT '',
    entered_at       TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    grace_expires_at TIMESTAMPTZ NULL,
    updated_at       TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    UNIQUE (category, pack_id, track_index)
);

CREATE INDEX IF NOT EXISTS idx_spotlight_chart_category_rank
    ON spotlight_chart (category, rank ASC);

CREATE INDEX IF NOT EXISTS idx_spotlight_chart_grace
    ON spotlight_chart (grace_expires_at)
    WHERE grace_expires_at IS NOT NULL;

CREATE TABLE IF NOT EXISTS creator_milestones (
    id            UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    creator_id    UUID NOT NULL,
    milestone_key VARCHAR(64) NOT NULL,
    metadata_json TEXT NOT NULL DEFAULT '{}',
    unlocked_at   TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    celebrated_at TIMESTAMPTZ NULL,
    emailed_at    TIMESTAMPTZ NULL,
    UNIQUE (creator_id, milestone_key)
);

CREATE INDEX IF NOT EXISTS idx_creator_milestones_uncelebrated
    ON creator_milestones (creator_id, unlocked_at ASC)
    WHERE celebrated_at IS NULL;

COMMIT;
