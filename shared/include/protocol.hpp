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
