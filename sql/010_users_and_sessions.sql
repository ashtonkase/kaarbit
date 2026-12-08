BEGIN;

CREATE TABLE IF NOT EXISTS users (
    id           UUID PRIMARY KEY,
    display_name TEXT NOT NULL DEFAULT 'KAARBIT Member',
    email        TEXT NOT NULL DEFAULT '',
    created_at   TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    updated_at   TIMESTAMPTZ NOT NULL DEFAULT NOW()
);

CREATE INDEX IF NOT EXISTS idx_users_created_at
    ON users (created_at DESC);

-- Backfill existing UUID identities from legacy tables so existing accounts remain valid.
INSERT INTO users (id)
SELECT DISTINCT owner_user_id
  FROM accounts
 WHERE owner_user_id IS NOT NULL
ON CONFLICT (id) DO NOTHING;

INSERT INTO users (id)
SELECT DISTINCT seller_id
  FROM pack_listings
 WHERE seller_id IS NOT NULL
ON CONFLICT (id) DO NOTHING;

INSERT INTO users (id)
SELECT DISTINCT buyer_id
  FROM receipts
 WHERE buyer_id IS NOT NULL
ON CONFLICT (id) DO NOTHING;

INSERT INTO users (id)
SELECT DISTINCT seller_id
  FROM receipts
 WHERE seller_id IS NOT NULL
ON CONFLICT (id) DO NOTHING;

INSERT INTO users (id)
SELECT DISTINCT creator_id
  FROM series
 WHERE creator_id IS NOT NULL
ON CONFLICT (id) DO NOTHING;

INSERT INTO users (id)
SELECT DISTINCT user_id
  FROM user_library_entitlements
 WHERE user_id IS NOT NULL
ON CONFLICT (id) DO NOTHING;

-- Persist full pack manifest fields in pack_listings.
ALTER TABLE pack_listings
    ADD COLUMN IF NOT EXISTS description TEXT NOT NULL DEFAULT '',
    ADD COLUMN IF NOT EXISTS preview_track_rel_path TEXT NOT NULL DEFAULT '',
    ADD COLUMN IF NOT EXISTS file_name TEXT NOT NULL DEFAULT '',
    ADD COLUMN IF NOT EXISTS file_count INTEGER NOT NULL DEFAULT 1,
    ADD COLUMN IF NOT EXISTS track_names TEXT[] NOT NULL DEFAULT '{}',
    ADD COLUMN IF NOT EXISTS is_mounted BOOLEAN NOT NULL DEFAULT TRUE;

COMMIT;
