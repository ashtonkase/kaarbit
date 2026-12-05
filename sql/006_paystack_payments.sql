BEGIN;

INSERT INTO accounts (owner_user_id, code, type, currency)
VALUES
    (NULL, 'SYS_PAYSTACK_CASH', 'ASSET', 'USD')
ON CONFLICT (code) DO NOTHING;

COMMIT;
