#include "dx11_textures.hpp"

#include "desktop/image_utils.hpp"

#include <cstring>

namespace desktop::ui {

Dx11TextureManager::~Dx11TextureManager() {
    shutdown();
}

void Dx11TextureManager::init(ID3D11Device* device, ID3D11DeviceContext* context) {
    shutdown();
    device_ = device;
    context_ = context;
    render_thread_id_ = std::this_thread::get_id();
}

bool Dx11TextureManager::is_render_thread() const noexcept {
    return render_thread_id_ != std::thread::id{} &&
           std::this_thread::get_id() == render_thread_id_;
}

void Dx11TextureManager::shutdown() {
    if (render_thread_id_ != std::thread::id{} && !is_render_thread()) {
        return;
    }
    for (auto& [k, tex] : cache_) {
        (void)k;
        release_texture(tex);
    }
    cache_.clear();
    failed_files_.clear();
    release_texture(video_tex_);
    device_ = nullptr;
    context_ = nullptr;
    render_thread_id_ = std::thread::id{};
}

void Dx11TextureManager::release_texture(CachedTexture& tex) noexcept {
    if (tex.srv) {
        tex.srv->Release();
        tex.srv = nullptr;
    }
    if (tex.texture) {
        tex.texture->Release();
        tex.texture = nullptr;
    }
    tex.width = 0;
    tex.height = 0;
    tex.source_hash = 0;
}

bool Dx11TextureManager::create_static_texture(
    const std::uint8_t* rgba,
    int width,
    int height,
    CachedTexture& out_tex) {
    if (!is_render_thread() || !device_ || !rgba || width <= 0 || height <= 0 ||
        width > 16384 || height > 16384) {
        return false;
    }

    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = static_cast<UINT>(width);
    desc.Height = static_cast<UINT>(height);
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA init_data{};
    init_data.pSysMem = rgba;
    init_data.SysMemPitch = static_cast<UINT>(width) * 4U;

    ID3D11Texture2D* texture = nullptr;
    if (FAILED(device_->CreateTexture2D(&desc, &init_data, &texture)) || !texture) {
        return false;
    }

    D3D11_SHADER_RESOURCE_VIEW_DESC srv_desc{};
    srv_desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    srv_desc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    srv_desc.Texture2D.MipLevels = 1;

    ID3D11ShaderResourceView* srv = nullptr;
    if (FAILED(device_->CreateShaderResourceView(texture, &srv_desc, &srv)) || !srv) {
        texture->Release();
        return false;
    }

    out_tex.texture = texture;
    out_tex.srv = srv;
    out_tex.width = width;
    out_tex.height = height;
    return true;
}

ImTextureID Dx11TextureManager::get_or_load_b64(const std::string& cache_key, std::string_view b64) {
    if (!is_render_thread() || !device_ || cache_key.empty() || b64.empty()) {
        return 0;
    }

    const std::size_t h = std::hash<std::string_view>{}(b64);
    const auto it = cache_.find(cache_key);
    if (it != cache_.end()) {
        if (it->second.source_hash == h && it->second.srv) {
            return reinterpret_cast<ImTextureID>(it->second.srv);
        }
        release_texture(it->second);
    }

    std::vector<std::uint8_t> rgba;
    int w = 0;
    int h_px = 0;
    if (!decode_image_b64_to_rgba(b64, rgba, w, h_px)) {
        return 0;
    }

    CachedTexture tex{};
    if (!create_static_texture(rgba.data(), w, h_px, tex)) {
        return 0;
    }
    tex.source_hash = h;
    cache_[cache_key] = tex;
    return reinterpret_cast<ImTextureID>(tex.srv);
}

ImTextureID Dx11TextureManager::get_or_load_file(const std::filesystem::path& image_path) {
    if (!is_render_thread() || !device_ || image_path.empty()) {
        return 0;
    }
    const std::string key = "file:" + image_path.string();
    const auto it = cache_.find(key);
    if (it != cache_.end() && it->second.srv) {
        return reinterpret_cast<ImTextureID>(it->second.srv);
    }
    if (failed_files_.contains(key)) {
        return 0;
    }

    std::vector<std::uint8_t> rgba;
    int w = 0;
    int h_px = 0;
    if (!decode_image_file_to_rgba(image_path, rgba, w, h_px)) {
        if (failed_files_.size() > 256U) {
            failed_files_.clear();
        }
        failed_files_.insert(key);
        return 0;
    }

    CachedTexture tex{};
    if (!create_static_texture(rgba.data(), w, h_px, tex)) {
        return 0;
    }
    cache_[key] = tex;
    return reinterpret_cast<ImTextureID>(tex.srv);
}

ImTextureID Dx11TextureManager::update_video_frame(
    const std::vector<std::uint8_t>& rgba,
    int width,
    int height) {
    if (!is_render_thread() || !device_ || !context_ || rgba.empty() ||
        width <= 0 || height <= 0 || width > 16384 || height > 16384) {
        return current_video_texture();
    }

    const std::uint64_t expected_bytes64 =
        static_cast<std::uint64_t>(width) * static_cast<std::uint64_t>(height) * 4ULL;
    if (rgba.size() < expected_bytes64) {
        return current_video_texture();
    }

    if (!video_tex_.texture || video_tex_.width != width || video_tex_.height != height) {
        release_texture(video_tex_);

        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = static_cast<UINT>(width);
        desc.Height = static_cast<UINT>(height);
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_DYNAMIC;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;

        if (FAILED(device_->CreateTexture2D(&desc, nullptr, &video_tex_.texture)) || !video_tex_.texture) {
            release_texture(video_tex_);
            return 0;
        }

        D3D11_SHADER_RESOURCE_VIEW_DESC srv_desc{};
        srv_desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        srv_desc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        srv_desc.Texture2D.MipLevels = 1;

        if (FAILED(device_->CreateShaderResourceView(video_tex_.texture, &srv_desc, &video_tex_.srv)) || !video_tex_.srv) {
            release_texture(video_tex_);
            return 0;
        }
        video_tex_.width = width;
        video_tex_.height = height;
    }

    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (SUCCEEDED(context_->Map(video_tex_.texture, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
        const std::size_t src_row_bytes = static_cast<std::size_t>(width) * 4U;
        if (mapped.pData != nullptr && mapped.RowPitch >= src_row_bytes) {
            auto* dst = static_cast<std::uint8_t*>(mapped.pData);
            const std::uint8_t* src = rgba.data();
            for (int y = 0; y < height; ++y) {
                std::memcpy(
                    dst + static_cast<std::size_t>(y) * mapped.RowPitch,
                    src + static_cast<std::size_t>(y) * src_row_bytes,
                    src_row_bytes);
            }
        }
        context_->Unmap(video_tex_.texture, 0);
    }

    return reinterpret_cast<ImTextureID>(video_tex_.srv);
}

void Dx11TextureManager::clear_video_texture() {
    if (!is_render_thread()) {
        return;
    }
    release_texture(video_tex_);
}

ImTextureID Dx11TextureManager::current_video_texture() const noexcept {
    return video_tex_.srv ? reinterpret_cast<ImTextureID>(video_tex_.srv) : 0;
}

} // namespace desktop::ui
