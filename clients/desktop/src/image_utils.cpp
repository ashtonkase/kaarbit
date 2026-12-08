#include "desktop/image_utils.hpp"

#if defined(_MSC_VER)
#pragma warning(push, 0)
#endif
#include <stb_image.h>
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <fstream>
#include <system_error>

namespace desktop {

namespace {

constexpr std::string_view kB64Alphabet =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

int b64_decode_char(unsigned char c) noexcept {
    if (c >= 'A' && c <= 'Z') {
        return c - 'A';
    }
    if (c >= 'a' && c <= 'z') {
        return 26 + (c - 'a');
    }
    if (c >= '0' && c <= '9') {
        return 52 + (c - '0');
    }
    if (c == '+') {
        return 62;
    }
    if (c == '/') {
        return 63;
    }
    return -1;
}

void write_le16(std::uint8_t* dst, std::uint16_t v) noexcept {
    dst[0] = static_cast<std::uint8_t>(v & 0xFFU);
    dst[1] = static_cast<std::uint8_t>((v >> 8U) & 0xFFU);
}

void write_le32(std::uint8_t* dst, std::uint32_t v) noexcept {
    dst[0] = static_cast<std::uint8_t>(v & 0xFFU);
    dst[1] = static_cast<std::uint8_t>((v >> 8U) & 0xFFU);
    dst[2] = static_cast<std::uint8_t>((v >> 16U) & 0xFFU);
    dst[3] = static_cast<std::uint8_t>((v >> 24U) & 0xFFU);
}

std::vector<std::uint8_t> encode_rgba_to_bmp24(const std::uint8_t* rgba, int w, int h) {
    const std::size_t row_bytes = static_cast<std::size_t>(w) * 3U;
    const std::size_t row_stride = (row_bytes + 3U) & ~3ULL;
    const std::size_t pixel_bytes = row_stride * static_cast<std::size_t>(h);
    const std::size_t total_size = 54U + pixel_bytes;

    std::vector<std::uint8_t> bmp(total_size, 0U);
    bmp[0] = 'B';
    bmp[1] = 'M';
    write_le32(bmp.data() + 2, static_cast<std::uint32_t>(total_size));
    write_le32(bmp.data() + 10, 54U);
    write_le32(bmp.data() + 14, 40U);
    write_le32(bmp.data() + 18, static_cast<std::uint32_t>(w));
    write_le32(bmp.data() + 22, static_cast<std::uint32_t>(h));
    write_le16(bmp.data() + 26, 1U);
    write_le16(bmp.data() + 28, 24U);
    write_le32(bmp.data() + 34, static_cast<std::uint32_t>(pixel_bytes));

    // Bottom-up BGR rows
    for (int y = 0; y < h; ++y) {
        const int src_y = h - 1 - y;
        const std::uint8_t* src_row = rgba + static_cast<std::size_t>(src_y) * static_cast<std::size_t>(w) * 4U;
        std::uint8_t* dst_row = bmp.data() + 54U + static_cast<std::size_t>(y) * row_stride;
        for (int x = 0; x < w; ++x) {
            const std::uint8_t r = src_row[x * 4 + 0];
            const std::uint8_t g = src_row[x * 4 + 1];
            const std::uint8_t b = src_row[x * 4 + 2];
            dst_row[x * 3 + 0] = b;
            dst_row[x * 3 + 1] = g;
            dst_row[x * 3 + 2] = r;
        }
    }
    return bmp;
}

std::string lowercase_ext(const std::filesystem::path& p) {
    std::string ext = p.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return ext;
}

} // namespace

std::string encode_base64(const std::uint8_t* data, std::size_t len) {
    if (!data || len == 0U) {
        return {};
    }
    std::string out;
    out.reserve(((len + 2U) / 3U) * 4U);
    for (std::size_t i = 0; i < len; i += 3U) {
        const std::uint32_t b0 = data[i];
        const bool has1 = (i + 1U) < len;
        const bool has2 = (i + 2U) < len;
        const std::uint32_t b1 = has1 ? data[i + 1U] : 0U;
        const std::uint32_t b2 = has2 ? data[i + 2U] : 0U;
        const std::uint32_t triple = (b0 << 16U) | (b1 << 8U) | b2;

        out.push_back(kB64Alphabet[(triple >> 18U) & 0x3FU]);
        out.push_back(kB64Alphabet[(triple >> 12U) & 0x3FU]);
        out.push_back(has1 ? kB64Alphabet[(triple >> 6U) & 0x3FU] : '=');
        out.push_back(has2 ? kB64Alphabet[triple & 0x3FU] : '=');
    }
    return out;
}

bool decode_base64(std::string_view b64, std::vector<std::uint8_t>& out_bytes) {
    out_bytes.clear();
    if (b64.empty()) {
        return false;
    }

    std::uint32_t val = 0;
    int valb = -8;
    out_bytes.reserve((b64.size() * 3U) / 4U);
    for (const char ch : b64) {
        const unsigned char uc = static_cast<unsigned char>(ch);
        if (std::isspace(uc)) {
            continue;
        }
        if (ch == '=') {
            break;
        }
        const int d = b64_decode_char(uc);
        if (d < 0) {
            out_bytes.clear();
            return false;
        }
        val = (val << 6U) + static_cast<std::uint32_t>(d);
        valb += 6;
        if (valb >= 0) {
            out_bytes.push_back(static_cast<std::uint8_t>((val >> valb) & 0xFFU));
            valb -= 8;
        }
    }
    return !out_bytes.empty();
}

bool encode_image_file_to_thumbnail_b64(
    const std::filesystem::path& image_path,
    std::string& out_b64,
    std::string& out_error) {
    out_b64.clear();
    std::error_code ec;
    if (image_path.empty() || !std::filesystem::exists(image_path, ec) ||
        !std::filesystem::is_regular_file(image_path, ec)) {
        out_error = "Image file does not exist: " + image_path.string();
        return false;
    }

    std::ifstream ifs(image_path, std::ios::binary);
    if (!ifs) {
        out_error = "Failed to open image file: " + image_path.string();
        return false;
    }
    std::vector<std::uint8_t> raw(
        (std::istreambuf_iterator<char>(ifs)),
        std::istreambuf_iterator<char>());
    if (raw.empty()) {
        out_error = "Image file is empty";
        return false;
    }

    int w = 0;
    int h = 0;
    int comp = 0;
    unsigned char* pixels = stbi_load_from_memory(
        raw.data(), static_cast<int>(raw.size()), &w, &h, &comp, 4);
    if (!pixels || w <= 0 || h <= 0) {
        if (pixels) {
            stbi_image_free(pixels);
        }
        out_error = "Unsupported or corrupted image file";
        return false;
    }

    // If raw file is already compact (<= 48 KiB), preserve original PNG/JPG bytes.
    if (raw.size() <= 49152U) {
        stbi_image_free(pixels);
        out_b64 = encode_base64(raw.data(), raw.size());
        return true;
    }

    // Otherwise downscale to <= 128x128 and encode as compact 24-bit BMP.
    constexpr int kMaxDim = 128;
    int dst_w = w;
    int dst_h = h;
    if (w > kMaxDim || h > kMaxDim) {
        if (w >= h) {
            dst_w = kMaxDim;
            dst_h = std::max(1, (h * kMaxDim) / w);
        } else {
            dst_h = kMaxDim;
            dst_w = std::max(1, (w * kMaxDim) / h);
        }
    }

    std::vector<std::uint8_t> scaled(static_cast<std::size_t>(dst_w) * static_cast<std::size_t>(dst_h) * 4U);
    for (int y = 0; y < dst_h; ++y) {
        const int sy = std::min(h - 1, (y * h) / dst_h);
        for (int x = 0; x < dst_w; ++x) {
            const int sx = std::min(w - 1, (x * w) / dst_w);
            const std::size_t si = (static_cast<std::size_t>(sy) * static_cast<std::size_t>(w) + static_cast<std::size_t>(sx)) * 4U;
            const std::size_t di = (static_cast<std::size_t>(y) * static_cast<std::size_t>(dst_w) + static_cast<std::size_t>(x)) * 4U;
            scaled[di + 0] = pixels[si + 0];
            scaled[di + 1] = pixels[si + 1];
            scaled[di + 2] = pixels[si + 2];
            scaled[di + 3] = pixels[si + 3];
        }
    }
    stbi_image_free(pixels);

    const auto bmp = encode_rgba_to_bmp24(scaled.data(), dst_w, dst_h);
    out_b64 = encode_base64(bmp.data(), bmp.size());
    return !out_b64.empty();
}

bool decode_image_b64_to_rgba(
    std::string_view b64,
    std::vector<std::uint8_t>& out_rgba,
    int& out_width,
    int& out_height) {
    out_rgba.clear();
    out_width = 0;
    out_height = 0;

    std::vector<std::uint8_t> raw;
    if (!decode_base64(b64, raw)) {
        return false;
    }

    int comp = 0;
    unsigned char* pixels = stbi_load_from_memory(
        raw.data(), static_cast<int>(raw.size()), &out_width, &out_height, &comp, 4);
    if (!pixels || out_width <= 0 || out_height <= 0) {
        if (pixels) {
            stbi_image_free(pixels);
        }
        return false;
    }

    const std::size_t byte_count =
        static_cast<std::size_t>(out_width) * static_cast<std::size_t>(out_height) * 4U;
    out_rgba.assign(pixels, pixels + byte_count);
    stbi_image_free(pixels);
    return true;
}

bool decode_image_file_to_rgba(
    const std::filesystem::path& image_path,
    std::vector<std::uint8_t>& out_rgba,
    int& out_width,
    int& out_height) {
    out_rgba.clear();
    out_width = 0;
    out_height = 0;

    std::ifstream ifs(image_path, std::ios::binary);
    if (!ifs) {
        return false;
    }
    std::vector<std::uint8_t> raw(
        (std::istreambuf_iterator<char>(ifs)),
        std::istreambuf_iterator<char>());
    if (raw.empty()) {
        return false;
    }

    int comp = 0;
    unsigned char* pixels = stbi_load_from_memory(
        raw.data(), static_cast<int>(raw.size()), &out_width, &out_height, &comp, 4);
    if (!pixels || out_width <= 0 || out_height <= 0) {
        if (pixels) {
            stbi_image_free(pixels);
        }
        return false;
    }

    const std::size_t byte_count =
        static_cast<std::size_t>(out_width) * static_cast<std::size_t>(out_height) * 4U;
    out_rgba.assign(pixels, pixels + byte_count);
    stbi_image_free(pixels);
    return true;
}

bool is_video_extension(const std::filesystem::path& p) {
    const std::string ext = lowercase_ext(p);
    return ext == ".mp4" || ext == ".mov" || ext == ".mkv" || ext == ".webm" || ext == ".avi" || ext == ".m4v";
}

bool is_audio_extension(const std::filesystem::path& p) {
    static constexpr std::array<std::string_view, 9> kAudio = {
        ".wav", ".flac", ".mp3", ".ogg", ".aac", ".m4a", ".aiff", ".aif", ".opus",
    };
    const std::string ext = lowercase_ext(p);
    for (const auto cand : kAudio) {
        if (ext == cand) {
            return true;
        }
    }
    return false;
}

} // namespace desktop
