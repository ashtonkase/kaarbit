#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace desktop {

std::string encode_base64(const std::uint8_t* data, std::size_t len);
bool decode_base64(std::string_view b64, std::vector<std::uint8_t>& out_bytes);

bool encode_image_file_to_thumbnail_b64(
    const std::filesystem::path& image_path,
    std::string& out_b64,
    std::string& out_error);

bool decode_image_b64_to_rgba(
    std::string_view b64,
    std::vector<std::uint8_t>& out_rgba,
    int& out_width,
    int& out_height);

bool decode_image_file_to_rgba(
    const std::filesystem::path& image_path,
    std::vector<std::uint8_t>& out_rgba,
    int& out_width,
    int& out_height);

bool is_video_extension(const std::filesystem::path& p);
bool is_audio_extension(const std::filesystem::path& p);

} // namespace desktop
