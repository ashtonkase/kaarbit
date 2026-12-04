---
trigger: glob
globs: "server/**"
description: "C++20 Boost.Asio, Boost.Beast, Boost.Redis, and async libpq rules for the Control Plane"
---

# Control Plane Rules (Boost.Asio + Boost.Beast)

- **Single Event Loop:** All HTTP/REST, WebSocket presence, Redis, and PostgreSQL I/O must run on the unified `boost::asio::io_context` using C++20 `asio::awaitable<void>` coroutines. Never spawn detached background threads or use blocking calls on worker threads.
- **Zero-Allocation Routing:** Use a static `std::string_view` dispatch table in `router.cpp` paired with `Glaze` for JSON serialization. Do not introduce `jsoncpp` or heavy routing frameworks.
- **Presence & Signaling:** Use `Boost.Redis` (RESP3 pipelining) with `asio::cancel_after` timeouts to maintain `store:<id>:online` TTL keys (30s TTL, 15s client heartbeat).
- **Webhook & Receipt Security:** Verify Paddle HMAC signatures before crediting any wallet. Sign all `ReceiptToken` payloads with `libsodium` Ed25519 so Seller/Relay nodes can verify them offline.
