#include "pack_bundle.hpp"

#include "watermark.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <system_error>

namespace p2p::core {

namespace {

constexpr std::array<std::uint8_t, 8> kPackMagic = {'K', 'A', 'R', 'B', 'P', 'K', '0', '1'};
constexpr std::uint32_t kMaxBundleFiles = 4096U;
constexpr std::uint32_t kMaxRelPathLen = 512U;
constexpr std::size_t kIoBufferSize = 64U * 1024U;

void write_le32(std::uint8_t* dst, std::uint32_t v) noexcept {
    dst[0] = static_cast<std::uint8_t>(v & 0xFFU);
    dst[1] = static_cast<std::uint8_t>((v >> 8U) & 0xFFU);
    dst[2] = static_cast<std::uint8_t>((v >> 16U) & 0xFFU);
    dst[3] = static_cast<std::uint8_t>((v >> 24U) & 0xFFU);
}

void write_le64(std::uint8_t* dst, std::uint64_t v) noexcept {
    for (std::size_t i = 0; i < 8U; ++i) {
        dst[i] = static_cast<std::uint8_t>((v >> (i * 8U)) & 0xFFULL);
    }
}

std::uint32_t read_le32(const std::uint8_t* src) noexcept {
    return static_cast<std::uint32_t>(src[0]) |
           (static_cast<std::uint32_t>(src[1]) << 8U) |
           (static_cast<std::uint32_t>(src[2]) << 16U) |
           (static_cast<std::uint32_t>(src[3]) << 24U);
}

std::uint64_t read_le64(const std::uint8_t* src) noexcept {
    std::uint64_t v = 0;
    for (std::size_t i = 0; i < 8U; ++i) {
        v |= static_cast<std::uint64_t>(src[i]) << (i * 8U);
    }
    return v;
}

bool is_ascii_digit(char c) noexcept {
    return c >= '0' && c <= '9';
}

char to_lower_ascii(char c) noexcept {
    return static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
}

bool is_safe_relative_path(std::string_view rel_path) noexcept {
    if (rel_path.empty() || rel_path.size() > kMaxRelPathLen) {
        return false;
    }
    if (rel_path.front() == '/' || rel_path.front() == '\\') {
        return false;
    }
    for (const char c : rel_path) {
        if (c == '\0' || c == ':' || c == '\\') {
            return false;
        }
    }

    std::size_t start = 0;
    while (start <= rel_path.size()) {
        const std::size_t slash = rel_path.find('/', start);
        const std::string_view seg = (slash == std::string_view::npos)
            ? rel_path.substr(start)
            : rel_path.substr(start, slash - start);
        if (seg.empty() || seg == "." || seg == "..") {
            return false;
        }
        if (slash == std::string_view::npos) {
            break;
        }
        start = slash + 1U;
    }
    return true;
}

std::string lowercase_ext(const std::filesystem::path& p) {
    std::string ext = p.extension().string();
    for (char& c : ext) {
        c = to_lower_ascii(c);
    }
    return ext;
}

bool copy_stream_exact(
    std::ifstream& ifs,
    std::ofstream& ofs,
    std::uint64_t bytes_to_copy,
    std::vector<char>& io_buf,
    std::string& out_error) {
    std::uint64_t remaining = bytes_to_copy;
    while (remaining > 0ULL) {
        const std::size_t chunk = static_cast<std::size_t>(
            std::min<std::uint64_t>(remaining, io_buf.size()));
        ifs.read(io_buf.data(), static_cast<std::streamsize>(chunk));
        if (static_cast<std::size_t>(ifs.gcount()) != chunk) {
            out_error = "Unexpected EOF while reading bundle stream";
            return false;
        }
        ofs.write(io_buf.data(), static_cast<std::streamsize>(chunk));
        if (!ofs) {
            out_error = "Failed writing extracted file bytes";
            return false;
        }
        remaining -= chunk;
    }
    return true;
}

} // namespace

bool natural_less(std::string_view a, std::string_view b) noexcept {
    std::size_t ia = 0;
    std::size_t ib = 0;
    while (ia < a.size() && ib < b.size()) {
        if (is_ascii_digit(a[ia]) && is_ascii_digit(b[ib])) {
            const std::size_t za = ia;
            const std::size_t zb = ib;
            while (ia < a.size() && a[ia] == '0') {
                ++ia;
            }
            while (ib < b.size() && b[ib] == '0') {
                ++ib;
            }
            const std::size_t da_start = ia;
            const std::size_t db_start = ib;
            while (ia < a.size() && is_ascii_digit(a[ia])) {
                ++ia;
            }
            while (ib < b.size() && is_ascii_digit(b[ib])) {
                ++ib;
            }
            const std::size_t da_len = ia - da_start;
            const std::size_t db_len = ib - db_start;
            if (da_len != db_len) {
                return da_len < db_len;
            }
            for (std::size_t k = 0; k < da_len; ++k) {
                if (a[da_start + k] != b[db_start + k]) {
                    return a[da_start + k] < b[db_start + k];
                }
            }
            const std::size_t total_a = ia - za;
            const std::size_t total_b = ib - zb;
            if (total_a != total_b) {
                return total_a < total_b;
            }
            continue;
        }

        const char ca = to_lower_ascii(a[ia]);
        const char cb = to_lower_ascii(b[ib]);
        if (ca != cb) {
            return ca < cb;
        }
        if (a[ia] != b[ib]) {
            // Deterministic tie-breaker when case differs
            const bool a_upper = (a[ia] != ca);
            const bool b_upper = (b[ib] != cb);
            if (a_upper != b_upper) {
                return a_upper;
            }
        }
        ++ia;
        ++ib;
    }
    return a.size() < b.size();
}

bool is_karb_pack_bundle(const std::filesystem::path& path) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec) || !std::filesystem::is_regular_file(path, ec)) {
        return false;
    }
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) {
        return false;
    }
    std::array<std::uint8_t, 8> magic{};
    ifs.read(reinterpret_cast<char*>(magic.data()), static_cast<std::streamsize>(magic.size()));
    return static_cast<std::size_t>(ifs.gcount()) == magic.size() && magic == kPackMagic;
}

bool pack_files_to_bundle(
    const std::vector<BundleInputEntry>& entries,
    const std::filesystem::path& out_bundle_path,
    std::string& out_error) {
    if (entries.empty() || entries.size() > kMaxBundleFiles) {
        out_error = "Bundle entry count out of range (1..4096)";
        return false;
    }

    struct ResolvedEntry {
        std::filesystem::path source_path;
        std::string relative_path;
        std::uint64_t size_bytes{0};
    };

    std::vector<ResolvedEntry> resolved;
    resolved.reserve(entries.size());
    std::error_code ec;
    for (const auto& entry : entries) {
        if (!is_safe_relative_path(entry.relative_path)) {
            out_error = "Unsafe or invalid relative path in pack bundle: " + entry.relative_path;
            return false;
        }
        const std::uint64_t sz = std::filesystem::file_size(entry.source_path, ec);
        if (ec) {
            out_error = "Failed to stat input file for bundle: " + entry.source_path.string();
            return false;
        }
        resolved.push_back(ResolvedEntry{
            .source_path = entry.source_path,
            .relative_path = entry.relative_path,
            .size_bytes = sz,
        });
    }

    if (out_bundle_path.has_parent_path()) {
        std::filesystem::create_directories(out_bundle_path.parent_path(), ec);
        if (ec) {
            out_error = "Failed to create bundle parent directory: " + ec.message();
            return false;
        }
    }

    std::ofstream ofs(out_bundle_path, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        out_error = "Failed to open bundle output file: " + out_bundle_path.string();
        return false;
    }

    ofs.write(reinterpret_cast<const char*>(kPackMagic.data()), static_cast<std::streamsize>(kPackMagic.size()));
    std::array<std::uint8_t, 8> le_buf{};
    write_le32(le_buf.data(), static_cast<std::uint32_t>(resolved.size()));
    ofs.write(reinterpret_cast<const char*>(le_buf.data()), 4);

    for (const auto& item : resolved) {
        write_le32(le_buf.data(), static_cast<std::uint32_t>(item.relative_path.size()));
        ofs.write(reinterpret_cast<const char*>(le_buf.data()), 4);
        ofs.write(item.relative_path.data(), static_cast<std::streamsize>(item.relative_path.size()));
        write_le64(le_buf.data(), item.size_bytes);
        ofs.write(reinterpret_cast<const char*>(le_buf.data()), 8);
    }

    if (!ofs) {
        out_error = "Failed writing bundle header";
        return false;
    }

    std::vector<char> io_buf(kIoBufferSize);
    for (const auto& item : resolved) {
        std::ifstream ifs(item.source_path, std::ios::binary);
        if (!ifs) {
            out_error = "Failed to open source file for bundle: " + item.source_path.string();
            return false;
        }
        std::uint64_t remaining = item.size_bytes;
        while (remaining > 0ULL) {
            const std::size_t chunk = static_cast<std::size_t>(
                std::min<std::uint64_t>(remaining, io_buf.size()));
            ifs.read(io_buf.data(), static_cast<std::streamsize>(chunk));
            if (static_cast<std::size_t>(ifs.gcount()) != chunk) {
                out_error = "Short read while packing file: " + item.source_path.string();
                return false;
            }
            ofs.write(io_buf.data(), static_cast<std::streamsize>(chunk));
            if (!ofs) {
                out_error = "Failed writing file payload into bundle";
                return false;
            }
            remaining -= chunk;
        }
    }

    ofs.flush();
    if (!ofs) {
        out_error = "Failed flushing bundle file";
        return false;
    }
    return true;
}

bool unpack_bundle_to_dir(
    const std::filesystem::path& bundle_path,
    const std::filesystem::path& pack_output_dir,
    std::string_view watermark_receipt_id_if_relay,
    std::vector<std::filesystem::path>& out_files,
    std::string& out_error) {
    out_files.clear();

    std::ifstream ifs(bundle_path, std::ios::binary);
    if (!ifs) {
        out_error = "Failed to open pack bundle: " + bundle_path.string();
        return false;
    }

    std::array<std::uint8_t, 8> magic{};
    ifs.read(reinterpret_cast<char*>(magic.data()), static_cast<std::streamsize>(magic.size()));
    if (static_cast<std::size_t>(ifs.gcount()) != magic.size() || magic != kPackMagic) {
        out_error = "Invalid pack bundle magic header";
        return false;
    }

    std::array<std::uint8_t, 8> le_buf{};
    ifs.read(reinterpret_cast<char*>(le_buf.data()), 4);
    if (ifs.gcount() != 4) {
        out_error = "Truncated pack bundle file count";
        return false;
    }
    const std::uint32_t file_count = read_le32(le_buf.data());
    if (file_count == 0U || file_count > kMaxBundleFiles) {
        out_error = "Pack bundle file count out of range";
        return false;
    }

    struct BundleTocEntry {
        std::string relative_path;
        std::uint64_t size_bytes{0};
    };

    std::vector<BundleTocEntry> toc;
    toc.reserve(file_count);
    for (std::uint32_t i = 0; i < file_count; ++i) {
        ifs.read(reinterpret_cast<char*>(le_buf.data()), 4);
        if (ifs.gcount() != 4) {
            out_error = "Truncated pack bundle TOC path length";
            return false;
        }
        const std::uint32_t path_len = read_le32(le_buf.data());
        if (path_len == 0U || path_len > kMaxRelPathLen) {
            out_error = "Invalid pack bundle TOC path length";
            return false;
        }
        std::string rel_path(path_len, '\0');
        ifs.read(rel_path.data(), static_cast<std::streamsize>(path_len));
        if (static_cast<std::size_t>(ifs.gcount()) != path_len) {
            out_error = "Truncated pack bundle TOC path";
            return false;
        }
        if (!is_safe_relative_path(rel_path)) {
            out_error = "Rejected unsafe path in pack bundle: " + rel_path;
            return false;
        }
        ifs.read(reinterpret_cast<char*>(le_buf.data()), 8);
        if (ifs.gcount() != 8) {
            out_error = "Truncated pack bundle TOC file size";
            return false;
        }
        const std::uint64_t fsize = read_le64(le_buf.data());
        toc.push_back(BundleTocEntry{
            .relative_path = std::move(rel_path),
            .size_bytes = fsize,
        });
    }

    std::error_code ec;
    std::filesystem::create_directories(pack_output_dir, ec);
    if (ec) {
        out_error = "Failed to create pack output directory: " + ec.message();
        return false;
    }

    std::vector<char> io_buf(kIoBufferSize);
    out_files.reserve(toc.size());

    for (const auto& entry : toc) {
        const auto rel_fs = std::filesystem::path(entry.relative_path).lexically_normal();
        const std::string rel_norm = rel_fs.generic_string();
        if (rel_fs.is_absolute() || rel_norm.empty() || rel_norm == "." ||
            rel_norm.starts_with("../") || rel_norm == "..") {
            out_error = "Normalized path escapes pack output directory: " + entry.relative_path;
            return false;
        }

        const auto final_path = pack_output_dir / rel_fs;
        if (final_path.has_parent_path()) {
            std::filesystem::create_directories(final_path.parent_path(), ec);
            if (ec) {
                out_error = "Failed creating track parent directories: " + ec.message();
                return false;
            }
        }

        const bool need_relay_media_wm =
            !watermark_receipt_id_if_relay.empty() && is_supported_watermark_media_extension(final_path);

        if (need_relay_media_wm) {
            const auto tmp_plain = std::filesystem::path(final_path.string() + ".tmp_plain" + lowercase_ext(final_path));
            {
                std::ofstream ofs(tmp_plain, std::ios::binary | std::ios::trunc);
                if (!ofs) {
                    out_error = "Failed to open temp media for relay extraction: " + tmp_plain.string();
                    return false;
                }
                if (!copy_stream_exact(ifs, ofs, entry.size_bytes, io_buf, out_error)) {
                    std::filesystem::remove(tmp_plain, ec);
                    return false;
                }
            }
            std::string wm_err;
            if (!embed_media_watermark(tmp_plain, final_path, watermark_receipt_id_if_relay, wm_err)) {
                std::filesystem::remove(tmp_plain, ec);
                out_error = "Relay local watermark embedding failed for " + entry.relative_path + ": " + wm_err;
                return false;
            }
            std::filesystem::remove(tmp_plain, ec);
        } else {
            std::ofstream ofs(final_path, std::ios::binary | std::ios::trunc);
            if (!ofs) {
                out_error = "Failed to open output file for extraction: " + final_path.string();
                return false;
            }
            if (!copy_stream_exact(ifs, ofs, entry.size_bytes, io_buf, out_error)) {
                return false;
            }
        }

        out_files.push_back(final_path);
    }

    return true;
}

} // namespace p2p::core
