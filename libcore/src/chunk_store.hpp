#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <vector>

namespace p2p::core {

inline constexpr std::uint32_t kChunkSize = 64U * 1024U; // 64 KiB
inline constexpr std::size_t kBlake3HashSize = 32U;

using Hash256 = std::array<std::uint8_t, kBlake3HashSize>;

struct ChunkManifest {
    std::string file_name;
    std::uint64_t total_bytes{0};
    std::uint32_t chunk_size{kChunkSize};
    std::uint32_t chunk_count{0};
    std::uint8_t flags{0};
    Hash256 merkle_root{};
    std::vector<Hash256> chunk_hashes;
};

[[nodiscard]] std::uint32_t expected_chunk_count(std::uint64_t total_bytes, std::uint32_t chunk_size = kChunkSize) noexcept;
[[nodiscard]] std::size_t expected_chunk_length(std::uint64_t total_bytes, std::uint32_t chunk_index, std::uint32_t chunk_size = kChunkSize) noexcept;

[[nodiscard]] Hash256 compute_chunk_leaf_hash(std::uint32_t chunk_index, std::span<const std::uint8_t> data) noexcept;
[[nodiscard]] Hash256 compute_merkle_root(std::span<const Hash256> leaf_hashes) noexcept;

[[nodiscard]] bool verify_manifest_consistency(const ChunkManifest& manifest) noexcept;

[[nodiscard]] bool build_manifest_from_file(
    const std::filesystem::path& file_path,
    const std::string& file_name,
    std::uint8_t flags,
    ChunkManifest& out_manifest,
    std::string& out_error);

[[nodiscard]] bool read_file_chunk(
    const std::filesystem::path& file_path,
    std::uint32_t chunk_index,
    std::uint64_t total_bytes,
    std::vector<std::uint8_t>& out_bytes,
    std::string& out_error);

class ResumableChunkStore {
public:
    ResumableChunkStore() = default;
    ~ResumableChunkStore();

    ResumableChunkStore(const ResumableChunkStore&) = delete;
    ResumableChunkStore& operator=(const ResumableChunkStore&) = delete;

    [[nodiscard]] bool open_or_resume(
        const std::filesystem::path& session_dir,
        const ChunkManifest& manifest,
        bool& out_resumed_existing,
        std::string& out_error);

    [[nodiscard]] bool write_verified_chunk(
        std::uint32_t chunk_index,
        std::span<const std::uint8_t> data,
        std::string& out_error);

    [[nodiscard]] std::vector<std::uint8_t> build_missing_bitfield() const;

    [[nodiscard]] bool verify_full_merkle_root(std::string& out_error);

    [[nodiscard]] bool finalize_to(
        const std::filesystem::path& final_path,
        std::string& out_error);

    void close() noexcept;

    [[nodiscard]] bool is_chunk_done(std::uint32_t chunk_index) const noexcept;
    [[nodiscard]] std::uint32_t chunks_done() const noexcept { return chunks_done_; }
    [[nodiscard]] std::uint32_t chunks_total() const noexcept { return manifest_.chunk_count; }
    [[nodiscard]] bool is_complete() const noexcept { return chunks_done_ == manifest_.chunk_count; }
    [[nodiscard]] const std::filesystem::path& part_path() const noexcept { return part_path_; }
    [[nodiscard]] const std::filesystem::path& bitfield_path() const noexcept { return bitfield_path_; }

private:
    [[nodiscard]] bool try_load_bitfield(const ChunkManifest& expected, std::string& out_error);
    [[nodiscard]] bool persist_bitfield(std::string& out_error);

    std::filesystem::path session_dir_;
    std::filesystem::path part_path_;
    std::filesystem::path bitfield_path_;
    ChunkManifest manifest_{};
    std::vector<std::uint8_t> completed_bits_;
    std::uint32_t chunks_done_{0};
    std::fstream part_stream_;
    bool is_open_{false};
};

} // namespace p2p::core
