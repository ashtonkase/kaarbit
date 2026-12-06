#include "dx11_textures.hpp"

#include "desktop/image_utils.hpp"

#include <imgui_impl_dx11.h>

#include <cstdio>
#include <cstring>
#include <iostream>

namespace desktop::ui {

namespace {

std::string path_to_utf8(const std::filesystem::path& p) {
    const std::u8string u8 = p.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

std::string format_dx11_error(const std::string& detail) {
    std::string msg = "[dx11_upload] " + detail;
    std::cerr << "[Dx11TextureManager] " << msg << '\n';
    return msg;
}

std::string format_hresult_hex(HRESULT hr) {
    char buf[16]{};
    std::snprintf(buf, sizeof(buf), "0x%08X", static_cast<unsigned int>(hr));
    return std::string(buf);
}

void bind_anisotropic_sampler_callback(const ImDrawList* /*parent_list*/, const ImDrawCmd* cmd) {
    ImGui_ImplDX11_RenderState* render_state = ImGui_ImplDX11_GetRenderState();
    if (render_state == nullptr || render_state->DeviceContext == nullptr || cmd == nullptr) {
        return;
    }
    auto* sampler = static_cast<ID3D11SamplerState*>(cmd->UserCallbackData);
    if (sampler != nullptr) {
        render_state->DeviceContext->PSSetSamplers(0, 1, &sampler);
    }
}

} // namespace

Dx11TextureManager::~Dx11TextureManager() {
    shutdown();
}

void Dx11TextureManager::init(ID3D11Device* device, ID3D11DeviceContext* context) {
    shutdown();
    device_ = device;
    context_ = context;
    render_thread_id_ = std::this_thread::get_id();
    if (device_ != nullptr) {
        D3D11_SAMPLER_DESC sampler_desc{};
        sampler_desc.Filter = D3D11_FILTER_ANISOTROPIC;
        sampler_desc.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
        sampler_desc.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
        sampler_desc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sampler_desc.MipLODBias = 0.0F;
        sampler_desc.MaxAnisotropy = 8;
        sampler_desc.ComparisonFunc = D3D11_COMPARISON_NEVER;
        sampler_desc.MinLOD = 0.0F;
        sampler_desc.MaxLOD = D3D11_FLOAT32_MAX;
        (void)device_->CreateSamplerState(&sampler_desc, &aniso_sampler_);
    }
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
    if (aniso_sampler_ != nullptr) {
        aniso_sampler_->Release();
        aniso_sampler_ = nullptr;
    }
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
    if (!is_render_thread() || !device_ || !context_ || !rgba || width <= 0 || height <= 0 ||
        width > 16384 || height > 16384) {
        return false;
    }

    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = static_cast<UINT>(width);
    desc.Height = static_cast<UINT>(height);
    desc.MipLevels = 0;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.SampleDesc.Quality = 0;
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    desc.CPUAccessFlags = 0;
    desc.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;

    ID3D11Texture2D* texture = nullptr;
    if (FAILED(device_->CreateTexture2D(&desc, nullptr, &texture)) || !texture) {
        return false;
    }

    context_->UpdateSubresource(
        texture,
        0,
        nullptr,
        rgba,
        static_cast<UINT>(width) * 4U,
        0);

    D3D11_SHADER_RESOURCE_VIEW_DESC srv_desc{};
    srv_desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    srv_desc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    srv_desc.Texture2D.MostDetailedMip = 0;
    srv_desc.Texture2D.MipLevels = static_cast<UINT>(-1);

    ID3D11ShaderResourceView* srv = nullptr;
    if (FAILED(device_->CreateShaderResourceView(texture, &srv_desc, &srv)) || !srv) {
        texture->Release();
        return false;
    }

    context_->GenerateMips(srv);

    out_tex.texture = texture;
    out_tex.srv = srv;
    out_tex.width = width;
    out_tex.height = height;
    return true;
}

TextureInfo Dx11TextureManager::get_or_load_b64_info(const std::string& cache_key, std::string_view b64) {
    if (!is_render_thread() || !device_ || cache_key.empty() || b64.empty()) {
        return {};
    }

    const std::size_t h = std::hash<std::string_view>{}(b64);
    const auto it = cache_.find(cache_key);
    if (it != cache_.end()) {
        if (it->second.source_hash == h && it->second.srv) {
            return TextureInfo{
                .id = reinterpret_cast<ImTextureID>(it->second.srv),
                .width = it->second.width,
                .height = it->second.height,
                .sampler = aniso_sampler_,
            };
        }
        release_texture(it->second);
    }

    std::vector<std::uint8_t> rgba;
    int w = 0;
    int h_px = 0;
    if (!decode_image_b64_to_rgba(b64, rgba, w, h_px)) {
        return {};
    }

    CachedTexture tex{};
    if (!create_static_texture(rgba.data(), w, h_px, tex)) {
        return {};
    }
    tex.source_hash = h;
    cache_[cache_key] = tex;
    return TextureInfo{
        .id = reinterpret_cast<ImTextureID>(tex.srv),
        .width = tex.width,
        .height = tex.height,
        .sampler = aniso_sampler_,
    };
}

TextureInfo Dx11TextureManager::get_or_load_file_info(const std::filesystem::path& image_path) {
    if (!is_render_thread() || !device_ || image_path.empty()) {
        return {};
    }
    const std::string key = "file:" + path_to_utf8(image_path);
    const auto it = cache_.find(key);
    if (it != cache_.end() && it->second.srv) {
        return TextureInfo{
            .id = reinterpret_cast<ImTextureID>(it->second.srv),
            .width = it->second.width,
            .height = it->second.height,
            .sampler = aniso_sampler_,
        };
    }
    if (failed_files_.contains(key)) {
        return {};
    }

    std::vector<std::uint8_t> rgba;
    int w = 0;
    int h_px = 0;
    if (!decode_image_file_to_rgba(image_path, rgba, w, h_px)) {
        if (failed_files_.size() > 256U) {
            failed_files_.clear();
        }
        failed_files_.insert(key);
        return {};
    }

    CachedTexture tex{};
    if (!create_static_texture(rgba.data(), w, h_px, tex)) {
        return {};
    }
    cache_[key] = tex;
    return TextureInfo{
        .id = reinterpret_cast<ImTextureID>(tex.srv),
        .width = tex.width,
        .height = tex.height,
        .sampler = aniso_sampler_,
    };
}

ImTextureID Dx11TextureManager::get_or_load_b64(const std::string& cache_key, std::string_view b64) {
    return get_or_load_b64_info(cache_key, b64).id;
}

ImTextureID Dx11TextureManager::get_or_load_file(const std::filesystem::path& image_path) {
    return get_or_load_file_info(image_path).id;
}

ImTextureID Dx11TextureManager::update_video_frame(
    const std::vector<std::uint8_t>& rgba,
    int width,
    int height,
    int src_row_pitch,
    std::string* out_error) {
    if (out_error != nullptr) {
        out_error->clear();
    }
    if (!is_render_thread() || !device_ || !context_) {
        if (out_error != nullptr) {
            *out_error = format_dx11_error("DX11 device/context not initialized on render thread");
        }
        return current_video_texture();
    }
    if (rgba.empty() || width <= 0 || height <= 0 || width > 16384 || height > 16384) {
        if (out_error != nullptr) {
            *out_error = format_dx11_error(
                "Invalid video frame dimensions for upload: " +
                std::to_string(width) + "x" + std::to_string(height));
        }
        return current_video_texture();
    }

    const int effective_pitch = (src_row_pitch > 0) ? src_row_pitch : (width * 4);
    if (effective_pitch < width * 4) {
        if (out_error != nullptr) {
            *out_error = format_dx11_error(
                "Invalid row pitch " + std::to_string(effective_pitch) +
                " for width " + std::to_string(width));
        }
        return current_video_texture();
    }

    const std::uint64_t min_required_bytes =
        static_cast<std::uint64_t>(effective_pitch) * static_cast<std::uint64_t>(height - 1) +
        static_cast<std::uint64_t>(width) * 4ULL;
    if (rgba.size() < min_required_bytes) {
        if (out_error != nullptr) {
            *out_error = format_dx11_error(
                "RGBA buffer too small (" + std::to_string(rgba.size()) +
                " < " + std::to_string(min_required_bytes) + ") for " +
                std::to_string(width) + "x" + std::to_string(height) +
                " pitch=" + std::to_string(effective_pitch));
        }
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
        desc.Usage = D3D11_USAGE_DEFAULT;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        desc.CPUAccessFlags = 0;

        D3D11_SUBRESOURCE_DATA init_data{};
        init_data.pSysMem = rgba.data();
        init_data.SysMemPitch = static_cast<UINT>(effective_pitch);
        init_data.SysMemSlicePitch = 0;

        const HRESULT tex_hr = device_->CreateTexture2D(&desc, &init_data, &video_tex_.texture);
        if (FAILED(tex_hr) || !video_tex_.texture) {
            if (out_error != nullptr) {
                *out_error = format_dx11_error(
                    "CreateTexture2D failed (" + format_hresult_hex(tex_hr) + ") for " +
                    std::to_string(width) + "x" + std::to_string(height) +
                    " SysMemPitch=" + std::to_string(effective_pitch));
            }
            release_texture(video_tex_);
            return 0;
        }

        D3D11_SHADER_RESOURCE_VIEW_DESC srv_desc{};
        srv_desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        srv_desc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        srv_desc.Texture2D.MipLevels = 1;

        const HRESULT srv_hr = device_->CreateShaderResourceView(video_tex_.texture, &srv_desc, &video_tex_.srv);
        if (FAILED(srv_hr) || !video_tex_.srv) {
            if (out_error != nullptr) {
                *out_error = format_dx11_error(
                    "CreateShaderResourceView failed (" + format_hresult_hex(srv_hr) + ") for " +
                    std::to_string(width) + "x" + std::to_string(height));
            }
            release_texture(video_tex_);
            return 0;
        }
        video_tex_.width = width;
        video_tex_.height = height;
        return reinterpret_cast<ImTextureID>(video_tex_.srv);
    }

    context_->UpdateSubresource(
        video_tex_.texture,
        0,
        nullptr,
        rgba.data(),
        static_cast<UINT>(effective_pitch),
        0);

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

ID3D11SamplerState* Dx11TextureManager::anisotropic_sampler() const noexcept {
    return aniso_sampler_;
}

void Dx11TextureManager::push_anisotropic_sampler(ImDrawList* draw_list, ID3D11SamplerState* sampler) {
    if (draw_list != nullptr && sampler != nullptr) {
        draw_list->AddCallback(bind_anisotropic_sampler_callback, sampler);
    }
}

void Dx11TextureManager::pop_anisotropic_sampler(ImDrawList* draw_list) {
    if (draw_list == nullptr) {
        return;
    }
    ImGuiPlatformIO& pio = ImGui::GetPlatformIO();
    ImDrawCallback restore_cb = pio.DrawCallback_SetSamplerLinear
        ? pio.DrawCallback_SetSamplerLinear
        : pio.DrawCallback_ResetRenderState;
    if (restore_cb != nullptr) {
        draw_list->AddCallback(restore_cb, nullptr);
    }
}

} // namespace desktop::ui
