BEGIN;

CREATE TABLE IF NOT EXISTS user_library_entitlements (
    user_id     UUID NOT NULL,
    pack_id     UUID NOT NULL,
    seller_id   UUID NOT NULL,
    pack_title  TEXT NOT NULL DEFAULT '',
    source      TEXT NOT NULL DEFAULT 'purchase' CHECK (source IN ('purchase', 'creator')),
    archived_at TIMESTAMPTZ NULL,
    created_at  TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    updated_at  TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    PRIMARY KEY (user_id, pack_id)
);

CREATE INDEX IF NOT EXISTS idx_user_library_entitlements_user_active
    ON user_library_entitlements (user_id, created_at DESC)
    WHERE archived_at IS NULL;

CREATE INDEX IF NOT EXISTS idx_user_library_entitlements_user_archived
    ON user_library_entitlements (user_id, archived_at DESC)
    WHERE archived_at IS NOT NULL;

INSERT INTO user_library_entitlements (user_id, pack_id, seller_id, pack_title, source, archived_at, created_at, updated_at)
SELECT DISTINCT ON (r.buyer_id, r.pack_id)
       r.buyer_id,
       r.pack_id,
       r.seller_id,
       r.pack_title,
       'purchase',
       NULL,
       r.created_at,
       r.created_at
FROM receipts r
WHERE r.is_trailer = FALSE
ORDER BY r.buyer_id, r.pack_id, r.created_at ASC
ON CONFLICT (user_id, pack_id) DO NOTHING;

INSERT INTO user_library_entitlements (user_id, pack_id, seller_id, pack_title, source, archived_at, created_at, updated_at)
SELECT pl.seller_id,
       pl.pack_id,
       pl.seller_id,
       pl.title,
       'creator',
       NULL,
       pl.created_at,
       pl.updated_at
FROM pack_listings pl
WHERE pl.is_trailer = FALSE
ON CONFLICT (user_id, pack_id) DO NOTHING;

COMMIT;
