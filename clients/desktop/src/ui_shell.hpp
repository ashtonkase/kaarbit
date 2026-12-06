#pragma once

#include "desktop/desktop_controller.hpp"
#include "desktop/equalizer.hpp"
#include "desktop/playback_queue.hpp"
#include "desktop/subtitles.hpp"
#include "dx11_textures.hpp"

#include <Windows.h>
#include <d3d11.h>
#include <imgui.h>
#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace desktop::ui {

enum class ActiveTab {
    Discover = 0,
    Series = 1,
    MyLibrary = 2,
    PublishPack = 3,
    ManageSeries = 4,
    Payouts = 5,
    Relay = 6,
    Inspector = 7
};

enum class BuyerMediaFilter {
    All = 0,
    Music = 1,
    Movies = 2
};

enum class DiscoveryShelf {
    Trending = 0,
    TopRated = 1,
    NewDrops = 2,
    Series = 3,
    All = 4
};

struct UiFonts {
    ImFont* body{nullptr};
    ImFont* header{nullptr};
    ImFont* brand{nullptr};
    ImFont* title{nullptr};
    ImFont* caption{nullptr};
};

struct UiState {
    ActiveTab active_tab{ActiveTab::Discover};
    Dx11TextureManager textures;
    TextureInfo brand_icon_info{};
    UiFonts fonts{};
    float dpi_scale{1.0F};

    // Connection settings & Config modal buffers
    std::array<char, 256> server_url_buf{};
    std::array<char, 256> quick_server_url_buf{};
    std::array<char, 64> user_handle_buf{};
    std::array<char, 64> user_id_buf{};
    std::array<char, 512> storage_dir_buf{};
    std::array<char, 512> download_dir_buf{};
    std::array<char, 128> dev_paddle_secret_buf{};
    std::array<char, 128> paystack_email_buf{};
    int paystack_tier_idx{1};
    bool show_settings_popup{false};
    bool open_config_modal{false};
    std::string settings_feedback;
    bool settings_feedback_error{false};
    float copy_id_feedback_timer{0.0F};
    float copy_server_url_timer{0.0F};
    float copy_share_url_timer{0.0F};
    std::string last_copied_share_id;

    // Creator Studio (Seller) form buffers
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
    std::vector<std::string> creator_tags;
    std::array<char, 64> custom_tag_buf{};
    int creator_preview_track_idx{0};
    std::string creator_selected_series_id;
    int creator_episode_number{1};
    std::string seller_feedback;
    bool seller_feedback_error{false};
    std::string last_published_pack_id;
    std::string last_published_pack_title;

    // Manage Series form & Series view filter
    std::array<char, 128> series_title_buf{};
    std::array<char, 512> series_desc_buf{};
    std::array<char, 512> series_cover_path_buf{};
    int series_media_type_idx{0}; // 0 = MUSIC, 1 = MOVIE, 2 = MIXED
    int series_filter_idx{0};     // 0 = All, 1 = Following, 2 = Music, 3 = Movies
    std::string series_feedback;
    bool series_feedback_error{false};

    // Slide-over Detail Drawer & Top-Bar Notification Bell
    bool inspector_open{false};
    std::string inspector_store_id;
    std::string inspector_pack_id;
    std::string inspector_series_id;
    int inspector_preview_track_idx{-1};
    bool open_notifications_popup{false};

    // Storefront filter, discovery shelf, tag filters, search & detail view
    BuyerMediaFilter buyer_filter{BuyerMediaFilter::All};
    DiscoveryShelf discovery_shelf{DiscoveryShelf::Trending};
    std::vector<std::string> active_tag_filters;
    bool trusted_only{false};
    std::array<char, 128> buyer_search_buf{};
    std::string selected_detail_store_id;
    std::string selected_detail_pack_id;
    std::string pending_preview_pack_id;
    std::string pending_preview_parent_pack_id;
    std::string pending_preview_title;
    std::string pending_preview_artist;
    bool pending_preview_is_video{false};
    std::string active_music_preview_pack_id;
    std::string active_music_preview_trailer_id;
    bool mount_was_active{false};
    std::string buyer_feedback;
    bool buyer_feedback_error{false};
    bool dismiss_completed_pull_bar{false};
    std::string last_pull_pack_seen;

    // My Library state
    std::string selected_library_pack_id; // empty = All Tracks
    std::array<char, 128> library_search_buf{};
    std::string library_feedback;
    bool library_feedback_error{false};
    bool library_view_trash{false};
    bool show_library_delete_modal{false};
    std::string delete_modal_pack_id;
    std::string delete_modal_pack_title;
    bool delete_modal_is_creator{false};
    bool delete_modal_has_local_cache{false};
    bool delete_modal_remove_local_files{false};

    // Now-Playing metadata for persistent bottom bar
    std::string now_playing_pack_id;
    std::string now_playing_pack_title;
    std::string now_playing_artist;
    bool now_playing_is_video{false};

    // Embedded Video Player UI state
    bool video_pane_open{false};
    bool video_fullscreen{false};
    bool video_theater_mode{false};
    struct SavedWindowPlacement {
        bool valid{false};
        DWORD style{0};
        DWORD ex_style{0};
        RECT rect{};
        bool was_maximized{false};
    } saved_window{};
    ImVec2 video_last_mouse_pos{-1.0F, -1.0F};
    std::chrono::steady_clock::time_point video_hud_last_activity{};
    float video_hud_alpha{1.0F};
    SubtitleTrack active_subtitles;
    std::vector<std::filesystem::path> folder_subtitles;
    bool subtitles_enabled{true};
    int subtitle_font_size_idx{1}; // 0 = Small, 1 = Medium, 2 = Large
    std::string subtitle_feedback;
    std::uint64_t video_frame_serial{0};
    int video_tex_w{0};
    int video_tex_h{0};
    int video_tex_pitch{0};
    std::vector<std::uint8_t> video_rgba_scratch;
    std::string video_error_banner;

    // Audio Queue & 5-Band Equalizer UI state
    PlaybackQueue audio_queue;
    bool audio_auto_advance_armed{false};
    bool show_queue_drawer{false};
    bool show_eq_drawer{false};
    EqualizerSettings eq_ui_settings{};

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

    // Rate Seller modal state
    bool show_rate_modal{false};
    std::string rate_receipt_id;
    std::string rate_pack_title;
    int rate_stars{5};
    std::array<char, 512> rate_comment_buf{};
    std::string rate_feedback;
    bool rate_feedback_error{false};

    // Report Abuse modal state
    bool show_report_modal{false};
    std::string report_target_user_id;
    std::string report_pack_id;
    std::string report_receipt_id;
    std::string report_pack_title;
    int report_category_idx{0};
    std::array<char, 512> report_details_buf{};
    std::string report_feedback;
    bool report_feedback_error{false};
};

void apply_kaarbit_dark_theme(float dpi_scale = 1.0F);
void load_kaarbit_fonts(float dpi_scale, UiFonts& out_fonts);
void init_ui_state(
    UiState& state,
    const DesktopController& controller,
    ID3D11Device* device,
    ID3D11DeviceContext* context);
void shutdown_ui_state(UiState& state);
void render_ui_frame(HWND hwnd, DesktopController& controller, UiState& state);

} // namespace desktop::ui
