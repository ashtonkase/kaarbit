#pragma once

#include "desktop/desktop_controller.hpp"
#include "dx11_textures.hpp"

#include <Windows.h>
#include <d3d11.h>
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace desktop::ui {

enum class ActiveTab {
    Seller = 0,
    Buyer = 1,
    SalesInvoices = 2,
    Relay = 3,
    Inspector = 4
};

enum class BuyerMediaFilter {
    All = 0,
    Music = 1,
    Movies = 2
};

struct UiState {
    ActiveTab active_tab{ActiveTab::Buyer};
    Dx11TextureManager textures;

    // Connection settings buffer
    std::array<char, 256> server_url_buf{};
    std::array<char, 64> user_handle_buf{};
    std::array<char, 64> user_id_buf{};
    std::array<char, 512> storage_dir_buf{};
    std::array<char, 128> dev_paddle_secret_buf{};
    bool show_settings_popup{false};
    float copy_id_feedback_timer{0.0F};

    // Seller form buffers
    std::array<char, 64> pack_id_buf{};
    std::array<char, 512> folder_path_buf{};
    std::array<char, 128> title_buf{};
    std::array<char, 128> artist_buf{};
    float price_usd{10.00F};
    std::array<char, 256> desc_buf{};
    int media_type_idx{0}; // 0 = MUSIC, 1 = MOVIE
    std::array<char, 512> cover_art_path_buf{};
    std::array<char, 512> trailer_path_buf{};
    std::vector<PackMediaFile> scanned_folder_preview;
    std::string seller_feedback;
    bool seller_feedback_error{false};

    // Buyer filter, search & feedback
    BuyerMediaFilter buyer_filter{BuyerMediaFilter::All};
    std::array<char, 128> buyer_search_buf{};
    std::string buyer_feedback;
    bool buyer_feedback_error{false};

    // Embedded Video Player UI state
    bool video_pane_open{false};
    std::uint64_t video_frame_serial{0};
    int video_tex_w{0};
    int video_tex_h{0};
    std::vector<std::uint8_t> video_rgba_scratch;

    // Sales & Invoices feedback
    std::string ledger_feedback;
    bool ledger_feedback_error{false};

    // Relay controls
    bool relay_enabled{false};
    int relay_max_kbps{2000};
    int relay_max_cache_gb{5};
    std::string relay_feedback;
    bool relay_feedback_error{false};

    // Watermark inspector
    std::array<char, 512> inspect_wav_buf{};
    WatermarkCheckResult last_watermark{};
};

void apply_kaarbit_dark_theme();
void init_ui_state(
    UiState& state,
    const DesktopController& controller,
    ID3D11Device* device,
    ID3D11DeviceContext* context);
void shutdown_ui_state(UiState& state);
void render_ui_frame(HWND hwnd, DesktopController& controller, UiState& state);

} // namespace desktop::ui
