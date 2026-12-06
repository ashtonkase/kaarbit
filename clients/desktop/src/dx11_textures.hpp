#pragma once

#include <d3d11.h>
#include <imgui.h>

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace desktop::ui {

struct TextureInfo {
    ImTextureID id{0};
    int width{0};
    int height{0};
    ID3D11SamplerState* sampler{nullptr};
};

class Dx11TextureManager {
public:
    Dx11TextureManager() = default;
    ~Dx11TextureManager();

    Dx11TextureManager(const Dx11TextureManager&) = delete;
    Dx11TextureManager& operator=(const Dx11TextureManager&) = delete;

    void init(ID3D11Device* device, ID3D11DeviceContext* context);
    void shutdown();

    TextureInfo get_or_load_b64_info(const std::string& cache_key, std::string_view b64);
    TextureInfo get_or_load_file_info(const std::filesystem::path& image_path);
    ImTextureID get_or_load_b64(const std::string& cache_key, std::string_view b64);
    ImTextureID get_or_load_file(const std::filesystem::path& image_path);

    ImTextureID update_video_frame(
        const std::vector<std::uint8_t>& rgba,
        int width,
        int height,
        int src_row_pitch = 0,
        std::string* out_error = nullptr);
    void clear_video_texture();

    ImTextureID current_video_texture() const noexcept;

    ID3D11SamplerState* anisotropic_sampler() const noexcept;
    static void push_anisotropic_sampler(ImDrawList* draw_list, ID3D11SamplerState* sampler);
    static void pop_anisotropic_sampler(ImDrawList* draw_list);

private:
    struct CachedTexture {
        ID3D11Texture2D* texture{nullptr};
        ID3D11ShaderResourceView* srv{nullptr};
        int width{0};
        int height{0};
        std::size_t source_hash{0};
    };

    bool is_render_thread() const noexcept;
    bool create_static_texture(
        const std::uint8_t* rgba,
        int width,
        int height,
        CachedTexture& out_tex);
    void release_texture(CachedTexture& tex) noexcept;

    ID3D11Device* device_{nullptr};
    ID3D11DeviceContext* context_{nullptr};
    ID3D11SamplerState* aniso_sampler_{nullptr};
    std::thread::id render_thread_id_{};
    std::unordered_map<std::string, CachedTexture> cache_;
    std::unordered_set<std::string> failed_files_;
    CachedTexture video_tex_{};
};

} // namespace desktop::ui
