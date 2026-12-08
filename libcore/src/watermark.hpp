#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace p2p::core {

inline constexpr std::size_t kCanonicalKeyBytes = 32U;
using CanonicalKey = std::array<std::uint8_t, kCanonicalKeyBytes>;

void ensure_sodium_initialized();

[[nodiscard]] std::string bytes_to_hex(std::span<const std::uint8_t> bytes);
[[nodiscard]] std::optional<std::vector<std::uint8_t>> hex_to_bytes(std::string_view hex);

[[nodiscard]] bool parse_uuid_128(std::string_view uuid_str, std::array<std::uint8_t, 16>& out_bytes) noexcept;
[[nodiscard]] std::string format_uuid_128(std::span<const std::uint8_t, 16> bytes);

// Deterministic C++20 spread-spectrum / patchwork DSP watermarker for 16-bit PCM WAV.
[[nodiscard]] bool extract_pcm16_watermark(
    const std::int16_t* samples,
    std::size_t frame_count,
    std::uint16_t channels,
    std::string& out_receipt_id_uuid,
    std::string& out_error);

[[nodiscard]] bool embed_wav_watermark(
    const std::filesystem::path& input_wav_path,
    const std::filesystem::path& output_wav_path,
    std::string_view receipt_id_uuid,
    std::string& out_error);

[[nodiscard]] bool extract_wav_watermark(
    const std::filesystem::path& wav_path,
    std::string& out_receipt_id_uuid,
    std::string& out_error);

// Multi-format authenticated media watermark / provenance fingerprint (audio & video):
// Supports .mp4, .mkv, .webm, .mov, .avi, .m4v, .mp3, .flac, .wav, .aac, .ogg, .m4a, .opus, .aiff, .aif.
[[nodiscard]] bool is_supported_watermark_media_extension(const std::filesystem::path& path);

[[nodiscard]] bool embed_media_watermark(
    const std::filesystem::path& input_path,
    const std::filesystem::path& output_path,
    std::string_view receipt_id_uuid,
    std::string& out_error);

[[nodiscard]] bool extract_media_watermark(
    const std::filesystem::path& media_path,
    std::string& out_receipt_id_uuid,
    std::string& out_error);

[[nodiscard]] std::string format_watermark_metadata_tag(std::string_view receipt_id_uuid);

[[nodiscard]] bool verify_watermark_metadata_tag(
    std::string_view tag_value,
    std::string& out_receipt_id_uuid);

// Opt-In Relay Mode canonical blob encryption / decryption (XChaCha20-Poly1305 secretstream).
[[nodiscard]] CanonicalKey generate_canonical_key();

[[nodiscard]] bool encrypt_canonical_blob(
    const std::filesystem::path& input_plain_path,
    const std::filesystem::path& output_enc_path,
    std::string_view pack_id,
    const CanonicalKey& key,
    std::string& out_error);

[[nodiscard]] bool decrypt_canonical_blob(
    const std::filesystem::path& input_enc_path,
    const std::filesystem::path& output_plain_path,
    std::string_view pack_id,
    const CanonicalKey& key,
    std::string& out_error);

} // namespace p2p::core
