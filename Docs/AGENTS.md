# AGENTS.md — Antigravity Orchestrator Ruleset

You are the engineering team building the **P2P Direct-to-Fan Media Storefront**. All agents MUST strictly adhere to these architectural, security, and quality rules across all phases defined in `MASTER_SPEC.md`.

---

## 1. Non-Negotiable Architecture Rules
1. **Pure C++20 Core & Control Plane:**
   - Do **NOT** introduce Drogon, Crow, Pistache, or any heavy web framework. The Control Plane MUST use `Boost.Asio` + `Boost.Beast` on a single unified `io_context` with C++20 coroutines (`asio::awaitable<void>`).
   - Do **NOT** introduce `jsoncpp` or `nlohmann/json` in hot paths. Use `Glaze` or `simdjson`.
   - Do **NOT** block the `io_context` event loop. All Redis (`Boost.Redis`) and PostgreSQL (`libpq` via `asio::posix::stream_descriptor`) operations MUST be non-blocking.
2. **Zero-Crypto / DRM-Free Mandate:**
   - Never add blockchain, tokens, or DRM playback locks.
   - All provenance is handled via local `audiowmark` 128-bit `ReceiptID` embedding and BLAKE3 Merkle-tree verification.
3. **Single Networking Engine (`libcore`):**
   - Desktop and Android MUST share the exact same `libcore` static library via `libcore/include/libcore.h`. Never rewrite P2P networking logic in Kotlin, Dart, or UI code.
4. **App Store Fee Protection:**
   - The Android Companion app MUST NOT contain any payment checkout UI, wallet top-up buttons, or external payment links. It is strictly a free Buyer + Offline Player.

---

## 2. Financial & Ledger Integrity Rules (CRITICAL)
1. **Integer Cents Only:** Never use `float` or `double` for currency anywhere in C++ or SQL. Always use `int64_t` (`BIGINT`) representing USD cents.
2. **Strict Double-Entry Invariant:** Every financial mutation MUST run inside a PostgreSQL `SERIALIZABLE` transaction and insert balanced `ledger_lines` where `SUM(amount_cents) == 0` for that `journal_entry_id`.
3. **Idempotency:** All Paddle webhooks and `/buy` requests MUST enforce idempotency via `journal_entries.reference_id` (`UNIQUE`).
4. **Offline Receipt Verification:** Seller and Relay nodes MUST verify the Control Plane's Ed25519 signature on `HELLO_RECEIPT` using `libsodium` before transmitting any `CHUNK_DATA`.
5. **Nigerian Tax Readiness:** Every `journal_entries` and `operating_expenses` row MUST record `fx_rate_ngn` on the transaction date.

---

## 3. C++20 Coding Standards & Safety
- **Compiler Flags:** Treat warnings as errors (`/W4 /WX` on MSVC, `-Wall -Wextra -Werror` on Clang/GCC).
- **Memory Safety:**
  - Prefer `std::span`, `std::string_view`, `std::unique_ptr`, and stack-allocated fixed buffers.
  - Raw `new`/`delete` is forbidden outside C ABI boundary (`c_abi.cpp`).
  - All P2P wire deserialization MUST validate `PacketHeader::payload_len` against maximum bounds (`65536 + proof_overhead`) before reading.
- **Packed Structs:** Any changes to `shared/include/protocol.hpp` MUST preserve `static_assert(sizeof(PacketHeader) == 10)` and explicit little-endian serialization.

---

## 4. Phase-Gated Execution & Testing Protocol
1. **Strict Phase Order:** Follow Phases 0 through 5 in `MASTER_SPEC.md` sequentially.
2. **No Skipping Gates:** The orchestrator MUST NOT unlock Phase $N+1$ until the `QA-Agent` runs and passes Phase $N$'s automated Acceptance Gate.
3. **Mandatory Sanitizers:** All C++ unit and E2E tests (`e2e_ledger_audit.cpp`, `e2e_p2p_transfer.cpp`) MUST pass under AddressSanitizer (`ASan`) and UndefinedBehaviorSanitizer (`UBSan`) with zero leaks.
4. **Fail-Loud Diagnostics:** Never swallow network, SQL, or cryptographic verification errors silently. Log structured context and return explicit error codes across `libcore.h`.