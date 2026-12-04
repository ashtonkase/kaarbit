# Master Specification: P2P Direct-to-Fan Media Storefront (C++20)

## 1. Executive Summary & Core Premise
A zero-crypto, fiat-first, DRM-free P2P media storefront for AI-assisted music, audio assets, video, and indie game builds.
- **Zero-Storage Platform:** Creators host their own catalogs and storefront assets on their PCs. Toggleable live presence ("Open Store" / "Closed Store") turns home uptime into a feature.
- **Local Pulls, Not Streaming:** Buyers pull purchased packs locally over P2P with resumable 64 KiB BLAKE3 Merkle-tree verification.
- **Provenance Over DRM:** Files are DRM-free. Seller nodes embed an imperceptible 128-bit `ReceiptID` watermark on the fly before transfer for leak tracking and provenance.
- **Opt-In Relay Mode (Retention Engine):** PC buyers can opt in to seed encrypted canonical blobs in the background, earning 3% of the platform's 15% cut as non-withdrawable store credit.
- **Mobile Companion (0% App Store Fee):** Android app is strictly a free Buyer + Offline Player with zero in-app checkout.

---

## 2. System Architecture & Tech Stack

### 2.1 Control Plane (`server/`)
- **Runtime:** Single C++20 binary on a unified `boost::asio::io_context` thread pool using C++20 coroutines (`asio::awaitable<void>`).
- **HTTP/WebSocket:** `Boost.Beast` (unified listener handling HTTPS/REST and WebSocket upgrades on one port).
- **Routing & JSON:** Custom zero-allocation `std::string_view` dispatch router + `Glaze` (or `simdjson`).
- **Presence & Signaling:** `Boost.Redis` (RESP3 automatic pipelining) for `store:<id>:online` TTL heartbeats and WebRTC SDP/ICE signaling relay.
- **Database:** Non-blocking `libpq` wired into `asio::posix::stream_descriptor` running strict `SERIALIZABLE` double-entry ledger transactions in PostgreSQL.
- **Cryptography:** `libsodium` for Ed25519 `ReceiptToken` signing.

### 2.2 Shared P2P Engine (`libcore/`)
- **Distribution:** Pure C++20 static library exposing a flat C ABI (`libcore.h`) for Windows x64 and Android `arm64-v8a`.
- **Transport:** `libdatachannel` v0.25.0 (ICE/STUN/TURN via `libjuice`, DTLS, reliable SCTP DataChannels).
- **Integrity:** `libblake3` SIMD Merkle-tree verification over 64 KiB transfer chunks with `.part` bitfield resume.
- **Watermarking:** `audiowmark` local DSP pass for 128-bit `ReceiptID` embedding.

### 2.3 Payments, Payouts & Nigerian Tax Compliance
- **Pay-In (MoR):** Paddle (Merchant of Record) handles global VAT/GST/Sales Tax and card processing. Buyers purchase non-withdrawable Platform Credits ($10–$20 wallet top-ups to avoid micro-transaction fee drag).
- **Pay-Out:** Creators are independent licensors paid 85% royalties on a Net-30 schedule ($50 minimum threshold) via Payoneer, Wise, or Paystack Transfers.
- **Nigerian Compliance (NTAA 2025 / CAMA 2020):** PostgreSQL tracks all inflows, 85% creator royalty COGS, and `operating_expenses` with CBN FX rate snapshots (`fx_rate_ngn`) to monitor rolling 12-month turnover against the ₦50M (VAT), ₦100M (Small Company 0% CIT), and ₦120M (CAMA Audit Exemption) thresholds.

---

## 3. CMake Monorepo Layout

```text
p2p-storefront/
├── CMakeLists.txt                 # Root C++20 workspace (MSVC v145 / Clang / Android NDK)
├── vcpkg.json                     # boost-asio, boost-beast, boost-redis, libpq, libsodium, glaze, blake3, libdatachannel
├── AGENTS.md                      # Antigravity orchestrator persistent rules
├── MASTER_SPEC.md                 # This specification
├── sql/
│   └── 001_double_entry_ledger.sql
├── shared/
│   └── include/
│       └── protocol.hpp           # Packed 10-byte binary wire structs
├── libcore/
│   ├── CMakeLists.txt
│   ├── include/
│   │   └── libcore.h              # Flat C ABI for Desktop & Android JNI/FFI
│   └── src/
│       ├── p2p_session.cpp        # libdatachannel SCTP state machine
│       ├── chunk_store.cpp        # 64 KiB BLAKE3 Merkle verifier + .part resume
│       ├── watermark.cpp          # Local audiowmark DSP pass + Relay canonical encryption
│       └── c_abi.cpp              # C ABI wrapper
├── server/
│   ├── CMakeLists.txt
│   └── src/
│       ├── main.cpp               # Unified Boost.Asio io_context
│       ├── router.cpp             # Zero-allocation std::string_view REST router
│       ├── ws_presence.cpp        # WebSocket heartbeats + Boost.Redis TTL + SDP relay
│       ├── ledger_db.cpp          # Async libpq SERIALIZABLE double-entry transactions
│       └── paddle_webhook.cpp     # HMAC verification + wallet credit issuance
├── clients/
│   ├── desktop/                   # Windows C++ (Dear ImGui / Qt) Seller + Buyer + Relay UI
│   └── android/                   # Android Companion (Kotlin JNI or Flutter FFI)
├── tools/
│   └── nrs_export/                # Nigerian NRS/CAC IFRS-for-SMEs CSV & threshold CLI
└── tests/
    ├── e2e_p2p_transfer.cpp       # Loopback NAT + kill-at-50% resume + watermark verify
    └── e2e_ledger_audit.cpp       # Double-entry zero-sum invariant + Relay 3% split
```

---

## 4. Double-Entry PostgreSQL Ledger Schema (`sql/001_double_entry_ledger.sql`)

All monetary values are stored in integer USD cents. Every `journal_entry_id` MUST satisfy `SUM(amount_cents) = 0`.

```sql
CREATE TYPE account_type AS ENUM ('ASSET', 'LIABILITY', 'EQUITY', 'REVENUE', 'EXPENSE');

CREATE TABLE accounts (
    id              BIGSERIAL PRIMARY KEY,
    owner_user_id   UUID NULL,                  -- NULL for system accounts
    code            VARCHAR(64) UNIQUE NOT NULL,-- e.g., 'SYS_PADDLE_CASH', 'USER_WALLET_<uuid>', 'CREATOR_PAYABLE_<uuid>', 'SYS_REV_FEE'
    type            account_type NOT NULL,
    currency        CHAR(3) NOT NULL DEFAULT 'USD',
    created_at      TIMESTAMPTZ NOT NULL DEFAULT NOW()
);

CREATE TABLE journal_entries (
    id              UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    reference_type  VARCHAR(32) NOT NULL,       -- 'WALLET_TOPUP', 'PACK_PURCHASE', 'RELAY_REWARD', 'CREATOR_PAYOUT', 'OPEX'
    reference_id    VARCHAR(128) UNIQUE NOT NULL,
    fx_rate_ngn     NUMERIC(12,4) NOT NULL,     -- CBN official rate on transaction date
    description     TEXT NOT NULL,
    created_at      TIMESTAMPTZ NOT NULL DEFAULT NOW()
);

CREATE TABLE ledger_lines (
    id                BIGSERIAL PRIMARY KEY,
    journal_entry_id  UUID NOT NULL REFERENCES journal_entries(id) ON DELETE RESTRICT,
    account_id        BIGINT NOT NULL REFERENCES accounts(id) ON DELETE RESTRICT,
    amount_cents      BIGINT NOT NULL,          -- Positive = Debit, Negative = Credit
    created_at        TIMESTAMPTZ NOT NULL DEFAULT NOW()
);

CREATE TABLE receipts (
    receipt_id        UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    buyer_id          UUID NOT NULL,
    seller_id         UUID NOT NULL,
    pack_id           UUID NOT NULL,
    relay_user_id     UUID NULL,                -- Populated if fulfilled by Opt-In Relay Node (earns 3% from Platform 15% cut)
    amount_cents      BIGINT NOT NULL,
    ed25519_signature BYTEA NOT NULL,           -- Signed by Control Plane; verified offline by Seller/Relay
    created_at        TIMESTAMPTZ NOT NULL DEFAULT NOW()
);

CREATE TABLE operating_expenses (
    id                BIGSERIAL PRIMARY KEY,
    category          VARCHAR(64) NOT NULL,     -- 'VPS', 'CODE_SIGNING', 'LEGAL', 'DOMAIN'
    vendor_name       VARCHAR(128) NOT NULL,
    vendor_tin        VARCHAR(32) NULL,         -- For Nigerian WHT compliance flagging
    amount_cents      BIGINT NOT NULL,
    fx_rate_ngn       NUMERIC(12,4) NOT NULL,
    incurred_at       TIMESTAMPTZ NOT NULL DEFAULT NOW()
);
```

---

## 5. Packed Binary Wire Protocol (`shared/include/protocol.hpp`)

```cpp
#pragma once
#include <cstdint>

namespace p2p {

enum class MsgType : uint8_t {
    HELLO_RECEIPT    = 0x01, // Buyer -> Seller/Relay: Ed25519 signed ReceiptToken
    SESSION_MANIFEST = 0x02, // Seller/Relay -> Buyer: File list, 64 KiB chunk count, BLAKE3 root + subtree hashes
    CHUNK_REQ        = 0x03, // Buyer -> Seller/Relay: Bitfield of missing 64 KiB chunk indices
    CHUNK_DATA       = 0x04, // Seller/Relay -> Buyer: Raw 64 KiB block (watermarked if Seller, encrypted canonical if Relay)
    TRANSFER_ACK     = 0x05, // Buyer -> Seller/Relay: Verified BLAKE3 root confirmation (triggers Relay 3% reward claim)
    RELAY_KEY_REQ    = 0x06, // Buyer -> Control Plane (WS): Request canonical decryption key after Relay pull
    ERROR_ABORT      = 0xFF
};

enum MsgFlags : uint8_t {
    FLAG_NONE               = 0x00,
    FLAG_IS_RELAY_CANONICAL = 0x01, // Payload is encrypted canonical blob; Buyer decrypts + watermarks locally
    FLAG_LAST_CHUNK         = 0x02
};

#pragma pack(push, 1)
struct PacketHeader {
    uint8_t  msg_type;     // MsgType
    uint8_t  flags;        // MsgFlags
    uint32_t chunk_index;  // 0-based 64 KiB block index (0 for control messages)
    uint32_t payload_len;  // Byte length of following payload
};
#pragma pack(pop)

static_assert(sizeof(PacketHeader) == 10, "PacketHeader must be exactly 10 bytes");

} // namespace p2p
```

---

## 6. Shared `libcore` C ABI (`libcore/include/libcore.h`)

```c
#pragma once
#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct CoreNode CoreNode;

typedef enum {
    CORE_ROLE_BUYER  = 0,
    CORE_ROLE_SELLER = 1,
    CORE_ROLE_RELAY  = 2 // PC-only opt-in seeding
} CoreRole;

typedef void (*CoreProgressCb)(const char* pack_id, uint32_t chunks_done, uint32_t chunks_total, void* user_data);
typedef void (*CoreStatusCb)(int status_code, const char* message, void* user_data);

CoreNode* core_create(const char* control_plane_ws_url, const char* auth_jwt, const char* storage_dir);
void      core_destroy(CoreNode* node);

// Seller Mode (PC Only)
int core_seller_mount_folder(CoreNode* node, const char* pack_id, const char* folder_path);
int core_seller_set_store_open(CoreNode* node, int is_open);

// Buyer Mode (PC & Android)
int core_buyer_pull_pack(CoreNode* node, const char* pack_id, const uint8_t* receipt_token, size_t token_len,
                         CoreProgressCb progress_cb, CoreStatusCb status_cb, void* user_data);

// Relay Mode (PC Only, Opt-In)
int core_relay_configure(CoreNode* node, int enabled, uint32_t max_upload_kbps, uint64_t max_cache_bytes);

// Provenance / Watermark Verification
int core_verify_watermark(const char* audio_file_path, char* out_receipt_id_buf, size_t buf_len);

#ifdef __cplusplus
}
#endif
```

---

## 7. Phased Orchestrator Execution Plan

> **Hard Rule:** Do not advance to Phase $N+1$ until Phase $N$'s Acceptance Gate passes automatically in CI/local test runner.

### Phase 0: Workspace, Dependencies & Database Bootstrap
- **Agents:** `DevOps-Agent`, `DB-Agent`
- **Deliverables:**
  1. CMake C++20 monorepo + `vcpkg.json` pinning all dependencies.
  2. Local PostgreSQL + Redis containers running `sql/001_double_entry_ledger.sql`.
  3. Seeded system accounts (`SYS_PADDLE_CASH`, `SYS_REV_FEE`, `SYS_RELAY_POOL`).
- **Acceptance Gate:** Clean C++20 release build on MSVC v145; SQL migration applies with zero errors.

### Phase 1: Control Plane (`Boost.Asio` + `Boost.Beast` + Double-Entry Ledger)
- **Agents:** `Backend-Agent`, `QA-Agent`
- **Deliverables:**
  1. Unified `io_context` listener handling HTTP/REST + WebSocket upgrades (`server/src/main.cpp`).
  2. Zero-allocation router (`router.cpp`) for `/webhook/paddle`, `/stores/online`, `/buy`, and `/relay/claim`.
  3. `Boost.Redis` heartbeats (`store:<id>:online`, 30s TTL) + WebRTC SDP/ICE relay (`ws_presence.cpp`).
  4. Async `libpq` `SERIALIZABLE` double-entry transactions returning Ed25519-signed `ReceiptToken` (`ledger_db.cpp`).
- **Acceptance Gate (`tests/e2e_ledger_audit.cpp`):** Simulated Paddle top-up ($20) -> Pack purchase ($10) -> Relay claim (3% = $0.30). Assert `SUM(amount_cents) == 0` across all `ledger_lines`, Buyer = $10.00, Seller Payable = $8.50, Relay = $0.30, Platform Net = $1.20.

### Phase 2: Shared `libcore` P2P Engine, BLAKE3 & Watermarking
- **Agents:** `Systems-Agent`, `DSP-Agent`, `QA-Agent`
- **Deliverables:**
  1. `p2p_session.cpp` using `libdatachannel` SCTP DataChannels and `protocol.hpp` 10-byte framing.
  2. `chunk_store.cpp` with 64 KiB BLAKE3 Merkle verification and `.part` bitfield resume.
  3. `watermark.cpp` integrating `audiowmark` for Seller on-the-fly 128-bit `ReceiptID` embedding and Relay encrypted canonical blob unpacking.
  4. Flat C ABI wrapper (`c_abi.cpp`).
- **Acceptance Gate (`tests/e2e_p2p_transfer.cpp`):** Spawn two `CoreNode` instances via Phase 1 Control Plane. Transfer a 20 MB audio pack, **force-kill the Seller at 50%**, restart Seller, and assert Buyer resumes cleanly, passes BLAKE3 root verification, and `core_verify_watermark()` extracts the exact `ReceiptID`.

### Phase 3: Windows Desktop Client (Seller + Buyer + Relay Mode)
- **Agents:** `Desktop-UI-Agent`, `QA-Agent`
- **Deliverables:**
  1. Minimalist, icon-driven C++ UI (Dear ImGui or Qt) statically linking `libcore`.
  2. Seller View (folder mount, JSON manifest, Open/Closed toggle).
  3. Buyer View (live online store directory, wallet balance, one-click pull, local player).
  4. Relay Mode Settings (opt-in toggle, max upload kbps, max cache GB).
- **Acceptance Gate:** Seller opens store -> Buyer sees live "Open" badge within 2s -> Buyer pulls pack -> Audio plays locally.

### Phase 4: Android Companion App (Buyer + Offline Player)
- **Agents:** `Mobile-Agent`, `QA-Agent`
- **Deliverables:**
  1. Cross-compile `libcore` for `arm64-v8a` via Android NDK.
  2. Wrap `libcore.h` via JNI (Kotlin) or `dart:ffi` (Flutter).
  3. Free Companion UI with **zero checkout buttons** (displays owned library, pulls from open PC/Relay nodes, plays offline).
- **Acceptance Gate:** Android device/emulator on cellular/hotspot pulls a purchased pack from a Windows PC Seller behind a different NAT and plays it in Airplane Mode.

### Phase 5: End-to-End Stress Test & Nigerian Tax Export CLI
- **Agents:** `QA-Agent`, `Backend-Agent`
- **Deliverables:**
  1. 50 concurrent simulated P2P pulls (mix of direct Seller and Opt-In Relay nodes) against the Control Plane.
  2. `tools/nrs_export` CLI reading `journal_entries`, `ledger_lines`, and `operating_expenses` to output a balanced IFRS-for-SMEs Profit & Loss CSV and check rolling 12-month NGN turnover against ₦50M / ₦100M / ₦120M thresholds.
- **Acceptance Gate:** Zero memory leaks (AddressSanitizer clean), 100% ledger balance parity, and valid NRS/CAC summary CSV generated from live test DB.