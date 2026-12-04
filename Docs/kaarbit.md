Below is the complete, self-contained **Master Specification & Antigravity Orchestrator Execution Plan**. You can drop this directly into your repository as `MASTER_SPEC.md` and hand it to your Antigravity orchestrator to assign, build, and verify end-to-end.

---

# Project Spec: P2P Direct-to-Fan Media Storefront (C++20)

## 1. System Architecture & Tech Stack

* **Control Plane (`server/`):** Single C++20 binary built on **Boost.Asio + Boost.Beast** (unified `io_context`, C++20 `co_await` coroutines), **Boost.Redis** (RESP3 presence & signaling), **libpq** (non-blocking async PostgreSQL), **Glaze** (zero-copy JSON), and **libsodium** (Ed25519 receipt signing).
* **Shared P2P Engine (`libcore/`):** Pure C++20 static library exposing a flat C ABI (`libcore.h`). Uses **`libdatachannel` v0.25.0** (ICE/STUN/TURN + DTLS/SCTP), **`libblake3`** (SIMD Merkle-tree chunk verification), and **`audiowmark`** (local 128-bit DSP buyer watermarking).
* **Clients:**
* **Windows Desktop (`clients/desktop/`):** Full Node (Seller + Buyer + Opt-In Relay Mode) linking `libcore` directly.
* **Android Companion (`clients/android/`):** Buyer + Offline Player wrapping `libcore` via JNI/FFI (0% Play Store fee; no in-app checkout).


* **Payments & Tax:** Merchant of Record (Paddle) handles Pay-In + global VAT/Sales Tax. Credits are non-withdrawable. Creators are paid 85% royalties (Net-30, $50 min). PostgreSQL runs a strict **Double-Entry Ledger** from Day 1 for Nigerian NRS/CAC compliance.

---

## 2. CMake Monorepo Layout

```text
p2p-storefront/
├── CMakeLists.txt                 # Root C++20 workspace (MSVC v145 / Clang / Android NDK)
├── vcpkg.json                     # boost-asio, boost-beast, boost-redis, libpq, libsodium, glaze, blake3, libdatachannel
├── sql/
│   └── 001_double_entry_ledger.sql
├── shared/
│   └── include/
│       └── protocol.hpp           # Packed binary wire structs shared by server & libcore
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
└── tests/
    ├── e2e_p2p_transfer.cpp       # Automated loopback NAT + drop-at-50% resume + watermark verify
    └── e2e_ledger_audit.cpp       # Double-entry zero-sum invariant + Relay 3% split verification

```

---

## 3. Double-Entry PostgreSQL Ledger Schema (`sql/001_double_entry_ledger.sql`)

Every financial event must balance to zero (`SUM(amount_cents) = 0` per `journal_entry_id`). All amounts are stored in **integer USD cents** (plus `fx_rate_ngn` snapshot for Nigerian NRS/CAC reporting).

```sql
CREATE TYPE account_type AS ENUM ('ASSET', 'LIABILITY', 'EQUITY', 'REVENUE', 'EXPENSE');

CREATE TABLE accounts (
    id              BIGSERIAL PRIMARY KEY,
    owner_user_id   UUID NULL,                  -- NULL for system accounts (Platform Cash, Platform Revenue, Relay Pool)
    code            VARCHAR(64) UNIQUE NOT NULL,-- e.g., 'SYS_PADDLE_CASH', 'USER_WALLET_<uuid>', 'CREATOR_PAYABLE_<uuid>', 'SYS_REV_FEE'
    type            account_type NOT NULL,
    currency        CHAR(3) NOT NULL DEFAULT 'USD',
    created_at      TIMESTAMPTZ NOT NULL DEFAULT NOW()
);

CREATE TABLE journal_entries (
    id              UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    reference_type  VARCHAR(32) NOT NULL,       -- 'WALLET_TOPUP', 'PACK_PURCHASE', 'RELAY_REWARD', 'CREATOR_PAYOUT', 'OPEX'
    reference_id    VARCHAR(128) UNIQUE NOT NULL,
    fx_rate_ngn     NUMERIC(12,4) NOT NULL,     -- CBN official rate on transaction date for NRS reporting
    description     TEXT NOT NULL,
    created_at      TIMESTAMPTZ NOT NULL DEFAULT NOW()
);

CREATE TABLE ledger_lines (
    id                BIGSERIAL PRIMARY KEY,
    journal_entry_id  UUID NOT NULL REFERENCES journal_entries(id) ON DELETE RESTRICT,
    account_id        BIGINT NOT NULL REFERENCES accounts(id) ON DELETE RESTRICT,
    amount_cents      BIGINT NOT NULL,          -- Positive = Debit, Negative = Credit (Sum per journal_entry MUST = 0)
    created_at        TIMESTAMPTZ NOT NULL DEFAULT NOW()
);

CREATE TABLE receipts (
    receipt_id        UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    buyer_id          UUID NOT NULL,
    seller_id         UUID NOT NULL,
    pack_id           UUID NOT NULL,
    relay_user_id     UUID NULL,                -- Populated if fulfilled by an Opt-In Relay Node (earns 3% from Platform 15% cut)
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

## 4. Packed Binary Wire Protocol (`shared/include/protocol.hpp`)

All P2P traffic over the `libdatachannel` SCTP DataChannel uses a fixed **10-byte little-endian header**.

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
    FLAG_NONE              = 0x00,
    FLAG_IS_RELAY_CANONICAL= 0x01, // Payload is encrypted canonical blob; Buyer must decrypt + watermark locally
    FLAG_LAST_CHUNK        = 0x02
};

#pragma pack(push, 1)
struct PacketHeader {
    uint8_t  msg_type;     // MsgType
    uint8_t  flags;        // MsgFlags
    uint32_t chunk_index;  // 0-based 64 KiB block index (or 0 for control messages)
    uint32_t payload_len;  // Byte length of following payload (max 65536 + proof overhead)
};
#pragma pack(pop)

static_assert(sizeof(PacketHeader) == 10, "PacketHeader must be exactly 10 bytes");

} // namespace p2p

```

---

## 5. Shared `libcore` C ABI Header (`libcore/include/libcore.h`)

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
int core_seller_set_store_open(CoreNode* node, int is_open); // Starts/stops 15s presence heartbeat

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

## 6. Antigravity Orchestrator Execution Plan

Hand these phases sequentially to your Antigravity orchestrator. **Strict Rule:** Do not advance to Phase $N+1$ until Phase $N$'s End-to-End Acceptance Gate passes automatically.

### Phase 0: Workspace, Dependencies & Database Bootstrap

* **Assigned Agents:** `DevOps-Agent`, `DB-Agent`
* **Tasks:**
1. Initialize CMake C++20 monorepo with `vcpkg.json` pinning `boost-asio`, `boost-beast`, `boost-redis`, `libpq`, `libsodium`, `glaze`, `blake3`, and `libdatachannel` (v0.25.0).
2. Spin up local PostgreSQL + Redis containers and apply `sql/001_double_entry_ledger.sql`.
3. Seed system accounts (`SYS_PADDLE_CASH`, `SYS_REV_FEE`, `SYS_RELAY_POOL`).


* **Acceptance Gate:** `cmake --build --preset release` compiles empty targets cleanly on MSVC v145; SQL migration applies with zero errors.

### Phase 1: Control Plane (Boost.Asio + Beast + Double-Entry Ledger)

* **Assigned Agents:** `Backend-Agent`, `QA-Agent`
* **Tasks:**
1. Implement unified `io_context` listener in `server/src/main.cpp` handling HTTP/REST + WebSocket upgrades.
2. Build zero-allocation router (`router.cpp`) for `/webhook/paddle`, `/stores/online`, `/buy`, and `/relay/claim`.
3. Wire `Boost.Redis` heartbeats (`store:<id>:online` with 30s TTL) and WebRTC SDP/ICE relay in `ws_presence.cpp`.
4. Implement async `libpq` `SERIALIZABLE` double-entry transactions in `ledger_db.cpp` returning Ed25519-signed `ReceiptToken`.


* **Acceptance Gate (`e2e_ledger_audit.cpp`):** Simulated Paddle top-up ($20) -> Pack purchase ($10) -> Relay claim (3% = $0.30). Assert `SUM(amount_cents) == 0` across all `ledger_lines`, Buyer balance = $10.00, Seller payable = $8.50, Relay balance = $0.30, Platform net revenue = $1.20.

### Phase 2: Shared `libcore` P2P Engine, BLAKE3 & Watermarking

* **Assigned Agents:** `Systems-Agent`, `DSP-Agent`, `QA-Agent`
* **Tasks:**
1. Implement `p2p_session.cpp` using `libdatachannel` SCTP DataChannels and `protocol.hpp` 10-byte framing.
2. Implement `chunk_store.cpp` with 64 KiB BLAKE3 Merkle-tree verification and `.part` bitfield resume.
3. Integrate `audiowmark` in `watermark.cpp` for Seller on-the-fly 128-bit `ReceiptID` embedding and Relay encrypted canonical blob unpacking.
4. Expose all functions through `libcore/include/libcore.h`.


* **Acceptance Gate (`e2e_p2p_transfer.cpp`):** Spawn two `CoreNode` instances connected via the Phase 1 Control Plane. Transfer a 20 MB audio pack, **force-kill the Seller node at 50%**, restart it, and verify the Buyer resumes from chunk 50%, passes BLAKE3 root verification, and `core_verify_watermark()` extracts the exact `ReceiptID`.

### Phase 3: Windows Desktop Client (Seller + Buyer + Relay Mode)

* **Assigned Agents:** `Desktop-UI-Agent`, `QA-Agent`
* **Tasks:**
1. Build minimalist, icon-driven C++ UI (Dear ImGui or Qt) linking `libcore` statically.
2. Implement **Seller View** (folder mount, JSON manifest, "Open/Closed" toggle).
3. Implement **Buyer View** (live online store directory, wallet balance, one-click pull, local player).
4. Implement **Relay Mode Settings** (opt-in toggle, max upload kbps, max cache GB).


* **Acceptance Gate:** Manual/automated UI test: Seller opens store -> Buyer sees live "Open" badge within 2 seconds -> Buyer pulls pack -> Audio plays locally.

### Phase 4: Android Companion App (Buyer + Offline Player)

* **Assigned Agents:** `Mobile-Agent`, `QA-Agent`
* **Tasks:**
1. Cross-compile `libcore` for `arm64-v8a` using Android NDK.
2. Wrap `libcore.h` via JNI (Kotlin) or `dart:ffi` (Flutter).
3. Build free Companion UI (zero checkout buttons, displays owned library, pulls from open PC/Relay nodes, plays offline).


* **Acceptance Gate:** Android emulator/device on cellular/hotspot pulls a purchased pack from a Windows PC Seller node behind a different NAT and plays it in Airplane Mode.

### Phase 5: End-to-End Stress Test & Nigerian Tax Export CLI

* **Assigned Agents:** `QA-Agent`, `Backend-Agent`
* **Tasks:**
1. Run 50 concurrent simulated P2P pulls (mix of direct Seller and Opt-In Relay nodes) against the Control Plane.
2. Build a lightweight CLI (`tools/nrs_export`) that reads `journal_entries`, `ledger_lines`, and `operating_expenses` to output a balanced IFRS-for-SMEs Profit & Loss CSV and checks rolling 12-month NGN turnover against the ₦50M / ₦100M / ₦120M thresholds.


* **Acceptance Gate:** Zero memory leaks (AddressSanitizer/Valgrind clean), 100% ledger balance parity, and valid NRS/CAC summary CSV generated directly from live test DB.