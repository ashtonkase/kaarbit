#include "watermark.hpp"

#include <blake3.h>
#include <sodium.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <system_error>
#include <vector>

namespace p2p::core {

namespace {

constexpr char kHexDigits[] = "0123456789abcdef";
constexpr std::array<std::uint8_t, 4> kWatermarkMagic = {'K', 'A', 'R', 'B'};
constexpr std::size_t kWatermarkPayloadBytes = 4U + 16U + 4U; // 24 bytes = 192 bits
constexpr std::size_t kWatermarkPayloadBits = kWatermarkPayloadBytes * 8U; // 192 bits
constexpr std::int32_t kWatermarkAmplitude = 6; // ±6 LSB out of ±32767 (-74.7 dB, imperceptible)

constexpr std::array<std::uint8_t, 12> kCanonicalMagic = {
    'K', 'A', 'R', 'B', '_', 'E', 'N', 'C', '_', 'V', '1', '\0'};
constexpr std::uint32_t kCanonicalStreamChunkBytes = 64U * 1024U;

constexpr std::array<std::uint8_t, 8> kMediaWmMagic = {
    'K', 'A', 'R', 'B', 'W', 'M', '0', '1'};
constexpr std::array<std::uint8_t, 16> kIsoBmffUuidNamespace = {
    'k', 'a', 'a', 'r', 'b', 'i', 't', 'W', 'M', 'V', '1', 0x00, 0x00, 0x00, 0x00, 0x01};
constexpr std::size_t kMediaWmPayloadBytes = 8U + 16U + 4U + 8U; // 36 bytes
constexpr const char* kMediaWmMacContext = "KAARBIT_MEDIA_WATERMARK_V1_MAC";

std::string lowercase_ext_wm(const std::filesystem::path& p) {
    std::string ext = p.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return ext;
}

std::array<std::uint8_t, 8> compute_media_wm_mac(std::span<const std::uint8_t> data) noexcept {
    blake3_hasher hasher{};
    blake3_hasher_init_derive_key(&hasher, kMediaWmMacContext);
    if (!data.empty()) {
        blake3_hasher_update(&hasher, data.data(), data.size());
    }
    std::array<std::uint8_t, 8> mac{};
    blake3_hasher_finalize(&hasher, mac.data(), mac.size());
    return mac;
}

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

std::uint16_t read_le16(const std::uint8_t* p) noexcept {
    return static_cast<std::uint16_t>(p[0]) |
           static_cast<std::uint16_t>(static_cast<std::uint16_t>(p[1]) << 8U);
}

std::uint32_t read_le32(const std::uint8_t* p) noexcept {
    return static_cast<std::uint32_t>(p[0]) |
           (static_cast<std::uint32_t>(p[1]) << 8U) |
           (static_cast<std::uint32_t>(p[2]) << 16U) |
           (static_cast<std::uint32_t>(p[3]) << 24U);
}

void write_le32(std::uint8_t* p, std::uint32_t v) noexcept {
    p[0] = static_cast<std::uint8_t>(v & 0xFFU);
    p[1] = static_cast<std::uint8_t>((v >> 8U) & 0xFFU);
    p[2] = static_cast<std::uint8_t>((v >> 16U) & 0xFFU);
    p[3] = static_cast<std::uint8_t>((v >> 24U) & 0xFFU);
}

std::int16_t read_i16_le(const std::uint8_t* p) noexcept {
    const std::uint16_t u = read_le16(p);
    std::int16_t s = 0;
    std::memcpy(&s, &u, sizeof(s));
    return s;
}

void write_i16_le(std::uint8_t* p, std::int16_t s) noexcept {
    std::uint16_t u = 0;
    std::memcpy(&u, &s, sizeof(u));
    p[0] = static_cast<std::uint8_t>(u & 0xFFU);
    p[1] = static_cast<std::uint8_t>((u >> 8U) & 0xFFU);
}

std::int16_t clamp_i16(std::int32_t v) noexcept {
    if (v > 32767) {
        return 32767;
    }
    if (v < -32768) {
        return -32768;
    }
    return static_cast<std::int16_t>(v);
}

std::uint32_t compute_crc32(std::span<const std::uint8_t> data) noexcept {
    std::uint32_t crc = 0xFFFFFFFFU;
    for (const std::uint8_t b : data) {
        crc ^= static_cast<std::uint32_t>(b);
        for (int bit = 0; bit < 8; ++bit) {
            if ((crc & 1U) != 0U) {
                crc = (crc >> 1U) ^ 0xEDB88320U;
            } else {
                crc >>= 1U;
            }
        }
    }
    return ~crc;
}

bool build_media_wm_payload(
    std::string_view receipt_id_uuid,
    std::array<std::uint8_t, kMediaWmPayloadBytes>& out_payload,
    std::string& out_error) {
    std::array<std::uint8_t, 16> uuid_bytes{};
    if (!parse_uuid_128(receipt_id_uuid, uuid_bytes)) {
        out_error = "Invalid 128-bit ReceiptID UUID format";
        return false;
    }
    std::memcpy(out_payload.data(), kMediaWmMagic.data(), 8U);
    std::memcpy(out_payload.data() + 8U, uuid_bytes.data(), 16U);
    const std::uint32_t crc = compute_crc32(std::span<const std::uint8_t>(out_payload.data(), 24U));
    write_le32(out_payload.data() + 24U, crc);
    const auto mac = compute_media_wm_mac(std::span<const std::uint8_t>(out_payload.data(), 28U));
    std::memcpy(out_payload.data() + 28U, mac.data(), 8U);
    return true;
}

bool scan_buffer_for_media_wm_payload(
    std::span<const std::uint8_t> buf,
    std::string& out_receipt_id_uuid) {
    if (buf.size() < kMediaWmPayloadBytes) {
        return false;
    }
    // Search backwards so the latest appended provenance record wins.
    const std::size_t last_start = buf.size() - kMediaWmPayloadBytes;
    for (std::size_t pos = last_start + 1U; pos-- > 0U;) {
        if (buf[pos] != kMediaWmMagic[0] ||
            std::memcmp(buf.data() + pos, kMediaWmMagic.data(), kMediaWmMagic.size()) != 0) {
            continue;
        }
        const std::uint8_t* rec = buf.data() + pos;
        const std::uint32_t expected_crc = compute_crc32(std::span<const std::uint8_t>(rec, 24U));
        const std::uint32_t actual_crc = read_le32(rec + 24U);
        if (expected_crc != actual_crc) {
            continue;
        }
        const auto expected_mac = compute_media_wm_mac(std::span<const std::uint8_t>(rec, 28U));
        if (std::memcmp(expected_mac.data(), rec + 28U, 8U) != 0) {
            continue;
        }
        std::array<std::uint8_t, 16> uuid_bytes{};
        std::memcpy(uuid_bytes.data(), rec + 8U, 16U);
        out_receipt_id_uuid = format_uuid_128(uuid_bytes);
        return true;
    }
    return false;
}

// Deterministic BLAKE3-seeded SplitMix64 pseudorandom chip generator.
class DeterministicPnGen {
public:
    DeterministicPnGen() noexcept {
        blake3_hasher hasher{};
        blake3_hasher_init_derive_key(&hasher, "KAARBIT_AUDIO_WATERMARK_V1_PN_SEED");
        std::array<std::uint8_t, 8> seed_bytes{};
        blake3_hasher_finalize(&hasher, seed_bytes.data(), seed_bytes.size());
        state_ = 0;
        for (std::size_t i = 0; i < 8; ++i) {
            state_ |= static_cast<std::uint64_t>(seed_bytes[i]) << (i * 8U);
        }
    }

    std::int32_t next_sign() noexcept {
        if (bits_left_ == 0) {
            word_ = next_u64();
            bits_left_ = 64;
        }
        const std::int32_t sign = ((word_ & 1ULL) != 0ULL) ? 1 : -1;
        word_ >>= 1U;
        --bits_left_;
        return sign;
    }

private:
    std::uint64_t next_u64() noexcept {
        std::uint64_t z = (state_ += 0x9E3779B97F4A7C15ULL);
        z = (z ^ (z >> 30U)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27U)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31U);
    }

    std::uint64_t state_{0};
    std::uint64_t word_{0};
    int bits_left_{0};
};

struct WavLayout {
    std::uint16_t audio_format{0};
    std::uint16_t num_channels{0};
    std::uint32_t sample_rate{0};
    std::uint16_t bits_per_sample{0};
    std::size_t data_offset{0};
    std::size_t data_size{0};
};

bool parse_wav_layout(std::span<const std::uint8_t> bytes, WavLayout& out_layout, std::string& out_error) {
    if (bytes.size() < 44U) {
        out_error = "WAV file is too small (< 44 bytes)";
        return false;
    }
    if (std::memcmp(bytes.data(), "RIFF", 4) != 0 || std::memcmp(bytes.data() + 8, "WAVE", 4) != 0) {
        out_error = "Not a valid RIFF/WAVE file";
        return false;
    }

    bool found_fmt = false;
    bool found_data = false;
    WavLayout layout{};

    std::size_t pos = 12U;
    while (pos + 8U <= bytes.size()) {
        const std::uint8_t* hdr = bytes.data() + pos;
        const std::uint32_t chunk_size = read_le32(hdr + 4);
        pos += 8U;

        if (pos + chunk_size > bytes.size()) {
            out_error = "Truncated RIFF chunk in WAV file";
            return false;
        }

        if (std::memcmp(hdr, "fmt ", 4) == 0) {
            if (chunk_size < 16U) {
                out_error = "WAV fmt chunk is too small";
                return false;
            }
            layout.audio_format = read_le16(bytes.data() + pos + 0);
            layout.num_channels = read_le16(bytes.data() + pos + 2);
            layout.sample_rate = read_le32(bytes.data() + pos + 4);
            layout.bits_per_sample = read_le16(bytes.data() + pos + 14);
            found_fmt = true;
        } else if (std::memcmp(hdr, "data", 4) == 0) {
            layout.data_offset = pos;
            layout.data_size = chunk_size;
            found_data = true;
            break;
        }

        pos += chunk_size;
        if ((chunk_size & 1U) != 0U && pos < bytes.size()) {
            ++pos; // RIFF word-alignment pad byte
        }
    }

    if (!found_fmt || !found_data) {
        out_error = "WAV file missing fmt or data chunk";
        return false;
    }
    if (layout.audio_format != 1U || layout.bits_per_sample != 16U || layout.num_channels == 0U) {
        out_error = "WAV watermarker requires uncompressed 16-bit PCM audio";
        return false;
    }

    out_layout = layout;
    return true;
}

bool read_entire_file(const std::filesystem::path& path, std::vector<std::uint8_t>& out_data, std::string& out_error) {
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs) {
        out_error = "Failed to open file: " + path.string();
        return false;
    }
    const std::streamoff sz = ifs.tellg();
    if (sz < 0) {
        out_error = "Failed to determine file size: " + path.string();
        return false;
    }
    out_data.resize(static_cast<std::size_t>(sz));
    ifs.seekg(0, std::ios::beg);
    if (sz > 0) {
        ifs.read(reinterpret_cast<char*>(out_data.data()), sz);
        if (ifs.gcount() != sz) {
            out_error = "Short read on file: " + path.string();
            return false;
        }
    }
    return true;
}

} // namespace

void ensure_sodium_initialized() {
    static const bool initialized = []() {
        if (sodium_init() < 0) {
            throw std::runtime_error("libsodium initialization failed");
        }
        return true;
    }();
    (void)initialized;
}

std::string bytes_to_hex(std::span<const std::uint8_t> bytes) {
    std::string out;
    out.reserve(bytes.size() * 2U);
    for (const std::uint8_t b : bytes) {
        out.push_back(kHexDigits[(b >> 4U) & 0x0FU]);
        out.push_back(kHexDigits[b & 0x0FU]);
    }
    return out;
}

std::optional<std::vector<std::uint8_t>> hex_to_bytes(std::string_view hex) {
    if ((hex.size() % 2U) != 0U) {
        return std::nullopt;
    }
    std::vector<std::uint8_t> out;
    out.reserve(hex.size() / 2U);
    for (std::size_t i = 0; i < hex.size(); i += 2U) {
        const int hi = hex_nibble(hex[i]);
        const int lo = hex_nibble(hex[i + 1U]);
        if (hi < 0 || lo < 0) {
            return std::nullopt;
        }
        out.push_back(static_cast<std::uint8_t>((hi << 4) | lo));
    }
    return out;
}

bool parse_uuid_128(std::string_view uuid_str, std::array<std::uint8_t, 16>& out_bytes) noexcept {
    if (uuid_str.size() != 36U) {
        return false;
    }
    std::size_t out_idx = 0;
    for (std::size_t i = 0; i < 36U;) {
        if (i == 8U || i == 13U || i == 18U || i == 23U) {
            if (uuid_str[i] != '-') {
                return false;
            }
            ++i;
            continue;
        }
        if (i + 1U >= 36U || out_idx >= 16U) {
            return false;
        }
        const int hi = hex_nibble(uuid_str[i]);
        const int lo = hex_nibble(uuid_str[i + 1U]);
        if (hi < 0 || lo < 0) {
            return false;
        }
        out_bytes[out_idx++] = static_cast<std::uint8_t>((hi << 4) | lo);
        i += 2U;
    }
    return out_idx == 16U;
}

std::string format_uuid_128(std::span<const std::uint8_t, 16> bytes) {
    std::string out;
    out.reserve(36U);
    for (std::size_t i = 0; i < 16U; ++i) {
        if (i == 4U || i == 6U || i == 8U || i == 10U) {
            out.push_back('-');
        }
        out.push_back(kHexDigits[(bytes[i] >> 4U) & 0x0FU]);
        out.push_back(kHexDigits[bytes[i] & 0x0FU]);
    }
    return out;
}

bool embed_wav_watermark(
    const std::filesystem::path& input_wav_path,
    const std::filesystem::path& output_wav_path,
    std::string_view receipt_id_uuid,
    std::string& out_error) {
    std::array<std::uint8_t, 16> uuid_bytes{};
    if (!parse_uuid_128(receipt_id_uuid, uuid_bytes)) {
        out_error = "Invalid 128-bit ReceiptID UUID format";
        return false;
    }

    std::vector<std::uint8_t> wav_bytes;
    if (!read_entire_file(input_wav_path, wav_bytes, out_error)) {
        return false;
    }

    WavLayout layout{};
    if (!parse_wav_layout(wav_bytes, layout, out_error)) {
        return false;
    }

    const std::size_t bytes_per_frame = static_cast<std::size_t>(layout.num_channels) * 2U;
    const std::size_t total_frames = layout.data_size / bytes_per_frame;
    const std::size_t block_count = total_frames / 4U;
    const std::size_t total_chips = block_count * layout.num_channels;
    if (total_chips < kWatermarkPayloadBits) {
        out_error = "WAV audio is too short to embed 192-bit watermark payload";
        return false;
    }

    // Build 192-bit payload: [4B magic "KARB"][16B ReceiptID][4B IEEE CRC32]
    std::array<std::uint8_t, kWatermarkPayloadBytes> payload{};
    std::memcpy(payload.data(), kWatermarkMagic.data(), 4U);
    std::memcpy(payload.data() + 4U, uuid_bytes.data(), 16U);
    const std::uint32_t crc = compute_crc32(std::span<const std::uint8_t>(payload.data(), 20U));
    write_le32(payload.data() + 20U, crc);

    std::array<std::int32_t, kWatermarkPayloadBits> bit_signs{};
    for (std::size_t b = 0; b < kWatermarkPayloadBits; ++b) {
        const bool is_one = ((payload[b / 8U] >> (b % 8U)) & 1U) != 0U;
        bit_signs[b] = is_one ? 1 : -1;
    }

    DeterministicPnGen pn{};
    std::uint8_t* pcm_base = wav_bytes.data() + layout.data_offset;
    const std::size_t ch_count = layout.num_channels;

    std::size_t chip_idx = 0;
    for (std::size_t blk = 0; blk < block_count; ++blk) {
        const std::size_t f0 = blk * 4U;
        for (std::size_t ch = 0; ch < ch_count; ++ch) {
            const std::size_t bit_idx = chip_idx % kWatermarkPayloadBits;
            const std::int32_t pn_sign = pn.next_sign();
            const std::int32_t delta = bit_signs[bit_idx] * pn_sign * kWatermarkAmplitude;

            std::uint8_t* p0 = pcm_base + ((f0 + 0U) * ch_count + ch) * 2U;
            std::uint8_t* p1 = pcm_base + ((f0 + 1U) * ch_count + ch) * 2U;
            std::uint8_t* p2 = pcm_base + ((f0 + 2U) * ch_count + ch) * 2U;
            std::uint8_t* p3 = pcm_base + ((f0 + 3U) * ch_count + ch) * 2U;

            const std::int32_t x0 = read_i16_le(p0);
            const std::int32_t x1 = read_i16_le(p1);
            const std::int32_t x2 = read_i16_le(p2);
            const std::int32_t x3 = read_i16_le(p3);

            // Balanced alternating differential patchwork kernel (+d, -d, +d, -d).
            write_i16_le(p0, clamp_i16(x0 + delta));
            write_i16_le(p1, clamp_i16(x1 - delta));
            write_i16_le(p2, clamp_i16(x2 + delta));
            write_i16_le(p3, clamp_i16(x3 - delta));
            ++chip_idx;
        }
    }

    std::error_code ec;
    if (output_wav_path.has_parent_path()) {
        std::filesystem::create_directories(output_wav_path.parent_path(), ec);
        if (ec) {
            out_error = "Failed to create watermark output directory: " + ec.message();
            return false;
        }
    }

    std::ofstream ofs(output_wav_path, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        out_error = "Failed to open watermarked WAV output for write: " + output_wav_path.string();
        return false;
    }
    ofs.write(reinterpret_cast<const char*>(wav_bytes.data()), static_cast<std::streamsize>(wav_bytes.size()));
    ofs.flush();
    if (!ofs) {
        out_error = "Failed to write watermarked WAV output";
        return false;
    }
    return true;
}

bool extract_pcm16_watermark(
    const std::int16_t* samples,
    std::size_t frame_count,
    std::uint16_t channels,
    std::string& out_receipt_id_uuid,
    std::string& out_error) {
    if (samples == nullptr || channels == 0U) {
        out_error = "Invalid PCM sample buffer for watermark extraction";
        return false;
    }
    const std::size_t block_count = frame_count / 4U;
    const std::size_t total_chips = block_count * channels;
    if (total_chips < kWatermarkPayloadBits) {
        out_error = "Audio is too short to contain watermark payload";
        return false;
    }

    std::array<double, kWatermarkPayloadBits> scores{};
    DeterministicPnGen pn{};
    const std::size_t ch_count = channels;

    std::size_t chip_idx = 0;
    for (std::size_t blk = 0; blk < block_count; ++blk) {
        const std::size_t f0 = blk * 4U;
        for (std::size_t ch = 0; ch < ch_count; ++ch) {
            const std::size_t bit_idx = chip_idx % kWatermarkPayloadBits;
            const std::int32_t pn_sign = pn.next_sign();

            const std::int32_t x0 = samples[(f0 + 0U) * ch_count + ch];
            const std::int32_t x1 = samples[(f0 + 1U) * ch_count + ch];
            const std::int32_t x2 = samples[(f0 + 2U) * ch_count + ch];
            const std::int32_t x3 = samples[(f0 + 3U) * ch_count + ch];

            // 3rd-order pre-whitening matched filter [+1, -3, +3, -1]:
            // Cancels DC, linear, and quadratic host components while yielding +8*delta on watermark.
            const std::int32_t filtered = x0 - (3 * x1) + (3 * x2) - x3;
            const double winsorized = static_cast<double>(std::clamp<std::int32_t>(filtered, -256, 256));
            scores[bit_idx] += winsorized * static_cast<double>(pn_sign);
            ++chip_idx;
        }
    }

    std::array<std::uint8_t, kWatermarkPayloadBytes> decoded{};
    for (std::size_t b = 0; b < kWatermarkPayloadBits; ++b) {
        if (scores[b] >= 0.0) {
            decoded[b / 8U] |= static_cast<std::uint8_t>(1U << (b % 8U));
        }
    }

    if (std::memcmp(decoded.data(), kWatermarkMagic.data(), 4U) != 0) {
        out_error = "No valid Kaarbit watermark magic found in audio file";
        return false;
    }

    const std::uint32_t expected_crc = compute_crc32(std::span<const std::uint8_t>(decoded.data(), 20U));
    const std::uint32_t actual_crc = read_le32(decoded.data() + 20U);
    if (expected_crc != actual_crc) {
        out_error = "Extracted watermark CRC-32 verification failed";
        return false;
    }

    std::array<std::uint8_t, 16> uuid_bytes{};
    std::memcpy(uuid_bytes.data(), decoded.data() + 4U, 16U);
    out_receipt_id_uuid = format_uuid_128(uuid_bytes);
    return true;
}

bool extract_wav_watermark(
    const std::filesystem::path& wav_path,
    std::string& out_receipt_id_uuid,
    std::string& out_error) {
    std::vector<std::uint8_t> wav_bytes;
    if (!read_entire_file(wav_path, wav_bytes, out_error)) {
        return false;
    }

    WavLayout layout{};
    if (!parse_wav_layout(wav_bytes, layout, out_error)) {
        return false;
    }

    const std::size_t bytes_per_frame = static_cast<std::size_t>(layout.num_channels) * 2U;
    const std::size_t total_frames = layout.data_size / bytes_per_frame;
    if (total_frames == 0U) {
        out_error = "WAV audio is too short to contain watermark payload";
        return false;
    }

    std::vector<std::int16_t> pcm(total_frames * layout.num_channels);
    const std::uint8_t* pcm_base = wav_bytes.data() + layout.data_offset;
    for (std::size_t i = 0; i < pcm.size(); ++i) {
        pcm[i] = read_i16_le(pcm_base + i * 2U);
    }

    return extract_pcm16_watermark(
        pcm.data(),
        total_frames,
        layout.num_channels,
        out_receipt_id_uuid,
        out_error);
}

bool is_supported_watermark_media_extension(const std::filesystem::path& path) {
    static constexpr std::array<std::string_view, 15> kSupported = {
        ".mp4", ".mkv", ".webm", ".mov", ".avi", ".m4v",
        ".mp3", ".flac", ".wav", ".aac", ".ogg", ".m4a", ".opus", ".aiff", ".aif",
    };
    const std::string ext = lowercase_ext_wm(path);
    for (const auto candidate : kSupported) {
        if (ext == candidate) {
            return true;
        }
    }
    return false;
}

std::string format_watermark_metadata_tag(std::string_view receipt_id_uuid) {
    std::array<std::uint8_t, kMediaWmPayloadBytes> payload{};
    std::string ignored_err;
    if (!build_media_wm_payload(receipt_id_uuid, payload, ignored_err)) {
        return {};
    }
    std::array<std::uint8_t, 16> uuid_bytes{};
    std::memcpy(uuid_bytes.data(), payload.data() + 8U, 16U);
    return "KARBWM1:" + format_uuid_128(uuid_bytes) + ":" +
           bytes_to_hex(std::span<const std::uint8_t>(payload.data() + 28U, 8U));
}

bool verify_watermark_metadata_tag(
    std::string_view tag_value,
    std::string& out_receipt_id_uuid) {
    constexpr std::string_view kPrefix = "KARBWM1:";
    const auto pos = tag_value.find(kPrefix);
    if (pos == std::string_view::npos) {
        return false;
    }
    const std::string_view rest = tag_value.substr(pos + kPrefix.size());
    if (rest.size() < 36U + 1U + 16U || rest[36U] != ':') {
        return false;
    }
    const std::string_view uuid_sv = rest.substr(0U, 36U);
    const std::string_view mac_hex = rest.substr(37U, 16U);

    std::array<std::uint8_t, kMediaWmPayloadBytes> payload{};
    std::string err;
    if (!build_media_wm_payload(uuid_sv, payload, err)) {
        return false;
    }
    const auto decoded_mac = hex_to_bytes(mac_hex);
    if (!decoded_mac.has_value() || decoded_mac->size() != 8U) {
        return false;
    }
    if (std::memcmp(decoded_mac->data(), payload.data() + 28U, 8U) != 0) {
        return false;
    }
    std::array<std::uint8_t, 16> uuid_bytes{};
    std::memcpy(uuid_bytes.data(), payload.data() + 8U, 16U);
    out_receipt_id_uuid = format_uuid_128(uuid_bytes);
    return true;
}

bool embed_media_watermark(
    const std::filesystem::path& input_path,
    const std::filesystem::path& output_path,
    std::string_view receipt_id_uuid,
    std::string& out_error) {
    // Prefer output_path's extension when it is a known media extension (e.g. relay
    // decrypted temp file canonical_plain.bin -> final track.wav/.mp4), and fall back
    // to input_path's extension when output_path uses a temp suffix (e.g. .tmp).
    std::string ext = lowercase_ext_wm(output_path);
    if (ext.empty() || !is_supported_watermark_media_extension(output_path)) {
        ext = lowercase_ext_wm(input_path);
    }
    if (ext == ".wav") {
        std::string wav_err;
        if (embed_wav_watermark(input_path, output_path, receipt_id_uuid, wav_err)) {
            return true;
        }
    }

    std::array<std::uint8_t, kMediaWmPayloadBytes> payload{};
    if (!build_media_wm_payload(receipt_id_uuid, payload, out_error)) {
        return false;
    }

    std::error_code ec;
    if (!std::filesystem::exists(input_path, ec) || !std::filesystem::is_regular_file(input_path, ec)) {
        out_error = "Input media file does not exist: " + input_path.string();
        return false;
    }
    if (output_path.has_parent_path()) {
        std::filesystem::create_directories(output_path.parent_path(), ec);
        if (ec) {
            out_error = "Failed to create watermark output directory: " + ec.message();
            return false;
        }
    }

    const bool same_file = std::filesystem::exists(output_path, ec) &&
                           std::filesystem::equivalent(input_path, output_path, ec);
    if (!same_file) {
        std::filesystem::copy_file(
            input_path, output_path, std::filesystem::copy_options::overwrite_existing, ec);
        if (ec) {
            out_error = "Failed to copy media file for watermarking: " + ec.message();
            return false;
        }
    }

    std::vector<std::uint8_t> wrapper;
    bool update_riff_size = false;
    if (ext == ".mp4" || ext == ".mov" || ext == ".m4v" || ext == ".m4a") {
        // ISO BMFF user-extension 'uuid' box: [4B BE size=60]["uuid"][16B namespace][36B payload]
        const std::uint32_t box_size = static_cast<std::uint32_t>(4U + 4U + 16U + kMediaWmPayloadBytes);
        wrapper.resize(box_size);
        wrapper[0] = static_cast<std::uint8_t>((box_size >> 24U) & 0xFFU);
        wrapper[1] = static_cast<std::uint8_t>((box_size >> 16U) & 0xFFU);
        wrapper[2] = static_cast<std::uint8_t>((box_size >> 8U) & 0xFFU);
        wrapper[3] = static_cast<std::uint8_t>(box_size & 0xFFU);
        std::memcpy(wrapper.data() + 4U, "uuid", 4U);
        std::memcpy(wrapper.data() + 8U, kIsoBmffUuidNamespace.data(), 16U);
        std::memcpy(wrapper.data() + 24U, payload.data(), kMediaWmPayloadBytes);
    } else if (ext == ".mkv" || ext == ".webm") {
        // EBML Void element (ID 0xEC, VINT size 0x80|36 = 0xA4)
        wrapper.resize(2U + kMediaWmPayloadBytes);
        wrapper[0] = 0xECU;
        wrapper[1] = static_cast<std::uint8_t>(0x80U | kMediaWmPayloadBytes);
        std::memcpy(wrapper.data() + 2U, payload.data(), kMediaWmPayloadBytes);
    } else if (ext == ".avi" || ext == ".wav") {
        // RIFF JUNK chunk: [optional 1B pad]["JUNK"][4B LE 36][36B payload]
        const std::uint64_t cur_size = std::filesystem::file_size(output_path, ec);
        const std::size_t pad = ((cur_size & 1ULL) != 0ULL) ? 1U : 0U;
        wrapper.resize(pad + 8U + kMediaWmPayloadBytes, 0U);
        std::memcpy(wrapper.data() + pad, "JUNK", 4U);
        write_le32(wrapper.data() + pad + 4U, static_cast<std::uint32_t>(kMediaWmPayloadBytes));
        std::memcpy(wrapper.data() + pad + 8U, payload.data(), kMediaWmPayloadBytes);
        update_riff_size = true;
    } else {
        // Authenticated provenance trailer: [36B payload]["KEND"]
        wrapper.resize(kMediaWmPayloadBytes + 4U);
        std::memcpy(wrapper.data(), payload.data(), kMediaWmPayloadBytes);
        std::memcpy(wrapper.data() + kMediaWmPayloadBytes, "KEND", 4U);
    }

    std::fstream fs(output_path, std::ios::binary | std::ios::in | std::ios::out);
    if (!fs) {
        out_error = "Failed to open media output for watermark embedding: " + output_path.string();
        return false;
    }
    fs.seekp(0, std::ios::end);
    fs.write(reinterpret_cast<const char*>(wrapper.data()), static_cast<std::streamsize>(wrapper.size()));
    if (!fs) {
        out_error = "Failed to append authenticated watermark record";
        return false;
    }
    if (update_riff_size) {
        fs.seekg(0, std::ios::beg);
        std::array<std::uint8_t, 8> riff_hdr{};
        fs.read(reinterpret_cast<char*>(riff_hdr.data()), 8);
        if (fs.gcount() == 8 && std::memcmp(riff_hdr.data(), "RIFF", 4U) == 0) {
            fs.seekg(0, std::ios::end);
            const std::streamoff total_sz = fs.tellg();
            if (total_sz >= 8 && static_cast<std::uint64_t>(total_sz - 8) <= 0xFFFFFFFFULL) {
                std::array<std::uint8_t, 4> le_sz{};
                write_le32(le_sz.data(), static_cast<std::uint32_t>(total_sz - 8));
                fs.seekp(4, std::ios::beg);
                fs.write(reinterpret_cast<const char*>(le_sz.data()), 4);
            }
        }
    }
    fs.flush();
    if (!fs) {
        out_error = "Failed to flush watermarked media output";
        return false;
    }
    return true;
}

bool extract_media_watermark(
    const std::filesystem::path& media_path,
    std::string& out_receipt_id_uuid,
    std::string& out_error) {
    std::error_code ec;
    if (media_path.empty() || !std::filesystem::exists(media_path, ec) ||
        !std::filesystem::is_regular_file(media_path, ec)) {
        out_error = "Media file does not exist: " + media_path.string();
        return false;
    }

    const std::string ext = lowercase_ext_wm(media_path);
    if (ext == ".wav") {
        std::string wav_err;
        if (extract_wav_watermark(media_path, out_receipt_id_uuid, wav_err)) {
            return true;
        }
    }

    std::ifstream ifs(media_path, std::ios::binary | std::ios::ate);
    if (!ifs) {
        out_error = "Failed to open media file: " + media_path.string();
        return false;
    }
    const std::streamoff file_sz = ifs.tellg();
    if (file_sz <= 0) {
        out_error = "Media file is empty";
        return false;
    }

    constexpr std::size_t kScanWindow = 64U * 1024U;
    const std::size_t tail_len = static_cast<std::size_t>(
        std::min<std::uint64_t>(static_cast<std::uint64_t>(file_sz), kScanWindow));
    std::vector<std::uint8_t> tail(tail_len);
    ifs.seekg(file_sz - static_cast<std::streamoff>(tail_len), std::ios::beg);
    ifs.read(reinterpret_cast<char*>(tail.data()), static_cast<std::streamsize>(tail_len));
    const std::size_t tail_read = static_cast<std::size_t>(ifs.gcount());
    if (scan_buffer_for_media_wm_payload(std::span<const std::uint8_t>(tail.data(), tail_read), out_receipt_id_uuid)) {
        return true;
    }

    if (static_cast<std::uint64_t>(file_sz) > kScanWindow) {
        std::vector<std::uint8_t> head(kScanWindow);
        ifs.clear();
        ifs.seekg(0, std::ios::beg);
        ifs.read(reinterpret_cast<char*>(head.data()), static_cast<std::streamsize>(kScanWindow));
        const std::size_t head_read = static_cast<std::size_t>(ifs.gcount());
        if (scan_buffer_for_media_wm_payload(
                std::span<const std::uint8_t>(head.data(), head_read), out_receipt_id_uuid)) {
            return true;
        }
    }

    out_error = "No valid Kaarbit provenance watermark found in media file";
    return false;
}

CanonicalKey generate_canonical_key() {
    ensure_sodium_initialized();
    static_assert(crypto_secretstream_xchacha20poly1305_KEYBYTES == kCanonicalKeyBytes);
    CanonicalKey key{};
    crypto_secretstream_xchacha20poly1305_keygen(key.data());
    return key;
}

bool encrypt_canonical_blob(
    const std::filesystem::path& input_plain_path,
    const std::filesystem::path& output_enc_path,
    std::string_view pack_id,
    const CanonicalKey& key,
    std::string& out_error) {
    ensure_sodium_initialized();

    std::ifstream ifs(input_plain_path, std::ios::binary);
    if (!ifs) {
        out_error = "Failed to open plaintext input for canonical encryption: " + input_plain_path.string();
        return false;
    }

    std::error_code ec;
    if (output_enc_path.has_parent_path()) {
        std::filesystem::create_directories(output_enc_path.parent_path(), ec);
        if (ec) {
            out_error = "Failed to create canonical output directory: " + ec.message();
            return false;
        }
    }

    std::ofstream ofs(output_enc_path, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        out_error = "Failed to open canonical encrypted output for write: " + output_enc_path.string();
        return false;
    }

    crypto_secretstream_xchacha20poly1305_state state{};
    std::array<std::uint8_t, crypto_secretstream_xchacha20poly1305_HEADERBYTES> header{};
    if (crypto_secretstream_xchacha20poly1305_init_push(&state, header.data(), key.data()) != 0) {
        out_error = "crypto_secretstream_xchacha20poly1305_init_push failed";
        return false;
    }

    // Write file preamble: [12B magic][4B LE chunk size][24B XChaCha20-Poly1305 secretstream header]
    std::array<std::uint8_t, 4> chunk_sz_le{};
    write_le32(chunk_sz_le.data(), kCanonicalStreamChunkBytes);
    ofs.write(reinterpret_cast<const char*>(kCanonicalMagic.data()), static_cast<std::streamsize>(kCanonicalMagic.size()));
    ofs.write(reinterpret_cast<const char*>(chunk_sz_le.data()), static_cast<std::streamsize>(chunk_sz_le.size()));
    ofs.write(reinterpret_cast<const char*>(header.data()), static_cast<std::streamsize>(header.size()));

    const auto* aad = reinterpret_cast<const unsigned char*>(pack_id.data());
    const auto aad_len = static_cast<unsigned long long>(pack_id.size());

    std::vector<std::uint8_t> plain_buf(kCanonicalStreamChunkBytes);
    std::vector<std::uint8_t> cipher_buf(kCanonicalStreamChunkBytes + crypto_secretstream_xchacha20poly1305_ABYTES);

    for (;;) {
        ifs.read(reinterpret_cast<char*>(plain_buf.data()), static_cast<std::streamsize>(plain_buf.size()));
        const std::size_t n_read = static_cast<std::size_t>(ifs.gcount());
        const bool is_eof = ifs.eof() || (ifs.peek() == std::char_traits<char>::eof());
        const unsigned char tag = is_eof ? crypto_secretstream_xchacha20poly1305_TAG_FINAL : 0U;

        unsigned long long cipher_len = 0;
        if (crypto_secretstream_xchacha20poly1305_push(
                &state,
                cipher_buf.data(),
                &cipher_len,
                plain_buf.data(),
                static_cast<unsigned long long>(n_read),
                aad,
                aad_len,
                tag) != 0) {
            out_error = "crypto_secretstream_xchacha20poly1305_push failed";
            return false;
        }

        std::array<std::uint8_t, 4> frame_len_le{};
        write_le32(frame_len_le.data(), static_cast<std::uint32_t>(cipher_len));
        ofs.write(reinterpret_cast<const char*>(frame_len_le.data()), 4);
        ofs.write(reinterpret_cast<const char*>(cipher_buf.data()), static_cast<std::streamsize>(cipher_len));

        if (is_eof) {
            break;
        }
    }

    ofs.flush();
    if (!ofs) {
        out_error = "Failed to flush encrypted canonical blob";
        return false;
    }
    return true;
}

bool decrypt_canonical_blob(
    const std::filesystem::path& input_enc_path,
    const std::filesystem::path& output_plain_path,
    std::string_view pack_id,
    const CanonicalKey& key,
    std::string& out_error) {
    ensure_sodium_initialized();

    std::ifstream ifs(input_enc_path, std::ios::binary);
    if (!ifs) {
        out_error = "Failed to open encrypted canonical blob: " + input_enc_path.string();
        return false;
    }

    std::array<std::uint8_t, 12> magic{};
    std::array<std::uint8_t, 4> chunk_sz_le{};
    std::array<std::uint8_t, crypto_secretstream_xchacha20poly1305_HEADERBYTES> header{};

    ifs.read(reinterpret_cast<char*>(magic.data()), static_cast<std::streamsize>(magic.size()));
    ifs.read(reinterpret_cast<char*>(chunk_sz_le.data()), static_cast<std::streamsize>(chunk_sz_le.size()));
    ifs.read(reinterpret_cast<char*>(header.data()), static_cast<std::streamsize>(header.size()));
    if (!ifs || magic != kCanonicalMagic) {
        out_error = "Invalid encrypted canonical blob header";
        return false;
    }

    const std::uint32_t max_plain_chunk = read_le32(chunk_sz_le.data());
    if (max_plain_chunk == 0U || max_plain_chunk > (4U * 1024U * 1024U)) {
        out_error = "Invalid canonical blob chunk size in header";
        return false;
    }

    crypto_secretstream_xchacha20poly1305_state state{};
    if (crypto_secretstream_xchacha20poly1305_init_pull(&state, header.data(), key.data()) != 0) {
        out_error = "crypto_secretstream_xchacha20poly1305_init_pull failed";
        return false;
    }

    std::error_code ec;
    if (output_plain_path.has_parent_path()) {
        std::filesystem::create_directories(output_plain_path.parent_path(), ec);
        if (ec) {
            out_error = "Failed to create plaintext output directory: " + ec.message();
            return false;
        }
    }

    std::ofstream ofs(output_plain_path, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        out_error = "Failed to open plaintext output for write: " + output_plain_path.string();
        return false;
    }

    const auto* aad = reinterpret_cast<const unsigned char*>(pack_id.data());
    const auto aad_len = static_cast<unsigned long long>(pack_id.size());

    std::vector<std::uint8_t> cipher_buf;
    std::vector<std::uint8_t> plain_buf(max_plain_chunk);
    bool saw_final_tag = false;

    for (;;) {
        std::array<std::uint8_t, 4> frame_len_le{};
        ifs.read(reinterpret_cast<char*>(frame_len_le.data()), 4);
        if (ifs.gcount() == 0 && ifs.eof()) {
            break;
        }
        if (ifs.gcount() != 4) {
            ofs.close();
            std::filesystem::remove(output_plain_path, ec);
            out_error = "Truncated frame length in canonical encrypted blob";
            return false;
        }

        const std::uint32_t cipher_len = read_le32(frame_len_le.data());
        if (cipher_len < crypto_secretstream_xchacha20poly1305_ABYTES ||
            cipher_len > max_plain_chunk + crypto_secretstream_xchacha20poly1305_ABYTES) {
            ofs.close();
            std::filesystem::remove(output_plain_path, ec);
            out_error = "Out-of-range frame size in canonical encrypted blob";
            return false;
        }

        cipher_buf.resize(cipher_len);
        ifs.read(reinterpret_cast<char*>(cipher_buf.data()), static_cast<std::streamsize>(cipher_len));
        if (static_cast<std::size_t>(ifs.gcount()) != cipher_len) {
            ofs.close();
            std::filesystem::remove(output_plain_path, ec);
            out_error = "Truncated ciphertext frame in canonical encrypted blob";
            return false;
        }

        unsigned long long plain_len = 0;
        unsigned char tag = 0;
        if (crypto_secretstream_xchacha20poly1305_pull(
                &state,
                plain_buf.data(),
                &plain_len,
                &tag,
                cipher_buf.data(),
                static_cast<unsigned long long>(cipher_len),
                aad,
                aad_len) != 0) {
            ofs.close();
            std::filesystem::remove(output_plain_path, ec);
            out_error = "XChaCha20-Poly1305 authentication failed while decrypting canonical blob";
            return false;
        }

        if (plain_len > 0) {
            ofs.write(reinterpret_cast<const char*>(plain_buf.data()), static_cast<std::streamsize>(plain_len));
        }

        if (tag == crypto_secretstream_xchacha20poly1305_TAG_FINAL) {
            saw_final_tag = true;
            break;
        }
    }

    ofs.flush();
    if (!ofs || !saw_final_tag) {
        ofs.close();
        std::filesystem::remove(output_plain_path, ec);
        out_error = saw_final_tag ? "Failed to flush decrypted canonical output"
                                  : "Encrypted canonical blob truncated before TAG_FINAL";
        return false;
    }

    return true;
}

} // namespace p2p::core
