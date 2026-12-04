#include "chunk_store.hpp"

#include <blake3.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>
#include <system_error>

namespace p2p::core {

namespace {

constexpr std::array<std::uint8_t, 8> kBitfieldMagic = {'K', 'A', 'R', 'B', 'B', 'F', '0', '1'};
constexpr std::size_t kBitfieldHeaderSize = 8 + 8 + 4 + 4 + 1 + kBlake3HashSize + 4; // 61 bytes

void write_le32(std::uint8_t* dst, std::uint32_t v) noexcept {
    dst[0] = static_cast<std::uint8_t>(v & 0xFFU);
    dst[1] = static_cast<std::uint8_t>((v >> 8U) & 0xFFU);
    dst[2] = static_cast<std::uint8_t>((v >> 16U) & 0xFFU);
    dst[3] = static_cast<std::uint8_t>((v >> 24U) & 0xFFU);
}

void write_le64(std::uint8_t* dst, std::uint64_t v) noexcept {
    for (std::size_t i = 0; i < 8; ++i) {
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
    for (std::size_t i = 0; i < 8; ++i) {
        v |= static_cast<std::uint64_t>(src[i]) << (i * 8U);
    }
    return v;
}

std::size_t bitfield_byte_len(std::uint32_t chunk_count) noexcept {
    return (static_cast<std::size_t>(chunk_count) + 7U) / 8U;
}

std::uint32_t count_completed_bits(const std::vector<std::uint8_t>& bits, std::uint32_t chunk_count) noexcept {
    std::uint32_t count = 0;
    for (std::uint32_t i = 0; i < chunk_count; ++i) {
        if ((bits[i / 8U] & static_cast<std::uint8_t>(1U << (i % 8U))) != 0U) {
            ++count;
        }
    }
    return count;
}

} // namespace

std::uint32_t expected_chunk_count(std::uint64_t total_bytes, std::uint32_t chunk_size) noexcept {
    if (total_bytes == 0 || chunk_size == 0) {
        return 0;
    }
    return static_cast<std::uint32_t>((total_bytes + chunk_size - 1ULL) / chunk_size);
}

std::size_t expected_chunk_length(
    std::uint64_t total_bytes,
    std::uint32_t chunk_index,
    std::uint32_t chunk_size) noexcept {
    if (chunk_size == 0) {
        return 0;
    }
    const std::uint64_t offset = static_cast<std::uint64_t>(chunk_index) * chunk_size;
    if (offset >= total_bytes) {
        return 0;
    }
    const std::uint64_t rem = total_bytes - offset;
    return static_cast<std::size_t>(std::min<std::uint64_t>(rem, chunk_size));
}

Hash256 compute_chunk_leaf_hash(
    std::uint32_t chunk_index,
    std::span<const std::uint8_t> data) noexcept {
    blake3_hasher hasher{};
    blake3_hasher_init(&hasher);

    const std::uint8_t leaf_tag = 0x00U;
    std::array<std::uint8_t, 8> index_le{};
    write_le64(index_le.data(), static_cast<std::uint64_t>(chunk_index));

    blake3_hasher_update(&hasher, &leaf_tag, 1U);
    blake3_hasher_update(&hasher, index_le.data(), index_le.size());
    if (!data.empty()) {
        blake3_hasher_update(&hasher, data.data(), data.size());
    }

    Hash256 out{};
    blake3_hasher_finalize(&hasher, out.data(), out.size());
    return out;
}

Hash256 compute_merkle_root(std::span<const Hash256> leaf_hashes) noexcept {
    if (leaf_hashes.empty()) {
        blake3_hasher hasher{};
        blake3_hasher_init(&hasher);
        Hash256 out{};
        blake3_hasher_finalize(&hasher, out.data(), out.size());
        return out;
    }
    if (leaf_hashes.size() == 1U) {
        return leaf_hashes[0];
    }

    std::vector<Hash256> level(leaf_hashes.begin(), leaf_hashes.end());
    std::vector<Hash256> next_level;

    while (level.size() > 1U) {
        next_level.clear();
        next_level.reserve((level.size() + 1U) / 2U);

        for (std::size_t i = 0; i < level.size(); i += 2U) {
            if (i + 1U < level.size()) {
                blake3_hasher hasher{};
                blake3_hasher_init(&hasher);
                const std::uint8_t node_tag = 0x01U;
                blake3_hasher_update(&hasher, &node_tag, 1U);
                blake3_hasher_update(&hasher, level[i].data(), level[i].size());
                blake3_hasher_update(&hasher, level[i + 1U].data(), level[i + 1U].size());
                Hash256 parent{};
                blake3_hasher_finalize(&hasher, parent.data(), parent.size());
                next_level.push_back(parent);
            } else {
                // Promote odd trailing node upward.
                next_level.push_back(level[i]);
            }
        }
        level.swap(next_level);
    }
    return level[0];
}

bool verify_manifest_consistency(const ChunkManifest& manifest) noexcept {
    if (manifest.chunk_size != kChunkSize) {
        return false;
    }
    const std::uint32_t expected_count = expected_chunk_count(manifest.total_bytes, manifest.chunk_size);
    if (manifest.chunk_count != expected_count) {
        return false;
    }
    if (manifest.chunk_hashes.size() != manifest.chunk_count) {
        return false;
    }
    const Hash256 computed_root = compute_merkle_root(manifest.chunk_hashes);
    return computed_root == manifest.merkle_root;
}

bool build_manifest_from_file(
    const std::filesystem::path& file_path,
    const std::string& file_name,
    std::uint8_t flags,
    ChunkManifest& out_manifest,
    std::string& out_error) {
    std::error_code ec;
    const std::uint64_t file_size = std::filesystem::file_size(file_path, ec);
    if (ec) {
        out_error = "Failed to stat file for manifest: " + ec.message();
        return false;
    }

    std::ifstream ifs(file_path, std::ios::binary);
    if (!ifs) {
        out_error = "Failed to open file for manifest: " + file_path.string();
        return false;
    }

    ChunkManifest manifest{};
    manifest.file_name = file_name;
    manifest.total_bytes = file_size;
    manifest.chunk_size = kChunkSize;
    manifest.chunk_count = expected_chunk_count(file_size, kChunkSize);
    manifest.flags = flags;
    manifest.chunk_hashes.reserve(manifest.chunk_count);

    std::vector<std::uint8_t> buffer(kChunkSize);
    for (std::uint32_t idx = 0; idx < manifest.chunk_count; ++idx) {
        const std::size_t expected_len = expected_chunk_length(file_size, idx, kChunkSize);
        ifs.read(reinterpret_cast<char*>(buffer.data()), static_cast<std::streamsize>(expected_len));
        if (static_cast<std::size_t>(ifs.gcount()) != expected_len) {
            out_error = "Short read while building BLAKE3 manifest at chunk " + std::to_string(idx);
            return false;
        }
        manifest.chunk_hashes.push_back(
            compute_chunk_leaf_hash(idx, std::span<const std::uint8_t>(buffer.data(), expected_len)));
    }

    manifest.merkle_root = compute_merkle_root(manifest.chunk_hashes);
    out_manifest = std::move(manifest);
    return true;
}

bool read_file_chunk(
    const std::filesystem::path& file_path,
    std::uint32_t chunk_index,
    std::uint64_t total_bytes,
    std::vector<std::uint8_t>& out_bytes,
    std::string& out_error) {
    const std::size_t expected_len = expected_chunk_length(total_bytes, chunk_index, kChunkSize);
    if (expected_len == 0) {
        out_error = "Chunk index out of range: " + std::to_string(chunk_index);
        return false;
    }

    std::ifstream ifs(file_path, std::ios::binary);
    if (!ifs) {
        out_error = "Failed to open source file for chunk read: " + file_path.string();
        return false;
    }

    const std::uint64_t offset = static_cast<std::uint64_t>(chunk_index) * kChunkSize;
    ifs.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
    if (!ifs) {
        out_error = "Failed to seek source file to chunk offset";
        return false;
    }

    out_bytes.resize(expected_len);
    ifs.read(reinterpret_cast<char*>(out_bytes.data()), static_cast<std::streamsize>(expected_len));
    if (static_cast<std::size_t>(ifs.gcount()) != expected_len) {
        out_error = "Short read on chunk " + std::to_string(chunk_index);
        return false;
    }
    return true;
}

ResumableChunkStore::~ResumableChunkStore() {
    close();
}

void ResumableChunkStore::close() noexcept {
    if (part_stream_.is_open()) {
        part_stream_.flush();
        part_stream_.close();
    }
    is_open_ = false;
}

bool ResumableChunkStore::try_load_bitfield(const ChunkManifest& expected, std::string& out_error) {
    (void)out_error;
    std::error_code ec;
    if (!std::filesystem::exists(bitfield_path_, ec) || !std::filesystem::exists(part_path_, ec)) {
        return false;
    }

    const std::uint64_t part_size = std::filesystem::file_size(part_path_, ec);
    if (ec || part_size != expected.total_bytes) {
        return false;
    }

    std::ifstream ifs(bitfield_path_, std::ios::binary);
    if (!ifs) {
        return false;
    }

    std::array<std::uint8_t, kBitfieldHeaderSize> hdr{};
    ifs.read(reinterpret_cast<char*>(hdr.data()), static_cast<std::streamsize>(hdr.size()));
    if (static_cast<std::size_t>(ifs.gcount()) != hdr.size()) {
        return false;
    }

    if (std::memcmp(hdr.data(), kBitfieldMagic.data(), kBitfieldMagic.size()) != 0) {
        return false;
    }

    const std::uint64_t total_bytes = read_le64(hdr.data() + 8);
    const std::uint32_t chunk_size = read_le32(hdr.data() + 16);
    const std::uint32_t chunk_count = read_le32(hdr.data() + 20);
    const std::uint8_t flags = hdr[24];

    Hash256 saved_root{};
    std::memcpy(saved_root.data(), hdr.data() + 25, kBlake3HashSize);
    const std::uint32_t bf_bytes = read_le32(hdr.data() + 25 + kBlake3HashSize);

    const std::size_t expected_bf_bytes = bitfield_byte_len(expected.chunk_count);
    if (total_bytes != expected.total_bytes ||
        chunk_size != expected.chunk_size ||
        chunk_count != expected.chunk_count ||
        flags != expected.flags ||
        saved_root != expected.merkle_root ||
        bf_bytes != expected_bf_bytes) {
        return false;
    }

    std::vector<std::uint8_t> loaded_bits(expected_bf_bytes, 0U);
    if (expected_bf_bytes > 0) {
        ifs.read(reinterpret_cast<char*>(loaded_bits.data()), static_cast<std::streamsize>(expected_bf_bytes));
        if (static_cast<std::size_t>(ifs.gcount()) != expected_bf_bytes) {
            return false;
        }
    }

    completed_bits_ = std::move(loaded_bits);
    chunks_done_ = count_completed_bits(completed_bits_, expected.chunk_count);
    return true;
}

bool ResumableChunkStore::persist_bitfield(std::string& out_error) {
    std::array<std::uint8_t, kBitfieldHeaderSize> hdr{};
    std::memcpy(hdr.data(), kBitfieldMagic.data(), kBitfieldMagic.size());
    write_le64(hdr.data() + 8, manifest_.total_bytes);
    write_le32(hdr.data() + 16, manifest_.chunk_size);
    write_le32(hdr.data() + 20, manifest_.chunk_count);
    hdr[24] = manifest_.flags;
    std::memcpy(hdr.data() + 25, manifest_.merkle_root.data(), kBlake3HashSize);
    write_le32(hdr.data() + 25 + kBlake3HashSize, static_cast<std::uint32_t>(completed_bits_.size()));

    std::ofstream ofs(bitfield_path_, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        out_error = "Failed to open bitfield file for write: " + bitfield_path_.string();
        return false;
    }
    ofs.write(reinterpret_cast<const char*>(hdr.data()), static_cast<std::streamsize>(hdr.size()));
    if (!completed_bits_.empty()) {
        ofs.write(reinterpret_cast<const char*>(completed_bits_.data()), static_cast<std::streamsize>(completed_bits_.size()));
    }
    ofs.flush();
    if (!ofs) {
        out_error = "Failed to flush bitfield file: " + bitfield_path_.string();
        return false;
    }
    return true;
}

bool ResumableChunkStore::open_or_resume(
    const std::filesystem::path& session_dir,
    const ChunkManifest& manifest,
    bool& out_resumed_existing,
    std::string& out_error) {
    close();
    out_resumed_existing = false;

    if (!verify_manifest_consistency(manifest)) {
        out_error = "Invalid or inconsistent BLAKE3 ChunkManifest";
        return false;
    }

    std::error_code ec;
    std::filesystem::create_directories(session_dir, ec);
    if (ec) {
        out_error = "Failed to create session dir: " + ec.message();
        return false;
    }

    session_dir_ = session_dir;
    part_path_ = session_dir / "transfer.part";
    bitfield_path_ = session_dir / "transfer.bitfield";
    manifest_ = manifest;

    if (try_load_bitfield(manifest_, out_error)) {
        out_resumed_existing = true;
    } else {
        completed_bits_.assign(bitfield_byte_len(manifest_.chunk_count), 0U);
        chunks_done_ = 0;

        // Pre-allocate or create exact-sized .part file.
        {
            std::ofstream create_part(part_path_, std::ios::binary | std::ios::trunc);
            if (!create_part) {
                out_error = "Failed to create .part file: " + part_path_.string();
                return false;
            }
        }
        std::filesystem::resize_file(part_path_, manifest_.total_bytes, ec);
        if (ec) {
            out_error = "Failed to pre-size .part file: " + ec.message();
            return false;
        }
        if (!persist_bitfield(out_error)) {
            return false;
        }
    }

    part_stream_.open(part_path_, std::ios::binary | std::ios::in | std::ios::out);
    if (!part_stream_) {
        out_error = "Failed to open .part file for random read/write: " + part_path_.string();
        return false;
    }

    is_open_ = true;
    return true;
}

bool ResumableChunkStore::is_chunk_done(std::uint32_t chunk_index) const noexcept {
    if (chunk_index >= manifest_.chunk_count) {
        return false;
    }
    const std::size_t byte_idx = chunk_index / 8U;
    if (byte_idx >= completed_bits_.size()) {
        return false;
    }
    return (completed_bits_[byte_idx] & static_cast<std::uint8_t>(1U << (chunk_index % 8U))) != 0U;
}

std::vector<std::uint8_t> ResumableChunkStore::build_missing_bitfield() const {
    const std::size_t n_bytes = bitfield_byte_len(manifest_.chunk_count);
    std::vector<std::uint8_t> missing(n_bytes, 0U);
    for (std::uint32_t i = 0; i < manifest_.chunk_count; ++i) {
        if (!is_chunk_done(i)) {
            missing[i / 8U] |= static_cast<std::uint8_t>(1U << (i % 8U));
        }
    }
    return missing;
}

bool ResumableChunkStore::write_verified_chunk(
    std::uint32_t chunk_index,
    std::span<const std::uint8_t> data,
    std::string& out_error) {
    if (!is_open_) {
        out_error = "ResumableChunkStore is not open";
        return false;
    }
    if (chunk_index >= manifest_.chunk_count) {
        out_error = "Chunk index out of bounds: " + std::to_string(chunk_index);
        return false;
    }

    const std::size_t expected_len = expected_chunk_length(manifest_.total_bytes, chunk_index, manifest_.chunk_size);
    if (data.size() != expected_len) {
        out_error = "Chunk length mismatch at index " + std::to_string(chunk_index);
        return false;
    }

    // Verify BLAKE3 subtree leaf hash BEFORE writing a single byte to .part storage.
    const Hash256 actual_hash = compute_chunk_leaf_hash(chunk_index, data);
    if (actual_hash != manifest_.chunk_hashes[chunk_index]) {
        out_error = "BLAKE3 subtree hash mismatch at chunk " + std::to_string(chunk_index);
        return false;
    }

    const std::uint64_t offset = static_cast<std::uint64_t>(chunk_index) * manifest_.chunk_size;
    part_stream_.seekp(static_cast<std::streamoff>(offset), std::ios::beg);
    part_stream_.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    part_stream_.flush();
    if (!part_stream_) {
        out_error = "Failed to write verified chunk " + std::to_string(chunk_index) + " to .part";
        return false;
    }

    const bool was_done = is_chunk_done(chunk_index);
    completed_bits_[chunk_index / 8U] |= static_cast<std::uint8_t>(1U << (chunk_index % 8U));
    if (!was_done) {
        ++chunks_done_;
    }

    return persist_bitfield(out_error);
}

bool ResumableChunkStore::verify_full_merkle_root(std::string& out_error) {
    if (!is_open_) {
        out_error = "ResumableChunkStore is not open";
        return false;
    }
    if (!is_complete()) {
        out_error = "Transfer incomplete: " + std::to_string(chunks_done_) + "/" +
                    std::to_string(manifest_.chunk_count) + " chunks";
        return false;
    }

    part_stream_.flush();

    std::ifstream ifs(part_path_, std::ios::binary);
    if (!ifs) {
        out_error = "Failed to open .part file for final BLAKE3 Merkle verification";
        return false;
    }

    std::vector<Hash256> recomputed_leaves;
    recomputed_leaves.reserve(manifest_.chunk_count);
    std::vector<std::uint8_t> buf(manifest_.chunk_size);

    for (std::uint32_t i = 0; i < manifest_.chunk_count; ++i) {
        const std::size_t expected_len = expected_chunk_length(manifest_.total_bytes, i, manifest_.chunk_size);
        ifs.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(expected_len));
        if (static_cast<std::size_t>(ifs.gcount()) != expected_len) {
            out_error = "Short read during final BLAKE3 verification at chunk " + std::to_string(i);
            return false;
        }
        const Hash256 leaf = compute_chunk_leaf_hash(i, std::span<const std::uint8_t>(buf.data(), expected_len));
        if (leaf != manifest_.chunk_hashes[i]) {
            out_error = "Final BLAKE3 leaf verification failed at chunk " + std::to_string(i);
            return false;
        }
        recomputed_leaves.push_back(leaf);
    }

    const Hash256 final_root = compute_merkle_root(recomputed_leaves);
    if (final_root != manifest_.merkle_root) {
        out_error = "Final BLAKE3 Merkle root mismatch";
        return false;
    }
    return true;
}

bool ResumableChunkStore::finalize_to(
    const std::filesystem::path& final_path,
    std::string& out_error) {
    close();

    std::error_code ec;
    if (final_path.has_parent_path()) {
        std::filesystem::create_directories(final_path.parent_path(), ec);
        if (ec) {
            out_error = "Failed to create output parent directories: " + ec.message();
            return false;
        }
    }

    std::filesystem::remove(final_path, ec);
    ec.clear();
    std::filesystem::rename(part_path_, final_path, ec);
    if (ec) {
        // Cross-device fallback: copy then remove.
        ec.clear();
        std::filesystem::copy_file(part_path_, final_path, std::filesystem::copy_options::overwrite_existing, ec);
        if (ec) {
            out_error = "Failed to move verified .part file to final path: " + ec.message();
            return false;
        }
        std::filesystem::remove(part_path_, ec);
    }

    ec.clear();
    std::filesystem::remove(bitfield_path_, ec);
    return true;
}

} // namespace p2p::core
