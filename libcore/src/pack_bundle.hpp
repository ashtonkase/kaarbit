#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace p2p::core {

struct BundleInputEntry {
    std::filesystem::path source_path;
    std::string relative_path;
};

[[nodiscard]] bool natural_less(std::string_view a, std::string_view b) noexcept;

[[nodiscard]] bool is_karb_pack_bundle(const std::filesystem::path& path);

[[nodiscard]] bool pack_files_to_bundle(
    const std::vector<BundleInputEntry>& entries,
    const std::filesystem::path& out_bundle_path,
    std::string& out_error);

[[nodiscard]] bool unpack_bundle_to_dir(
    const std::filesystem::path& bundle_path,
    const std::filesystem::path& pack_output_dir,
    std::string_view watermark_receipt_id_if_relay,
    std::vector<std::filesystem::path>& out_files,
    std::string& out_error);

} // namespace p2p::core
