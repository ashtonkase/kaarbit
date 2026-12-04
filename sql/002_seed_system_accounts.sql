BEGIN;

INSERT INTO accounts (owner_user_id, code, type, currency)
VALUES
    (NULL, 'SYS_PADDLE_CASH', 'ASSET', 'USD'),
    (NULL, 'SYS_REV_FEE',     'REVENUE', 'USD'),
    (NULL, 'SYS_RELAY_POOL',  'LIABILITY', 'USD')
ON CONFLICT (code) DO NOTHING;

COMMIT;
