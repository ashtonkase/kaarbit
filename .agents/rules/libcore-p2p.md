---
trigger: glob
globs: "libcore/**, shared/**"
description: "Shared C++20 libcore P2P networking, BLAKE3 chunking, watermarking, and C ABI rules"
---
# Shared `libcore` P2P & Wire Protocol Rules

- **Strict C ABI Boundary:** All public functions exposed in `libcore/include/libcore.h` must remain `extern "C"` with flat POD types so Windows Desktop and Android (JNI/`dart:ffi`) link cleanly without C++ ABI mismatch.
- **Wire Framing:** Enforce the exact 10-byte little-endian `PacketHeader` (`static_assert(sizeof(PacketHeader) == 10)`). Do not change field order or alignment without updating both `server/` and `libcore/`.
- **Transport:** Use `libdatachannel` (v0.25.0) SCTP DataChannels. Never pull in full Google `libWebRTC`.
- **Resumable BLAKE3:** Chunk all transfers into 64 KiB blocks. Verify every incoming block against the signed session BLAKE3 subtree hash before writing to `.part` storage and updating the completion bitfield.
- **Watermark vs. Relay Isolation:**
  - **Seller Direct Pull:** Run local `audiowmark` pass to embed the 128-bit `ReceiptID` before chunking.
  - **Opt-In Relay Mode (PC Only):** Never seed watermarked audio. Seed only the encrypted canonical blob (`FLAG_IS_RELAY_CANONICAL`); the Buyer requests the decryption key via `RELAY_KEY_REQ` and watermarks locally on unpack.
