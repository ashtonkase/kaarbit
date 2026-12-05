#pragma once

#include <d3d11.h>
#include <imgui.h>

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace desktop::ui {

class Dx11TextureManager {
public:
    Dx11TextureManager() = default;
    ~Dx11TextureManager();

    Dx11TextureManager(const Dx11TextureManager&) = delete;
    Dx11TextureManager& operator=(const Dx11TextureManager&) = delete;

    void init(ID3D11Device* device, ID3D11DeviceContext* context);
    void shutdown();

    ImTextureID get_or_load_b64(const std::string& cache_key, std::string_view b64);
    ImTextureID get_or_load_file(const std::filesystem::path& image_path);

    ImTextureID update_video_frame(
        const std::vector<std::uint8_t>& rgba,
        int width,
        int height);

    ImTextureID current_video_texture() const noexcept;

private:
    struct CachedTexture {
        ID3D11Texture2D* texture{nullptr};
        ID3D11ShaderResourceView* srv{nullptr};
        int width{0};
        int height{0};
        std::size_t source_hash{0};
    };

    bool create_static_texture(
        const std::uint8_t* rgba,
        int width,
        int height,
        CachedTexture& out_tex);
    void release_texture(CachedTexture& tex) noexcept;

    ID3D11Device* device_{nullptr};
    ID3D11DeviceContext* context_{nullptr};
    std::unordered_map<std::string, CachedTexture> cache_;
    CachedTexture video_tex_{};
};

} // namespace desktop::ui
