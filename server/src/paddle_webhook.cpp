#include "server/crypto.hpp"

#include <sodium.h>

#include <array>
#include <cctype>
#include <charconv>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

namespace control_plane {

namespace {

constexpr char kHexDigits[] = "0123456789abcdef";

int hex_nibble(char c) noexcept {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return 10 + (c - 'a');
    }
    if (c >= 'A' && c <= 'F') {
        return 10 + (c - 'A');
    }
    return -1;
}

std::array<std::uint8_t, 32> compute_hmac_sha256(
    std::string_view secret,
    std::string_view timestamp,
    std::string_view raw_body) noexcept {
    crypto_auth_hmacsha256_state state{};
    crypto_auth_hmacsha256_init(
        &state,
        reinterpret_cast<const unsigned char*>(secret.data()),
        secret.size());
    crypto_auth_hmacsha256_update(
        &state,
        reinterpret_cast<const unsigned char*>(timestamp.data()),
        static_cast<unsigned long long>(timestamp.size()));
    const unsigned char colon = ':';
    crypto_auth_hmacsha256_update(&state, &colon, 1ULL);
    crypto_auth_hmacsha256_update(
        &state,
        reinterpret_cast<const unsigned char*>(raw_body.data()),
        static_cast<unsigned long long>(raw_body.size()));

    std::array<std::uint8_t, 32> mac{};
    crypto_auth_hmacsha256_final(&state, mac.data());
    return mac;
}

std::array<std::uint8_t, 64> compute_hmac_sha512(
    std::string_view secret,
    std::string_view raw_body) noexcept {
    crypto_auth_hmacsha512_state state{};
    crypto_auth_hmacsha512_init(
        &state,
        reinterpret_cast<const unsigned char*>(secret.data()),
        secret.size());
    if (!raw_body.empty()) {
        crypto_auth_hmacsha512_update(
            &state,
            reinterpret_cast<const unsigned char*>(raw_body.data()),
            static_cast<unsigned long long>(raw_body.size()));
    }

    std::array<std::uint8_t, 64> mac{};
    crypto_auth_hmacsha512_final(&state, mac.data());
    return mac;
}

} // namespace

void ensure_sodium_init() {
    static const bool initialized = []() {
        if (sodium_init() < 0) {
            throw std::runtime_error("libsodium initialization failed");
        }
        return true;
    }();
    (void)initialized;
}

Ed25519Keypair generate_ed25519_keypair() {
    ensure_sodium_init();
    Ed25519Keypair kp{};
    if (crypto_sign_ed25519_keypair(kp.public_key.data(), kp.secret_key.data()) != 0) {
        throw std::runtime_error("crypto_sign_ed25519_keypair failed");
    }
    return kp;
}

std::string generate_uuid_v4() {
    ensure_sodium_init();
    std::array<std::uint8_t, 16> raw{};
    randombytes_buf(raw.data(), raw.size());

    // Set RFC 4122 version 4 and variant 10xx bits.
    raw[6] = static_cast<std::uint8_t>((raw[6] & 0x0FU) | 0x40U);
    raw[8] = static_cast<std::uint8_t>((raw[8] & 0x3FU) | 0x80U);

    std::string uuid;
    uuid.reserve(36);
    for (std::size_t i = 0; i < raw.size(); ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) {
            uuid.push_back('-');
        }
        uuid.push_back(kHexDigits[(raw[i] >> 4U) & 0x0FU]);
        uuid.push_back(kHexDigits[raw[i] & 0x0FU]);
    }
    return uuid;
}

bool is_valid_uuid(std::string_view value) noexcept {
    if (value.size() != 36) {
        return false;
    }
    for (std::size_t i = 0; i < 36; ++i) {
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (value[i] != '-') {
                return false;
            }
        } else if (hex_nibble(value[i]) < 0) {
            return false;
        }
    }
    return true;
}

std::string bytes_to_hex(std::span<const std::uint8_t> bytes) {
    std::string out;
    out.reserve(bytes.size() * 2);
    for (const std::uint8_t b : bytes) {
        out.push_back(kHexDigits[(b >> 4U) & 0x0FU]);
        out.push_back(kHexDigits[b & 0x0FU]);
    }
    return out;
}

std::optional<std::vector<std::uint8_t>> hex_to_bytes(std::string_view hex) {
    if ((hex.size() % 2) != 0) {
        return std::nullopt;
    }
    std::vector<std::uint8_t> out;
    out.reserve(hex.size() / 2);
    for (std::size_t i = 0; i < hex.size(); i += 2) {
        const int hi = hex_nibble(hex[i]);
        const int lo = hex_nibble(hex[i + 1]);
        if (hi < 0 || lo < 0) {
            return std::nullopt;
        }
        out.push_back(static_cast<std::uint8_t>((hi << 4) | lo));
    }
    return out;
}

std::string serialize_receipt_signing_message(const ReceiptPayload& payload) {
    std::string msg;
    msg.reserve(192);
    msg.append("KAARBIT_RECEIPT_V1|");
    msg.append(payload.receipt_id);
    msg.push_back('|');
    msg.append(payload.buyer_id);
    msg.push_back('|');
    msg.append(payload.seller_id);
    msg.push_back('|');
    msg.append(payload.pack_id);
    msg.push_back('|');
    msg.append(std::to_string(payload.amount_cents));
    msg.push_back('|');
    msg.append(std::to_string(payload.issued_at_unix));
    return msg;
}

std::array<std::uint8_t, 64> sign_receipt_payload(
    const ReceiptPayload& payload,
    std::span<const std::uint8_t, 64> secret_key) {
    ensure_sodium_init();
    const std::string message = serialize_receipt_signing_message(payload);

    std::array<std::uint8_t, 64> signature{};
    unsigned long long sig_len = 0;
    if (crypto_sign_ed25519_detached(
            signature.data(),
            &sig_len,
            reinterpret_cast<const unsigned char*>(message.data()),
            static_cast<unsigned long long>(message.size()),
            secret_key.data()) != 0 ||
        sig_len != signature.size()) {
        throw std::runtime_error("crypto_sign_ed25519_detached failed");
    }
    return signature;
}

bool verify_receipt_payload(
    const ReceiptPayload& payload,
    std::span<const std::uint8_t, 64> signature,
    std::span<const std::uint8_t, 32> public_key) noexcept {
    try {
        ensure_sodium_init();
        const std::string message = serialize_receipt_signing_message(payload);
        return crypto_sign_ed25519_verify_detached(
                   signature.data(),
                   reinterpret_cast<const unsigned char*>(message.data()),
                   static_cast<unsigned long long>(message.size()),
                   public_key.data()) == 0;
    } catch (...) {
        return false;
    }
}

bool verify_signed_receipt_token(
    const SignedReceiptToken& token,
    std::span<const std::uint8_t, 32> expected_public_key) noexcept {
    const auto sig_bytes = hex_to_bytes(token.signature_hex);
    if (!sig_bytes || sig_bytes->size() != 64) {
        return false;
    }

    if (!token.public_key_hex.empty()) {
        const auto pk_bytes = hex_to_bytes(token.public_key_hex);
        if (!pk_bytes || pk_bytes->size() != 32) {
            return false;
        }
        if (sodium_memcmp(pk_bytes->data(), expected_public_key.data(), 32) != 0) {
            return false;
        }
    }

    std::array<std::uint8_t, 64> sig_arr{};
    std::memcpy(sig_arr.data(), sig_bytes->data(), 64);

    const ReceiptPayload payload{
        .receipt_id = token.receipt_id,
        .buyer_id = token.buyer_id,
        .seller_id = token.seller_id,
        .pack_id = token.pack_id,
        .amount_cents = token.amount_cents,
        .issued_at_unix = token.issued_at_unix,
    };
    return verify_receipt_payload(payload, sig_arr, expected_public_key);
}

std::string compute_paddle_signature_header(
    std::string_view webhook_secret,
    std::string_view timestamp,
    std::string_view raw_body) {
    ensure_sodium_init();
    const auto mac = compute_hmac_sha256(webhook_secret, timestamp, raw_body);
    std::string header;
    header.reserve(8 + timestamp.size() + 64);
    header.append("ts=");
    header.append(timestamp);
    header.append(";h1=");
    header.append(bytes_to_hex(mac));
    return header;
}

bool verify_paddle_signature(
    std::string_view signature_header,
    std::string_view webhook_secret,
    std::string_view raw_body) noexcept {
    if (signature_header.empty() || webhook_secret.empty()) {
        return false;
    }

    std::string_view ts;
    std::vector<std::string_view> h1_candidates;

    std::size_t pos = 0;
    while (pos < signature_header.size()) {
        std::size_t semi = signature_header.find(';', pos);
        if (semi == std::string_view::npos) {
            semi = signature_header.size();
        }
        std::string_view part = signature_header.substr(pos, semi - pos);
        while (!part.empty() && part.front() == ' ') {
            part.remove_prefix(1);
        }
        while (!part.empty() && part.back() == ' ') {
            part.remove_suffix(1);
        }

        const std::size_t eq = part.find('=');
        if (eq != std::string_view::npos) {
            const std::string_view key = part.substr(0, eq);
            const std::string_view val = part.substr(eq + 1);
            if (key == "ts") {
                ts = val;
            } else if (key == "h1") {
                h1_candidates.push_back(val);
            }
        }
        pos = (semi < signature_header.size()) ? semi + 1 : signature_header.size();
    }

    if (ts.empty() || h1_candidates.empty()) {
        return false;
    }

    try {
        ensure_sodium_init();
    } catch (...) {
        return false;
    }

    const auto expected_mac = compute_hmac_sha256(webhook_secret, ts, raw_body);
    for (const std::string_view candidate_hex : h1_candidates) {
        const auto decoded = hex_to_bytes(candidate_hex);
        if (!decoded || decoded->size() != expected_mac.size()) {
            continue;
        }
        if (sodium_memcmp(decoded->data(), expected_mac.data(), expected_mac.size()) == 0) {
            return true;
        }
    }

    return false;
}

std::string compute_paystack_signature(
    std::string_view secret_key,
    std::string_view raw_body) {
    ensure_sodium_init();
    const auto mac = compute_hmac_sha512(secret_key, raw_body);
    return bytes_to_hex(mac);
}

bool verify_paystack_signature(
    std::string_view signature_header,
    std::string_view secret_key,
    std::string_view raw_body) noexcept {
    if (signature_header.empty() || secret_key.empty()) {
        return false;
    }

    std::string_view trimmed = signature_header;
    while (!trimmed.empty() && (trimmed.front() == ' ' || trimmed.front() == '\t')) {
        trimmed.remove_prefix(1);
    }
    while (!trimmed.empty() && (trimmed.back() == ' ' || trimmed.back() == '\t')) {
        trimmed.remove_suffix(1);
    }

    try {
        ensure_sodium_init();
    } catch (...) {
        return false;
    }

    const auto expected_mac = compute_hmac_sha512(secret_key, raw_body);
    const std::string expected_hex = bytes_to_hex(expected_mac);
    if (trimmed.size() != expected_hex.size()) {
        return false;
    }
    return sodium_memcmp(trimmed.data(), expected_hex.data(), expected_hex.size()) == 0;
}

} // namespace control_plane
