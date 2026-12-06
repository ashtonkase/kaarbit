BEGIN;

CREATE TABLE IF NOT EXISTS series (
    id          UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    creator_id  UUID NOT NULL,
    title       TEXT NOT NULL,
    description TEXT NOT NULL DEFAULT '',
    cover_url   TEXT NOT NULL DEFAULT '',
    media_type  TEXT NOT NULL DEFAULT 'MUSIC' CHECK (media_type IN ('MUSIC', 'MOVIE', 'MIXED')),
    created_at  TIMESTAMPTZ NOT NULL DEFAULT NOW()
);

CREATE TABLE IF NOT EXISTS series_followers (
    series_id   UUID NOT NULL REFERENCES series(id) ON DELETE CASCADE,
    user_id     UUID NOT NULL,
    created_at  TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    PRIMARY KEY (series_id, user_id)
);

CREATE TABLE IF NOT EXISTS notifications (
    id          UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    user_id     UUID NOT NULL,
    series_id   UUID NULL REFERENCES series(id) ON DELETE CASCADE,
    pack_id     UUID NULL,
    message     TEXT NOT NULL,
    is_read     BOOLEAN NOT NULL DEFAULT FALSE,
    created_at  TIMESTAMPTZ NOT NULL DEFAULT NOW()
);

ALTER TABLE pack_listings
    ADD COLUMN IF NOT EXISTS series_id UUID NULL REFERENCES series(id) ON DELETE SET NULL,
    ADD COLUMN IF NOT EXISTS episode_number INT NULL;

CREATE INDEX IF NOT EXISTS idx_series_creator_created
    ON series (creator_id, created_at DESC);

CREATE INDEX IF NOT EXISTS idx_series_followers_user
    ON series_followers (user_id, created_at DESC);

CREATE INDEX IF NOT EXISTS idx_notifications_user_created
    ON notifications (user_id, created_at DESC);

CREATE INDEX IF NOT EXISTS idx_notifications_user_unread
    ON notifications (user_id)
    WHERE is_read = FALSE;

CREATE INDEX IF NOT EXISTS idx_pack_listings_series_episode
    ON pack_listings (series_id, episode_number);

COMMIT;
