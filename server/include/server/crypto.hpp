#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace control_plane {

struct Ed25519Keypair {
    std::array<std::uint8_t, 32> public_key{};
    std::array<std::uint8_t, 64> secret_key{};
};

struct ReceiptPayload {
    std::string receipt_id;
    std::string buyer_id;
    std::string seller_id;
    std::string pack_id;
    std::int64_t amount_cents{0};
    std::int64_t issued_at_unix{0};
};

struct SignedReceiptToken {
    std::string receipt_id;
    std::string buyer_id;
    std::string seller_id;
    std::string pack_id;
    std::int64_t amount_cents{0};
    std::int64_t issued_at_unix{0};
    std::string signature_hex;
    std::string public_key_hex;
};

void ensure_sodium_init();
Ed25519Keypair generate_ed25519_keypair();
std::string generate_uuid_v4();
bool is_valid_uuid(std::string_view value) noexcept;

std::string bytes_to_hex(std::span<const std::uint8_t> bytes);
std::optional<std::vector<std::uint8_t>> hex_to_bytes(std::string_view hex);

std::string serialize_receipt_signing_message(const ReceiptPayload& payload);

std::array<std::uint8_t, 64> sign_receipt_payload(
    const ReceiptPayload& payload,
    std::span<const std::uint8_t, 64> secret_key);

bool verify_receipt_payload(
    const ReceiptPayload& payload,
    std::span<const std::uint8_t, 64> signature,
    std::span<const std::uint8_t, 32> public_key) noexcept;

bool verify_signed_receipt_token(
    const SignedReceiptToken& token,
    std::span<const std::uint8_t, 32> expected_public_key) noexcept;

// Paddle Billing webhook HMAC-SHA256 verification ("ts=<unix>;h1=<hex>")
std::string compute_paddle_signature_header(
    std::string_view webhook_secret,
    std::string_view timestamp,
    std::string_view raw_body);

bool verify_paddle_signature(
    std::string_view signature_header,
    std::string_view webhook_secret,
    std::string_view raw_body) noexcept;

// Paystack webhook HMAC-SHA512 verification (lowercase hex over raw body)
std::string compute_paystack_signature(
    std::string_view secret_key,
    std::string_view raw_body);

bool verify_paystack_signature(
    std::string_view signature_header,
    std::string_view secret_key,
    std::string_view raw_body) noexcept;

} // namespace control_plane
