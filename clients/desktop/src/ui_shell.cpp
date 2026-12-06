#include "ui_shell.hpp"

#include "ui_icons.hpp"
#include "win_dialogs.hpp"

#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <string_view>

namespace desktop::ui {

namespace {

constexpr ImU32 kColGreen = IM_COL32(34, 197, 94, 255);
constexpr ImU32 kColRed = IM_COL32(239, 68, 68, 255);
constexpr ImU32 kColBlue = IM_COL32(59, 130, 246, 255);
constexpr ImU32 kColAmber = IM_COL32(245, 158, 11, 255);
constexpr ImU32 kColPurple = IM_COL32(168, 85, 247, 255);
constexpr ImU32 kColMuted = IM_COL32(148, 163, 184, 255);
constexpr ImU32 kColWhite = IM_COL32(241, 245, 249, 255);

constexpr ImVec4 kVecGreen(0.133F, 0.773F, 0.369F, 1.0F);
constexpr ImVec4 kVecRed(0.937F, 0.267F, 0.267F, 1.0F);
constexpr ImVec4 kVecBlue(0.231F, 0.510F, 0.965F, 1.0F);
constexpr ImVec4 kVecAmber(0.961F, 0.620F, 0.043F, 1.0F);
constexpr ImVec4 kVecPurple(0.659F, 0.333F, 0.969F, 1.0F);
constexpr ImVec4 kVecMuted(0.580F, 0.639F, 0.722F, 1.0F);
constexpr ImVec4 kVecText(0.945F, 0.961F, 0.976F, 1.0F);

struct ScopedFont {
    bool pushed{false};
    explicit ScopedFont(ImFont* font) {
        if (font != nullptr) {
            ImGui::PushFont(font);
            pushed = true;
        }
    }
    ~ScopedFont() {
        if (pushed) {
            ImGui::PopFont();
        }
    }
    ScopedFont(const ScopedFont&) = delete;
    ScopedFont& operator=(const ScopedFont&) = delete;
};

void copy_to_buf(char* dst, std::size_t dst_size, std::string_view src) {
    if (dst_size == 0U) {
        return;
    }
    const std::size_t n = std::min(dst_size - 1U, src.size());
    if (n > 0U) {
        std::memcpy(dst, src.data(), n);
    }
    dst[n] = '\0';
}

std::string format_mm_ss(float seconds) {
    const int total = std::max(0, static_cast<int>(seconds));
    const int hours = total / 3600;
    const int mins = (total % 3600) / 60;
    const int secs = total % 60;
    char buf[24]{};
    if (hours > 0) {
        std::snprintf(buf, sizeof(buf), "%d:%02d:%02d", hours, mins, secs);
    } else {
        std::snprintf(buf, sizeof(buf), "%02d:%02d", mins, secs);
    }
    return std::string(buf);
}

std::string format_bytes_human(std::uint64_t bytes) {
    char buf[32]{};
    if (bytes >= 1024ULL * 1024ULL) {
        const double mb = static_cast<double>(bytes) / (1024.0 * 1024.0);
        std::snprintf(buf, sizeof(buf), "%.2f MiB", mb);
    } else if (bytes >= 1024ULL) {
        const double kb = static_cast<double>(bytes) / 1024.0;
        std::snprintf(buf, sizeof(buf), "%.1f KiB", kb);
    } else {
        std::snprintf(buf, sizeof(buf), "%llu B", static_cast<unsigned long long>(bytes));
    }
    return std::string(buf);
}

std::string short_uuid(const std::string& id) {
    return id.size() <= 10U ? id : (id.substr(0, 8U) + "...");
}

bool icontains(std::string_view haystack, std::string_view needle) noexcept {
    if (needle.empty()) {
        return true;
    }
    if (haystack.size() < needle.size()) {
        return false;
    }
    const auto it = std::search(
        haystack.begin(), haystack.end(),
        needle.begin(), needle.end(),
        [](char a, char b) {
            return std::tolower(static_cast<unsigned char>(a)) ==
                   std::tolower(static_cast<unsigned char>(b));
        });
    return it != haystack.end();
}

bool iequals_str(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

bool contains_tag_ci(const std::vector<std::string>& tags, std::string_view target) noexcept {
    for (const auto& t : tags) {
        if (iequals_str(t, target)) {
            return true;
        }
    }
    return false;
}

void toggle_tag_filter(std::vector<std::string>& active_filters, std::string_view tag) {
    for (auto it = active_filters.begin(); it != active_filters.end(); ++it) {
        if (iequals_str(*it, tag)) {
            active_filters.erase(it);
            return;
        }
    }
    active_filters.emplace_back(tag);
}

void draw_presence_badge(bool online, std::string_view role, ImFont* small_font) {
    ScopedFont f(small_font);
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const float h = ImGui::GetTextLineHeight();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImU32 dot_col = online ? kColGreen : kColMuted;
    icons::draw_status_dot(dl, ImVec2(pos.x + 6.0F, pos.y + h * 0.5F), 4.0F, dot_col);
    ImGui::Dummy(ImVec2(14.0F, h));
    ImGui::SameLine(0.0F, 3.0F);
    if (online) {
        const char* lbl = (role == "relay") ? "Relay Online" : "Online";
        ImGui::TextColored(kVecGreen, "%s", lbl);
    } else {
        ImGui::TextColored(kVecMuted, "Offline");
    }
}

void set_redownload_tooltip(const OwnedPackStatus& own) {
    if (!ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        return;
    }
    if (!own.seeder_online) {
        if (own.remaining_free_downloads > 0) {
            ImGui::SetTooltip(
                "Store / Relay is currently offline.\n"
                "Re-download fee: FREE (%d free left; 10%% micro-fee after 3 downloads).",
                own.remaining_free_downloads);
        } else {
            ImGui::SetTooltip(
                "Store / Relay is currently offline.\n"
                "Re-download micro-fee: %s (10%%).",
                format_usd_cents(own.next_redownload_fee_cents).c_str());
        }
    } else {
        if (own.remaining_free_downloads > 0) {
            ImGui::SetTooltip(
                "Re-download from online %s.\n"
                "Fee: FREE (%d free re-download%s remaining; 10%% micro-fee after 3).",
                own.seeder_role == "relay" ? "Relay" : "Store",
                own.remaining_free_downloads,
                own.remaining_free_downloads == 1 ? "" : "s");
        } else {
            ImGui::SetTooltip(
                "Re-download from online %s.\n"
                "Re-download micro-fee: %s (10%% of original price).",
                own.seeder_role == "relay" ? "Relay" : "Store",
                format_usd_cents(own.next_redownload_fee_cents).c_str());
        }
    }
}

ImVec4 reputation_tag_color(std::string_view tag) noexcept {
    if (tag == "Trusted") {
        return kVecGreen;
    }
    if (tag == "Caution") {
        return kVecAmber;
    }
    if (tag == "Suspended") {
        return kVecRed;
    }
    return kVecBlue;
}

void draw_reputation_pill(std::string_view tag, ImFont* small_font) {
    const std::string label = tag.empty() ? std::string("New Seller") : std::string(tag);
    const ImVec4 col = reputation_tag_color(label);
    ScopedFont f(small_font);
    const ImVec2 txt_sz = ImGui::CalcTextSize(label.c_str());
    const float pad_x = 9.0F;
    const float pad_y = 3.0F;
    const ImVec2 pill_sz(txt_sz.x + pad_x * 2.0F, txt_sz.y + pad_y * 2.0F);
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImU32 bg_col = ImGui::GetColorU32(ImVec4(col.x, col.y, col.z, 0.16F));
    const ImU32 border_col = ImGui::GetColorU32(ImVec4(col.x, col.y, col.z, 0.65F));
    const ImU32 text_col = ImGui::GetColorU32(col);
    dl->AddRectFilled(pos, ImVec2(pos.x + pill_sz.x, pos.y + pill_sz.y), bg_col, pill_sz.y * 0.5F);
    dl->AddRect(pos, ImVec2(pos.x + pill_sz.x, pos.y + pill_sz.y), border_col, pill_sz.y * 0.5F, 0, 1.0F);
    dl->AddText(ImVec2(pos.x + pad_x, pos.y + pad_y), text_col, label.c_str());
    ImGui::Dummy(pill_sz);
}

void draw_star_rating_badge(double avg_rating, std::int32_t rating_count, ImFont* small_font) {
    ScopedFont f(small_font);
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const float h = ImGui::GetTextLineHeight();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const bool has_ratings = rating_count > 0;
    icons::draw_star_icon(
        dl,
        ImVec2(pos.x + 7.0F, pos.y + h * 0.5F),
        6.0F,
        has_ratings ? kColAmber : kColMuted,
        has_ratings);
    ImGui::Dummy(ImVec2(16.0F, h));
    ImGui::SameLine(0.0F, 4.0F);
    if (has_ratings) {
        ImGui::TextColored(kVecAmber, "%.1f (%d)", avg_rating, rating_count);
    } else {
        ImGui::TextColored(kVecMuted, "No ratings");
    }
}

void draw_cover_art_box(ImTextureID tex_id, float w, float h, bool is_movie, float rounding = 6.0F) {
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (tex_id != 0) {
        dl->AddImageRounded(tex_id, pos, ImVec2(pos.x + w, pos.y + h), ImVec2(0.0F, 0.0F), ImVec2(1.0F, 1.0F), IM_COL32_WHITE, rounding);
        dl->AddRect(pos, ImVec2(pos.x + w, pos.y + h), IM_COL32(255, 255, 255, 22), rounding, 0, 1.0F);
        ImGui::Dummy(ImVec2(w, h));
        return;
    }
    const ImU32 bg = is_movie ? IM_COL32(38, 26, 56, 255) : IM_COL32(24, 38, 62, 255);
    const ImU32 border = is_movie ? IM_COL32(168, 85, 247, 130) : IM_COL32(59, 130, 246, 130);
    dl->AddRectFilled(pos, ImVec2(pos.x + w, pos.y + h), bg, rounding);
    dl->AddRect(pos, ImVec2(pos.x + w, pos.y + h), border, rounding, 0, 1.2F);
    const float icon_sz = std::min(w, h) * 0.42F;
    const ImVec2 icon_pos(pos.x + (w - icon_sz) * 0.5F, pos.y + (h - icon_sz) * 0.5F);
    if (is_movie) {
        icons::draw_movie_icon(dl, icon_pos, icon_sz, kColPurple);
    } else {
        icons::draw_music_icon(dl, icon_pos, icon_sz, kColBlue);
    }
    ImGui::Dummy(ImVec2(w, h));
}

std::string lookup_pack_cover_b64(const DesktopController& controller, const std::string& pack_id) {
    if (pack_id.empty()) {
        return {};
    }
    for (const auto& st : controller.online_stores()) {
        for (const auto& pk : st.packs) {
            if (pk.pack_id == pack_id && !pk.cover_art_b64.empty()) {
                return pk.cover_art_b64;
            }
        }
    }
    for (const auto& mp : controller.mounted_packs()) {
        if (mp.pack_id == pack_id && !mp.cover_art_b64.empty()) {
            return mp.cover_art_b64;
        }
    }
    return {};
}

std::filesystem::path find_brand_icon_path() {
    std::vector<std::filesystem::path> candidates;

    std::array<wchar_t, 1024> exe_buf{};
    const DWORD exe_len = GetModuleFileNameW(nullptr, exe_buf.data(), static_cast<DWORD>(exe_buf.size()));
    if (exe_len > 0U && exe_len < exe_buf.size()) {
        const std::filesystem::path exe_dir = std::filesystem::path(exe_buf.data()).parent_path();
        candidates.emplace_back(exe_dir / "assets" / "kaarbit-icon.png");
        candidates.emplace_back(exe_dir / "kaarbit-icon.png");
    }

    candidates.emplace_back("assets/kaarbit-icon.png");
    candidates.emplace_back("../assets/kaarbit-icon.png");
    candidates.emplace_back("../../assets/kaarbit-icon.png");
    candidates.emplace_back("../../../assets/kaarbit-icon.png");
#ifdef KAARBIT_SOURCE_DIR
    candidates.emplace_back(std::filesystem::path(KAARBIT_SOURCE_DIR) / "assets" / "kaarbit-icon.png");
#endif

    std::error_code ec;
    for (const auto& p : candidates) {
        if (std::filesystem::is_regular_file(p, ec)) {
            return p;
        }
    }
    return {};
}

void open_rate_modal(UiState& state, const std::string& receipt_id, const std::string& pack_title) {
    state.show_rate_modal = true;
    state.rate_receipt_id = receipt_id;
    state.rate_pack_title = pack_title;
    state.rate_stars = 5;
    state.rate_comment_buf.fill('\0');
    state.rate_feedback.clear();
    state.rate_feedback_error = false;
}

void open_report_modal(
    UiState& state,
    const std::string& target_user_id,
    const std::string& pack_id,
    const std::string& receipt_id,
    const std::string& pack_title) {
    state.show_report_modal = true;
    state.report_target_user_id = target_user_id;
    state.report_pack_id = pack_id;
    state.report_receipt_id = receipt_id;
    state.report_pack_title = pack_title;
    state.report_category_idx = 0;
    state.report_details_buf.fill('\0');
    state.report_feedback.clear();
    state.report_feedback_error = false;
}

void sync_ui_buffers_from_controller(UiState& state, const DesktopController& controller) {
    const DesktopConfig cfg = controller.config();
    const RelayStats rs = controller.relay_stats();
    copy_to_buf(state.server_url_buf.data(), state.server_url_buf.size(), cfg.server_http_url);
    copy_to_buf(state.user_handle_buf.data(), state.user_handle_buf.size(), cfg.user_handle);
    copy_to_buf(state.user_id_buf.data(), state.user_id_buf.size(), cfg.user_id);
    copy_to_buf(state.storage_dir_buf.data(), state.storage_dir_buf.size(), cfg.storage_dir.string());
    copy_to_buf(state.download_dir_buf.data(), state.download_dir_buf.size(), cfg.download_dir.string());
    copy_to_buf(state.dev_paddle_secret_buf.data(), state.dev_paddle_secret_buf.size(), cfg.dev_paddle_secret);
    copy_to_buf(state.paystack_email_buf.data(), state.paystack_email_buf.size(), cfg.paystack_email);
    state.relay_enabled = rs.enabled;
    state.relay_max_kbps = static_cast<int>(rs.max_upload_kbps > 0U ? rs.max_upload_kbps : 2000U);
    state.relay_max_cache_gb = static_cast<int>(rs.max_cache_gb > 0U ? rs.max_cache_gb : 5U);
    state.eq_ui_settings = controller.equalizer_settings();
}

void set_video_fullscreen(HWND hwnd, UiState& state, bool enable) {
    if (state.video_fullscreen == enable || hwnd == nullptr) {
        return;
    }
    if (enable) {
        state.saved_window.style = static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_STYLE));
        state.saved_window.ex_style = static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_EXSTYLE));
        state.saved_window.was_maximized = (IsZoomed(hwnd) != FALSE);
        WINDOWPLACEMENT wp{};
        wp.length = sizeof(WINDOWPLACEMENT);
        if (GetWindowPlacement(hwnd, &wp)) {
            state.saved_window.rect = wp.rcNormalPosition;
        } else {
            GetWindowRect(hwnd, &state.saved_window.rect);
        }
        state.saved_window.valid = true;

        HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{};
        mi.cbSize = sizeof(MONITORINFO);
        if (GetMonitorInfoW(mon, &mi)) {
            const DWORD fs_style = (state.saved_window.style & ~WS_OVERLAPPEDWINDOW) | WS_POPUP;
            SetWindowLongPtrW(hwnd, GWL_STYLE, static_cast<LONG_PTR>(fs_style));
            SetWindowPos(
                hwnd,
                HWND_TOP,
                mi.rcMonitor.left,
                mi.rcMonitor.top,
                mi.rcMonitor.right - mi.rcMonitor.left,
                mi.rcMonitor.bottom - mi.rcMonitor.top,
                SWP_NOOWNERZORDER | SWP_FRAMECHANGED | SWP_SHOWWINDOW);
        }
        state.video_fullscreen = true;
        state.video_hud_last_activity = std::chrono::steady_clock::now();
        state.video_hud_alpha = 1.0F;
    } else {
        if (state.saved_window.valid) {
            SetWindowLongPtrW(hwnd, GWL_STYLE, static_cast<LONG_PTR>(state.saved_window.style));
            SetWindowLongPtrW(hwnd, GWL_EXSTYLE, static_cast<LONG_PTR>(state.saved_window.ex_style));
            const RECT& r = state.saved_window.rect;
            SetWindowPos(
                hwnd,
                HWND_NOTOPMOST,
                r.left,
                r.top,
                r.right - r.left,
                r.bottom - r.top,
                SWP_NOOWNERZORDER | SWP_FRAMECHANGED | SWP_SHOWWINDOW);
            if (state.saved_window.was_maximized) {
                ShowWindow(hwnd, SW_MAXIMIZE);
            }
        }
        state.video_fullscreen = false;
        state.video_hud_last_activity = std::chrono::steady_clock::now();
        state.video_hud_alpha = 1.0F;
    }
}

bool start_audio_track(
    DesktopController& controller,
    UiState& state,
    const LibraryTrack& tr,
    std::string& out_error) {
    state.active_music_preview_pack_id.clear();
    state.active_music_preview_trailer_id.clear();
    controller.video_player().pause();
    if (!controller.audio_player().load_file(tr.full_path, out_error)) {
        return false;
    }
    controller.audio_player().set_preview_cap_seconds(0.0F);
    if (!controller.audio_player().play()) {
        out_error = "Failed to start audio playback";
        return false;
    }
    state.audio_auto_advance_armed = true;
    state.now_playing_pack_id = tr.pack_id;
    state.now_playing_pack_title = tr.pack_title.empty() ? short_uuid(tr.pack_id) : tr.pack_title;
    state.now_playing_artist = tr.artist;
    state.now_playing_is_video = false;
    return true;
}

void stop_active_music_preview(DesktopController& controller, UiState& state) {
    const bool had_active = !state.active_music_preview_pack_id.empty();
    state.active_music_preview_pack_id.clear();
    state.active_music_preview_trailer_id.clear();
    if (had_active) {
        controller.audio_player().stop();
        state.audio_auto_advance_armed = false;
    }
}

bool start_music_preview_from_file(
    DesktopController& controller,
    UiState& state,
    const std::string& pack_id,
    const std::string& trailer_pack_id,
    const std::string& title,
    const std::string& artist,
    const std::filesystem::path& preview_path,
    std::string& out_error) {
    controller.video_player().pause();
    if (!controller.audio_player().load_file(preview_path, out_error)) {
        return false;
    }
    controller.audio_player().set_preview_cap_seconds(30.0F);
    if (!controller.audio_player().play()) {
        out_error = "Failed to start 30s music preview";
        return false;
    }
    state.audio_auto_advance_armed = false;
    state.active_music_preview_pack_id = pack_id;
    state.active_music_preview_trailer_id = trailer_pack_id;
    state.now_playing_pack_id = pack_id;
    state.now_playing_pack_title = title.empty() ? "Music Preview (30s)" : (title + " (30s Preview)");
    state.now_playing_artist = artist;
    state.now_playing_is_video = false;
    return true;
}

void toggle_music_preview_for_pack(
    DesktopController& controller,
    UiState& state,
    const OnlineStoreEntry& st,
    const OnlinePackEntry& pk) {
    if (state.active_music_preview_pack_id == pk.pack_id) {
        stop_active_music_preview(controller, state);
        return;
    }

    stop_active_music_preview(controller, state);
    state.buyer_feedback.clear();
    state.buyer_feedback_error = false;

    const std::string artist_lbl = !pk.artist.empty() ? pk.artist : st.store_name;
    const std::filesystem::path cached =
        controller.find_local_preview_file(pk.pack_id, pk.trailer_pack_id, false);
    if (!cached.empty()) {
        std::string err;
        if (!start_music_preview_from_file(
                controller, state, pk.pack_id, pk.trailer_pack_id, pk.title, artist_lbl, cached, err)) {
            state.buyer_feedback_error = true;
            state.buyer_feedback = err;
            controller.push_toast("error", "Music Preview Error", err, 6.0F);
        }
        return;
    }

    if (pk.trailer_pack_id.empty()) {
        const std::string msg = "No 30s audio preview is available for this pack.";
        state.buyer_feedback_error = true;
        state.buyer_feedback = msg;
        controller.push_toast("error", "Preview Unavailable", msg, 5.0F);
        return;
    }

    std::string err;
    const bool started = controller.start_trailer_pull(
        st.seller_id,
        pk.trailer_pack_id,
        pk.title + " (30s Preview)",
        err);
    if (started) {
        state.pending_preview_pack_id = pk.trailer_pack_id;
        state.pending_preview_parent_pack_id = pk.pack_id;
        state.pending_preview_title = pk.title;
        state.pending_preview_artist = artist_lbl;
        state.pending_preview_is_video = false;
    } else {
        state.buyer_feedback_error = true;
        state.buyer_feedback = err;
        controller.push_toast("error", "Music Preview Error", err, 6.0F);
    }
}

void render_music_preview_progress_bar(
    const DesktopController& controller,
    const UiState& state,
    const OnlinePackEntry& pk,
    float bar_w,
    float bar_h) {
    const PullProgressState pull = controller.pull_progress();
    const bool is_loading_this =
        pull.active &&
        !state.pending_preview_pack_id.empty() &&
        state.pending_preview_parent_pack_id == pk.pack_id;
    const bool is_active_this = (state.active_music_preview_pack_id == pk.pack_id);

    float frac = 0.0F;
    char overlay[48] = "00:00 / 00:30";
    if (is_loading_this) {
        frac = (pull.chunks_total > 0U)
            ? std::clamp(static_cast<float>(pull.chunks_done) / static_cast<float>(pull.chunks_total), 0.0F, 1.0F)
            : 0.25F;
        std::snprintf(overlay, sizeof(overlay), "Loading preview...");
    } else if (is_active_this) {
        const PlaybackStatus a_st = controller.audio_player().status();
        const float cap_len = (a_st.length_seconds > 0.05F)
            ? std::min(30.0F, a_st.length_seconds)
            : 30.0F;
        const float cur = std::clamp(a_st.cursor_seconds, 0.0F, cap_len);
        frac = std::clamp(cur / std::max(0.1F, cap_len), 0.0F, 1.0F);
        const std::string cur_s = format_mm_ss(cur);
        const std::string len_s = format_mm_ss(cap_len);
        std::snprintf(overlay, sizeof(overlay), "%s / %s", cur_s.c_str(), len_s.c_str());
    }

    ImGui::PushStyleColor(
        ImGuiCol_PlotHistogram,
        is_active_this ? ImVec4(0.16F, 0.72F, 0.42F, 1.0F) : ImVec4(0.23F, 0.51F, 0.96F, 0.85F));
    ImGui::ProgressBar(frac, ImVec2(bar_w, bar_h), overlay);
    ImGui::PopStyleColor();
}

bool load_video_with_sidecars(
    DesktopController& controller,
    UiState& state,
    const LibraryTrack& tr,
    std::string& out_error,
    double preview_cap_sec = 0.0) {
    std::error_code ec;
    if (tr.full_path.empty() || !std::filesystem::exists(tr.full_path, ec) ||
        !std::filesystem::is_regular_file(tr.full_path, ec)) {
        out_error = "Video file does not exist: " + tr.full_path.string();
        return false;
    }

    state.audio_auto_advance_armed = false;
    state.active_music_preview_pack_id.clear();
    state.active_music_preview_trailer_id.clear();
    controller.audio_player().stop();

    state.video_frame_serial = 0;
    state.textures.clear_video_texture();
    state.video_pane_open = true;
    state.video_hud_last_activity = std::chrono::steady_clock::now();
    state.video_hud_alpha = 1.0F;

    // Auto-detect sidecar .srt / .vtt subtitle files in pack folder
    state.active_subtitles.clear();
    state.subtitle_feedback.clear();
    state.folder_subtitles = SubtitleTrack::find_all_in_folder(tr.full_path.parent_path());
    if (const auto sidecar = SubtitleTrack::find_sidecar_for_video(tr.full_path); sidecar.has_value()) {
        std::string sub_err;
        if (!state.active_subtitles.load_from_file(*sidecar, sub_err)) {
            state.subtitle_feedback = sub_err;
        }
    }

    controller.video_player().load_file_async(tr.full_path, preview_cap_sec, true);
    state.now_playing_pack_id = tr.pack_id;
    state.now_playing_pack_title = tr.pack_title.empty() ? short_uuid(tr.pack_id) : tr.pack_title;
    state.now_playing_artist = tr.artist;
    state.now_playing_is_video = true;
    return true;
}

bool play_album_or_list_from(
    DesktopController& controller,
    UiState& state,
    const std::vector<LibraryTrack>& tracks,
    std::size_t start_idx,
    std::string& out_error) {
    if (start_idx >= tracks.size()) {
        out_error = "No tracks available to play";
        return false;
    }
    const LibraryTrack& target = tracks[start_idx];
    if (target.is_video) {
        return load_video_with_sidecars(controller, state, target, out_error);
    }

    std::vector<LibraryTrack> audio_tracks;
    std::size_t audio_start = 0;
    for (std::size_t i = 0; i < tracks.size(); ++i) {
        if (!tracks[i].is_video) {
            if (i == start_idx) {
                audio_start = audio_tracks.size();
            }
            audio_tracks.push_back(tracks[i]);
        }
    }
    if (audio_tracks.empty()) {
        out_error = "No audio tracks available";
        return false;
    }
    state.audio_queue.set_queue(std::move(audio_tracks), audio_start);
    const LibraryTrack* cur = state.audio_queue.current_track();
    if (cur == nullptr) {
        out_error = "Queue initialization failed";
        return false;
    }
    return start_audio_track(controller, state, *cur, out_error);
}

bool play_library_track(
    DesktopController& controller,
    UiState& state,
    const LibraryTrack& tr,
    std::string& out_error) {
    if (tr.is_video) {
        return load_video_with_sidecars(controller, state, tr, out_error);
    }
    const auto all_tracks = controller.library_tracks();
    std::vector<LibraryTrack> scope_tracks;
    std::size_t match_idx = 0;
    bool found = false;
    for (const auto& lt : all_tracks) {
        if (!lt.is_video && (tr.pack_id.empty() || lt.pack_id == tr.pack_id)) {
            if (lt.full_path == tr.full_path) {
                match_idx = scope_tracks.size();
                found = true;
            }
            scope_tracks.push_back(lt);
        }
    }
    if (!found) {
        scope_tracks.clear();
        scope_tracks.push_back(tr);
        match_idx = 0;
    }
    return play_album_or_list_from(controller, state, scope_tracks, match_idx, out_error);
}

void step_playback_track(DesktopController& controller, UiState& state, int delta) {
    if (!state.now_playing_is_video) {
        if (state.audio_queue.empty()) {
            const auto all_tracks = controller.library_tracks();
            std::vector<LibraryTrack> audio_only;
            for (const auto& lt : all_tracks) {
                if (!lt.is_video) {
                    audio_only.push_back(lt);
                }
            }
            if (audio_only.empty()) {
                return;
            }
            state.audio_queue.set_queue(std::move(audio_only), 0U);
            if (const LibraryTrack* cur = state.audio_queue.current_track()) {
                std::string err;
                if (!start_audio_track(controller, state, *cur, err)) {
                    state.library_feedback_error = true;
                    state.library_feedback = err;
                }
            }
            return;
        }

        const PlaybackStatus a_st = controller.audio_player().status();
        if (delta < 0 && a_st.loaded && a_st.cursor_seconds > 3.0F) {
            (void)controller.audio_player().seek(0.0F);
            (void)controller.audio_player().play();
            state.audio_auto_advance_armed = true;
            return;
        }

        const LibraryTrack* target = (delta < 0)
            ? state.audio_queue.previous()
            : ((delta > 0) ? state.audio_queue.next(true) : state.audio_queue.current_track());
        if (target == nullptr) {
            if (delta > 0) {
                controller.audio_player().stop();
                state.audio_auto_advance_armed = false;
            }
            return;
        }

        std::string err;
        if (!start_audio_track(controller, state, *target, err)) {
            state.library_feedback_error = true;
            state.library_feedback = err;
        }
        return;
    }

    const auto tracks = controller.library_tracks();
    if (tracks.empty()) {
        return;
    }
    const auto v_st = controller.video_player().status();
    int cur_idx = -1;
    for (int i = 0; i < static_cast<int>(tracks.size()); ++i) {
        if (tracks[static_cast<std::size_t>(i)].full_path == v_st.current_path) {
            cur_idx = i;
            break;
        }
    }
    const int n = static_cast<int>(tracks.size());
    const int next_idx = (cur_idx < 0) ? 0 : ((cur_idx + delta + n) % n);
    std::string err;
    if (!play_library_track(controller, state, tracks[static_cast<std::size_t>(next_idx)], err)) {
        state.library_feedback_error = true;
        state.library_feedback = err;
    }
}

bool sidebar_nav_button(
    const char* id,
    const char* label,
    bool active,
    void (*draw_icon)(ImDrawList*, ImVec2, float, ImU32),
    float scale = 1.0F,
    ImU32 badge_dot_col = 0,
    const char* right_badge = nullptr) {
    ImGui::PushID(id);
    if (active) {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.16F, 0.31F, 0.56F, 0.92F));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.20F, 0.37F, 0.66F, 1.0F));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.14F, 0.27F, 0.49F, 1.0F));
    } else {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.0F, 0.0F, 0.0F, 0.0F));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.14F, 0.17F, 0.22F, 1.0F));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.18F, 0.21F, 0.27F, 1.0F));
    }

    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const float btn_h = 42.0F * scale;
    const bool clicked = ImGui::Button("##nav_btn", ImVec2(-FLT_MIN, btn_h));
    const ImVec2 max_pt = ImGui::GetItemRectMax();

    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (active) {
        dl->AddRectFilled(
            ImVec2(pos.x, pos.y + 7.0F * scale),
            ImVec2(pos.x + 3.5F * scale, pos.y + btn_h - 7.0F * scale),
            kColBlue,
            2.0F);
    }
    if (draw_icon != nullptr) {
        const float icon_sz = 18.0F * scale;
        draw_icon(
            dl,
            ImVec2(pos.x + 14.0F * scale, pos.y + (btn_h - icon_sz) * 0.5F),
            icon_sz,
            active ? kColWhite : kColMuted);
    }

    float right_reserved = 14.0F * scale;
    if (badge_dot_col != 0U) {
        icons::draw_status_dot(
            dl,
            ImVec2(max_pt.x - 14.0F * scale, pos.y + btn_h * 0.5F),
            4.5F * scale,
            badge_dot_col);
        right_reserved = 26.0F * scale;
    } else if (right_badge != nullptr && right_badge[0] != '\0') {
        const ImVec2 bsz = ImGui::CalcTextSize(right_badge);
        dl->AddText(
            ImVec2(max_pt.x - bsz.x - 12.0F * scale, pos.y + (btn_h - bsz.y) * 0.5F),
            active ? kColWhite : kColMuted,
            right_badge);
        right_reserved = bsz.x + 22.0F * scale;
    }

    const ImVec2 txt_sz = ImGui::CalcTextSize(label);
    const ImVec2 txt_pos(pos.x + 42.0F * scale, pos.y + (btn_h - txt_sz.y) * 0.5F);
    const ImVec4 clip_rect(
        txt_pos.x,
        pos.y,
        std::max(txt_pos.x + 10.0F, max_pt.x - right_reserved),
        pos.y + btn_h);
    dl->AddText(
        ImGui::GetFont(),
        ImGui::GetFontSize(),
        txt_pos,
        active ? kColWhite : kColMuted,
        label,
        nullptr,
        0.0F,
        &clip_rect);

    ImGui::PopStyleColor(3);
    ImGui::PopID();
    return clicked;
}

bool icon_transport_button(
    const char* id,
    void (*draw_icon)(ImDrawList*, ImVec2, float, ImU32),
    ImU32 icon_col,
    float w = 36.0F,
    float h = 34.0F,
    bool accent_fill = false) {
    ImGui::PushID(id);
    if (accent_fill) {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.23F, 0.51F, 0.96F, 1.0F));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.30F, 0.57F, 0.99F, 1.0F));
    } else {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.14F, 0.16F, 0.21F, 1.0F));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.20F, 0.23F, 0.29F, 1.0F));
    }
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const bool clicked = ImGui::Button("##transport", ImVec2(w, h));
    if (draw_icon != nullptr) {
        const float icon_sz = 18.0F;
        draw_icon(
            ImGui::GetWindowDrawList(),
            ImVec2(pos.x + (w - icon_sz) * 0.5F, pos.y + (h - icon_sz) * 0.5F),
            icon_sz,
            icon_col);
    }
    ImGui::PopStyleColor(2);
    ImGui::PopID();
    return clicked;
}

void render_admin_notice_banners(DesktopController& controller) {
    const auto notices = controller.active_admin_notices();
    if (notices.empty()) {
        return;
    }

    for (std::size_t i = 0; i < notices.size() && i < 2U; ++i) {
        const auto& n = notices[i];
        ImGui::PushID(n.id.empty() ? static_cast<int>(i) : static_cast<int>(std::hash<std::string>{}(n.id)));
        ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.96F, 0.62F, 0.04F, 0.85F));
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.18F, 0.13F, 0.08F, 0.96F));
        ImGui::BeginChild("##admin_notice_banner", ImVec2(0.0F, 0.0F), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
        if (ImGui::BeginTable("##an_tbl", 2, ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn("msg", ImGuiTableColumnFlags_WidthStretch, 1.0F);
            ImGui::TableSetupColumn("btn", ImGuiTableColumnFlags_WidthFixed, 90.0F);
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::TextColored(
                kVecAmber,
                "%s  |  %s",
                n.is_broadcast ? "NETWORK NOTICE" : "ADMIN NOTICE",
                n.title.c_str());
            ImGui::TextWrapped("%s", n.body.c_str());
            ImGui::TableSetColumnIndex(1);
            if (ImGui::Button("Dismiss", ImVec2(-FLT_MIN, 28.0F))) {
                controller.dismiss_admin_notice(n.id);
            }
            ImGui::EndTable();
        }
        ImGui::EndChild();
        ImGui::PopStyleColor(2);
        ImGui::PopID();
        ImGui::Spacing();
    }
}

void render_rate_and_report_modals(DesktopController& controller, UiState& state) {
    if (state.show_rate_modal) {
        ImGui::OpenPopup("Rate Seller");
    }
    if (ImGui::BeginPopupModal("Rate Seller", &state.show_rate_modal, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("Pack: %s", state.rate_pack_title.c_str());
        ImGui::TextColored(kVecMuted, "Receipt: %s", short_uuid(state.rate_receipt_id).c_str());
        ImGui::Separator();
        ImGui::TextUnformatted("Select Star Rating:");
        for (int s = 1; s <= 5; ++s) {
            if (s > 1) {
                ImGui::SameLine();
            }
            const bool selected = (state.rate_stars == s);
            if (selected) {
                ImGui::PushStyleColor(ImGuiCol_Button, kVecAmber);
            }
            char star_lbl[16]{};
            std::snprintf(star_lbl, sizeof(star_lbl), "%d Star%s", s, s == 1 ? "" : "s");
            if (ImGui::Button(star_lbl)) {
                state.rate_stars = s;
            }
            if (selected) {
                ImGui::PopStyleColor();
            }
        }
        ImGui::Spacing();
        ImGui::TextUnformatted("Comment (optional):");
        ImGui::SetNextItemWidth(380.0F);
        ImGui::InputText("##rate_comment", state.rate_comment_buf.data(), state.rate_comment_buf.size());

        if (!state.rate_feedback.empty()) {
            ImGui::PushStyleColor(ImGuiCol_Text, state.rate_feedback_error ? kVecRed : kVecGreen);
            ImGui::TextWrapped("%s", state.rate_feedback.c_str());
            ImGui::PopStyleColor();
        }

        if (ImGui::Button("Submit Rating", ImVec2(145.0F, 32.0F))) {
            std::string err;
            const bool ok = controller.submit_rating(
                state.rate_receipt_id, state.rate_stars, state.rate_comment_buf.data(), err);
            if (ok) {
                state.show_rate_modal = false;
                state.ledger_feedback_error = false;
                state.ledger_feedback = "Rating submitted (" + std::to_string(state.rate_stars) + " stars).";
                ImGui::CloseCurrentPopup();
            } else {
                state.rate_feedback_error = true;
                state.rate_feedback = err;
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(95.0F, 32.0F))) {
            state.show_rate_modal = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    if (state.show_report_modal) {
        ImGui::OpenPopup("Report Abuse");
    }
    if (ImGui::BeginPopupModal("Report Abuse", &state.show_report_modal, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("Pack: %s", state.report_pack_title.c_str());
        ImGui::TextColored(kVecMuted, "Target Seller: %s", short_uuid(state.report_target_user_id).c_str());
        ImGui::Separator();

        static constexpr const char* kCategories[] = {
            "DMCA / Copyright",
            "Corrupt or Fake Media",
            "Fraud / Scam",
            "Harassment / Policy Violation",
        };
        ImGui::SetNextItemWidth(380.0F);
        ImGui::Combo("Category", &state.report_category_idx, kCategories, 4);
        ImGui::TextUnformatted("Details:");
        ImGui::SetNextItemWidth(380.0F);
        ImGui::InputTextMultiline(
            "##report_details",
            state.report_details_buf.data(),
            state.report_details_buf.size(),
            ImVec2(380.0F, 90.0F));

        if (!state.report_feedback.empty()) {
            ImGui::PushStyleColor(ImGuiCol_Text, state.report_feedback_error ? kVecRed : kVecGreen);
            ImGui::TextWrapped("%s", state.report_feedback.c_str());
            ImGui::PopStyleColor();
        }

        if (ImGui::Button("Submit Report", ImVec2(145.0F, 32.0F))) {
            std::string err;
            const int idx = std::clamp(state.report_category_idx, 0, 3);
            const bool ok = controller.submit_abuse_report(
                state.report_target_user_id,
                state.report_pack_id,
                state.report_receipt_id,
                kCategories[idx],
                state.report_details_buf.data(),
                err);
            if (ok) {
                state.show_report_modal = false;
                state.ledger_feedback_error = false;
                state.ledger_feedback = "Abuse report submitted to Trust & Safety.";
                ImGui::CloseCurrentPopup();
            } else {
                state.report_feedback_error = true;
                state.report_feedback = err;
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(95.0F, 32.0F))) {
            state.show_report_modal = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

void render_config_modal(HWND hwnd, DesktopController& controller, UiState& state) {
    if (state.open_config_modal) {
        ImGui::OpenPopup("Node Settings");
        state.open_config_modal = false;
    }

    if (ImGui::BeginPopupModal("Node Settings", &state.show_settings_popup, ImGuiWindowFlags_AlwaysAutoResize)) {
        const DesktopConfig cfg = controller.config();
        const WalletBalanceInfo bal = controller.wallet_balance();

        {
            ScopedFont f(state.fonts.header);
            ImGui::TextUnformatted("Profile & Node Configuration");
        }
        ImGui::TextColored(kVecMuted, "Active Profile: %s", cfg.profile_name.c_str());
        if (!cfg.state_file_path.empty()) {
            ImGui::TextColored(kVecMuted, "State File: %s", cfg.state_file_path.string().c_str());
        }
        ImGui::Separator();

        ImGui::TextUnformatted("Control Plane URL");
        ImGui::SetNextItemWidth(440.0F);
        ImGui::InputText("##cfg_url", state.server_url_buf.data(), state.server_url_buf.size());

        ImGui::TextUnformatted("Creator / Display Handle");
        ImGui::SetNextItemWidth(440.0F);
        ImGui::InputText("##cfg_handle", state.user_handle_buf.data(), state.user_handle_buf.size());

        ImGui::TextUnformatted("User UUID");
        ImGui::SetNextItemWidth(340.0F);
        ImGui::InputText("##cfg_uid", state.user_id_buf.data(), state.user_id_buf.size());
        ImGui::SameLine();
        if (ImGui::Button("New UUID", ImVec2(92.0F, 0.0F))) {
            copy_to_buf(state.user_id_buf.data(), state.user_id_buf.size(), DesktopController::generate_uuid_v4());
        }

        ImGui::TextUnformatted("Profile Storage Dir");
        ImGui::SetNextItemWidth(440.0F);
        ImGui::InputText("##cfg_storage", state.storage_dir_buf.data(), state.storage_dir_buf.size());

        ImGui::Spacing();
        ImGui::TextUnformatted("Downloads Directory");
        ImGui::SetNextItemWidth(440.0F);
        ImGui::InputText("##cfg_dl_dir", state.download_dir_buf.data(), state.download_dir_buf.size());
        if (ImGui::Button("Browse...", ImVec2(115.0F, 30.0F))) {
            std::filesystem::path picked;
            if (pick_folder_dialog(hwnd, picked)) {
                std::string dl_err;
                if (controller.set_download_dir(picked, dl_err)) {
                    copy_to_buf(state.download_dir_buf.data(), state.download_dir_buf.size(), picked.string());
                    state.settings_feedback_error = false;
                    state.settings_feedback = "Downloads directory updated.";
                } else {
                    state.settings_feedback_error = true;
                    state.settings_feedback = dl_err;
                }
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Open Folder", ImVec2(125.0F, 30.0F))) {
            std::string open_err;
            const std::filesystem::path target_dir(state.download_dir_buf.data());
            if (!open_folder_in_explorer(hwnd, target_dir.empty() ? cfg.download_dir : target_dir, open_err)) {
                state.settings_feedback_error = true;
                state.settings_feedback = open_err;
                controller.push_toast("error", "Open Folder Failed", open_err, 6.0F);
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Reset Default", ImVec2(130.0F, 30.0F))) {
            const std::filesystem::path def_dir = DesktopController::default_download_dir_for(cfg.profile_name);
            std::string dl_err;
            if (controller.set_download_dir(def_dir, dl_err)) {
                copy_to_buf(state.download_dir_buf.data(), state.download_dir_buf.size(), def_dir.string());
                state.settings_feedback_error = false;
                state.settings_feedback = "Restored default downloads folder.";
            } else {
                state.settings_feedback_error = true;
                state.settings_feedback = dl_err;
            }
        }

        ImGui::Separator();
        ImGui::TextColored(
            kVecGreen,
            "Wallet Balance: %s",
            format_usd_cents(bal.wallet_balance_cents).c_str());

        ImGui::Spacing();
        ImGui::TextUnformatted("Top Up via Paystack (Bank Transfer / USSD / Card)");
        {
            static constexpr std::array<int, 4> kTiersUsd = {5, 10, 25, 50};
            static constexpr const char* kTierLabels[] = {
                "$5.00 (~NGN 8,000)",
                "$10.00 (~NGN 16,000)",
                "$25.00 (~NGN 40,000)",
                "$50.00 (~NGN 80,000)",
            };
            if (state.paystack_tier_idx < 0 || state.paystack_tier_idx >= 4) {
                state.paystack_tier_idx = 1;
            }
            ImGui::SetNextItemWidth(250.0F);
            ImGui::Combo("##paystack_tier", &state.paystack_tier_idx, kTierLabels, 4);
            ImGui::SameLine();
            if (ImGui::Button("Pay with Paystack", ImVec2(180.0F, 0.0F))) {
                std::string save_err;
                (void)controller.set_paystack_email(state.paystack_email_buf.data(), save_err);
                const int chosen_tier = kTiersUsd[static_cast<std::size_t>(state.paystack_tier_idx)];
                const std::string checkout_url =
                    controller.build_paystack_checkout_url(chosen_tier, state.paystack_email_buf.data());
                std::string browser_err;
                if (open_url_in_browser(hwnd, checkout_url, browser_err)) {
                    state.settings_feedback_error = false;
                    state.settings_feedback =
                        "Opened Paystack checkout in browser ($" + std::to_string(chosen_tier) +
                        ".00). Wallet will refresh automatically on payment.";
                } else {
                    state.settings_feedback_error = true;
                    state.settings_feedback = browser_err.empty() ? "Failed to open Paystack checkout." : browser_err;
                }
            }
            ImGui::SetNextItemWidth(440.0F);
            ImGui::InputTextWithHint(
                "##paystack_email",
                "Receipt email (optional, e.g. you@example.com)",
                state.paystack_email_buf.data(),
                state.paystack_email_buf.size());
        }

        ImGui::Spacing();
        ImGui::TextColored(kVecMuted, "Local Dev Top-Up (Offline / Testing)");
        ImGui::SetNextItemWidth(440.0F);
        ImGui::InputText("Dev Paddle Secret", state.dev_paddle_secret_buf.data(), state.dev_paddle_secret_buf.size());
        if (ImGui::Button("Dev Top-Up +$20.00", ImVec2(170.0F, 30.0F))) {
            std::string err;
            if (controller.simulate_topup(state.dev_paddle_secret_buf.data(), 2000, err)) {
                const WalletBalanceInfo updated = controller.wallet_balance();
                state.settings_feedback_error = false;
                state.settings_feedback = "Wallet topped up +$20.00 (Balance: " +
                    format_usd_cents(updated.wallet_balance_cents) + ").";
            } else {
                state.settings_feedback_error = true;
                state.settings_feedback = err.empty() ? "Wallet top-up failed." : err;
            }
        }

        if (!state.settings_feedback.empty()) {
            ImGui::Spacing();
            ImGui::PushStyleColor(ImGuiCol_Text, state.settings_feedback_error ? kVecRed : kVecGreen);
            ImGui::TextWrapped("%s", state.settings_feedback.c_str());
            ImGui::PopStyleColor();
        }

        ImGui::Separator();
        if (ImGui::Button("Apply & Reconnect", ImVec2(170.0F, 32.0F))) {
            DesktopConfig next_cfg = cfg;
            next_cfg.server_http_url = state.server_url_buf.data();
            next_cfg.user_handle = state.user_handle_buf.data();
            next_cfg.user_id = state.user_id_buf.data();
            next_cfg.storage_dir = state.storage_dir_buf.data();
            next_cfg.download_dir = state.download_dir_buf.data();
            next_cfg.dev_paddle_secret = state.dev_paddle_secret_buf.data();
            next_cfg.paystack_email = state.paystack_email_buf.data();
            std::string err;
            if (controller.connect(next_cfg, err)) {
                sync_ui_buffers_from_controller(state, controller);
                state.settings_feedback.clear();
                state.settings_feedback_error = false;
                state.show_settings_popup = false;
                ImGui::CloseCurrentPopup();
            } else {
                state.settings_feedback_error = true;
                state.settings_feedback = err.empty() ? "Reconnect failed." : err;
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Close", ImVec2(100.0F, 32.0F))) {
            state.show_settings_popup = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

void render_duplicate_uid_modal(DesktopController& controller) {
    const auto warnings = controller.duplicate_warnings();
    if (!warnings.empty() && !ImGui::IsPopupOpen("Duplicate Pack UID Detected")) {
        ImGui::OpenPopup("Duplicate Pack UID Detected");
    }

    if (ImGui::BeginPopupModal("Duplicate Pack UID Detected", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextColored(kVecRed, "Duplicate Pack Registration Blocked");
        ImGui::Separator();
        ImGui::TextWrapped(
            "One or more packs share a Pack UID that is already registered in this profile. "
            "Duplicate registration has been prevented.");
        ImGui::Spacing();

        if (ImGui::BeginTable("##dup_warn_tbl", 3, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg)) {
            ImGui::TableSetupColumn("Pack UID", ImGuiTableColumnFlags_WidthFixed, 230.0F);
            ImGui::TableSetupColumn("Existing Folder", ImGuiTableColumnFlags_WidthFixed, 220.0F);
            ImGui::TableSetupColumn("Conflicting Folder", ImGuiTableColumnFlags_WidthFixed, 220.0F);
            ImGui::TableHeadersRow();
            for (const auto& w : warnings) {
                ImGui::TableNextRow(ImGuiTableRowFlags_None, 32.0F);
                ImGui::TableSetColumnIndex(0);
                ImGui::TextUnformatted(w.pack_id.c_str());
                ImGui::TableSetColumnIndex(1);
                ImGui::TextWrapped("%s", w.existing_folder.c_str());
                ImGui::TableSetColumnIndex(2);
                ImGui::TextWrapped("%s", w.duplicate_folder.c_str());
            }
            ImGui::EndTable();
        }

        ImGui::Spacing();
        if (ImGui::Button("Acknowledge & Dismiss", ImVec2(200.0F, 32.0F))) {
            controller.clear_duplicate_warnings();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

void render_sidebar(DesktopController& controller, UiState& state, float sidebar_w, float avail_h) {
    const DesktopConfig cfg = controller.config();
    const WalletBalanceInfo bal = controller.wallet_balance();
    const bool connected = controller.is_server_connected();
    const bool store_open = controller.is_store_open();
    const RelayStats rs = controller.relay_stats();
    const auto tracks = controller.library_tracks();
    const float scale = (state.dpi_scale > 0.5F) ? state.dpi_scale : 1.0F;

    if (state.copy_id_feedback_timer > 0.0F) {
        state.copy_id_feedback_timer = std::max(0.0F, state.copy_id_feedback_timer - ImGui::GetIO().DeltaTime);
    }

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(18.0F * scale, 18.0F * scale));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(10.0F * scale, 10.0F * scale));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.055F, 0.063F, 0.078F, 1.0F));
    ImGui::BeginChild("##left_sidebar", ImVec2(sidebar_w, avail_h), ImGuiChildFlags_Borders);

    // Brand Header
    {
        const float icon_sz = 40.0F * scale;
        if (state.brand_icon_tex != 0) {
            ImGui::Image(state.brand_icon_tex, ImVec2(icon_sz, icon_sz));
            ImGui::SameLine(0.0F, 12.0F * scale);
        }
        ImGui::BeginGroup();
        {
            ScopedFont f(state.fonts.title);
            ImGui::TextColored(kVecText, "KAARBIT");
        }
        {
            ScopedFont sf(state.fonts.caption);
            const ImVec2 p = ImGui::GetCursorScreenPos();
            const float line_h = ImGui::GetTextLineHeight();
            ImDrawList* dl = ImGui::GetWindowDrawList();
            icons::draw_status_dot(
                dl,
                ImVec2(p.x + 5.0F * scale, p.y + line_h * 0.5F),
                4.0F * scale,
                connected ? kColGreen : kColRed);
            ImGui::Dummy(ImVec2(12.0F * scale, line_h));
            ImGui::SameLine(0.0F, 4.0F * scale);
            ImGui::TextColored(connected ? kVecGreen : kVecRed, "%s", connected ? "ONLINE" : "OFFLINE");
        }
        ImGui::EndGroup();
    }
    ImGui::TextColored(kVecMuted, "Profile: %s", cfg.profile_name.c_str());

    ImGui::Separator();
    {
        ScopedFont sf(state.fonts.caption);
        ImGui::TextColored(kVecMuted, "ACCOUNT");
    }

    // Account & Wallet Card
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14.0F * scale, 12.0F * scale));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8.0F * scale, 6.0F * scale));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.094F, 0.106F, 0.137F, 1.0F));
    ImGui::BeginChild("##sidebar_wallet", ImVec2(0.0F, 0.0F), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
    ImGui::Text("%s", cfg.user_handle.c_str());
    {
        ScopedFont sf(state.fonts.caption);
        const char* role_tag = store_open ? "SELLER LIVE" : (rs.enabled ? "RELAY ACTIVE" : "BUYER");
        ImGui::TextColored(store_open ? kVecGreen : (rs.enabled ? kVecAmber : kVecBlue), "%s", role_tag);
    }
    {
        ScopedFont hf(state.fonts.header);
        ImGui::TextColored(kVecGreen, "%s", format_usd_cents(bal.wallet_balance_cents).c_str());
    }
    {
        ScopedFont sf(state.fonts.caption);
        ImGui::TextColored(kVecMuted, "ID: %s", short_uuid(cfg.user_id).c_str());
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("User ID: %s", cfg.user_id.c_str());
        }
        ImGui::SameLine();
        if (ImGui::SmallButton(state.copy_id_feedback_timer > 0.0F ? "Copied" : "Copy")) {
            ImGui::SetClipboardText(cfg.user_id.c_str());
            state.copy_id_feedback_timer = 1.5F;
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);

    ImGui::Separator();
    {
        ScopedFont sf(state.fonts.caption);
        ImGui::TextColored(kVecMuted, "DISCOVER");
    }

    // Main Navigation
    if (sidebar_nav_button(
            "nav_store",
            "Storefront",
            state.active_tab == ActiveTab::Storefront && state.buyer_filter == BuyerMediaFilter::All,
            icons::draw_store_icon,
            scale)) {
        state.active_tab = ActiveTab::Storefront;
        state.buyer_filter = BuyerMediaFilter::All;
        state.selected_detail_pack_id.clear();
    }
    if (sidebar_nav_button(
            "nav_music",
            "Music",
            state.active_tab == ActiveTab::Storefront && state.buyer_filter == BuyerMediaFilter::Music,
            icons::draw_music_icon,
            scale)) {
        state.active_tab = ActiveTab::Storefront;
        state.buyer_filter = BuyerMediaFilter::Music;
        state.selected_detail_pack_id.clear();
    }
    if (sidebar_nav_button(
            "nav_movies",
            "Movies",
            state.active_tab == ActiveTab::Storefront && state.buyer_filter == BuyerMediaFilter::Movies,
            icons::draw_movie_icon,
            scale)) {
        stop_active_music_preview(controller, state);
        state.active_tab = ActiveTab::Storefront;
        state.buyer_filter = BuyerMediaFilter::Movies;
        state.selected_detail_pack_id.clear();
    }

    char lib_badge[16]{};
    if (!tracks.empty()) {
        std::snprintf(lib_badge, sizeof(lib_badge), "%zu", tracks.size());
    }
    if (sidebar_nav_button(
            "nav_lib",
            "My Library",
            state.active_tab == ActiveTab::MyLibrary,
            icons::draw_library_icon,
            scale,
            0U,
            lib_badge)) {
        stop_active_music_preview(controller, state);
        state.active_tab = ActiveTab::MyLibrary;
    }

    ImGui::Separator();
    {
        ScopedFont sf(state.fonts.caption);
        ImGui::TextColored(kVecMuted, "CREATOR TOOLS");
    }

    if (sidebar_nav_button(
            "nav_creator",
            "Creator Studio",
            state.active_tab == ActiveTab::CreatorStudio,
            icons::draw_upload_icon,
            scale,
            store_open ? kColGreen : 0U)) {
        stop_active_music_preview(controller, state);
        state.active_tab = ActiveTab::CreatorStudio;
    }
    if (sidebar_nav_button(
            "nav_ledger",
            "Sales & Invoices",
            state.active_tab == ActiveTab::SalesInvoices,
            icons::draw_ledger_icon,
            scale)) {
        stop_active_music_preview(controller, state);
        state.active_tab = ActiveTab::SalesInvoices;
        std::string err;
        (void)controller.refresh_sales_and_invoices_now(err);
    }
    if (sidebar_nav_button(
            "nav_relay",
            "Relay Mode",
            state.active_tab == ActiveTab::Relay,
            icons::draw_relay_icon,
            scale,
            rs.enabled ? kColAmber : 0U)) {
        stop_active_music_preview(controller, state);
        state.active_tab = ActiveTab::Relay;
    }
    if (sidebar_nav_button(
            "nav_inspect",
            "Watermark Check",
            state.active_tab == ActiveTab::Inspector,
            icons::draw_shield_icon,
            scale)) {
        stop_active_music_preview(controller, state);
        state.active_tab = ActiveTab::Inspector;
    }

    // Bottom pinned Config & Reset
    const float footer_h = 104.0F * scale;
    const float remaining_y = ImGui::GetContentRegionAvail().y - footer_h;
    if (remaining_y > 0.0F) {
        ImGui::Dummy(ImVec2(0.0F, remaining_y));
    }
    ImGui::Separator();

    if (sidebar_nav_button("nav_config", "Config", state.show_settings_popup, icons::draw_settings_icon, scale)) {
        sync_ui_buffers_from_controller(state, controller);
        state.settings_feedback.clear();
        state.settings_feedback_error = false;
        state.show_settings_popup = true;
        state.open_config_modal = true;
    }
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.45F, 0.14F, 0.14F, 0.85F));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.62F, 0.19F, 0.19F, 1.0F));
    if (ImGui::Button("Reset Profile", ImVec2(-FLT_MIN, 34.0F * scale))) {
        stop_active_music_preview(controller, state);
        std::string reset_err;
        if (controller.reset_profile(reset_err)) {
            sync_ui_buffers_from_controller(state, controller);
            copy_to_buf(state.pack_id_buf.data(), state.pack_id_buf.size(), DesktopController::generate_uuid_v4());
            state.scanned_folder_preview.clear();
            state.selected_detail_pack_id.clear();
            state.selected_library_pack_id.clear();
            state.seller_feedback = "Profile wiped and fresh identity generated.";
            state.seller_feedback_error = false;
        } else {
            controller.push_toast("error", "Reset Failed", reset_err, 6.0F);
        }
    }
    ImGui::PopStyleColor(2);
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Wipe local profile state, library, and generate a new User ID");
    }

    ImGui::EndChild();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}

void render_pull_progress_banner(DesktopController& controller, UiState& state) {
    const PullProgressState pull = controller.pull_progress();
    if (!pull.active && !pull.succeeded && !pull.failed) {
        return;
    }
    if (!pull.active && pull.pack_id != state.last_pull_pack_seen) {
        state.dismiss_completed_pull_bar = false;
        state.last_pull_pack_seen = pull.pack_id;
    }
    if (pull.active) {
        state.dismiss_completed_pull_bar = false;
        state.last_pull_pack_seen = pull.pack_id;
    }
    if (!pull.active && state.dismiss_completed_pull_bar) {
        return;
    }

    ImGui::BeginChild("##pull_progress_bar", ImVec2(0.0F, 0.0F), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
    if (ImGui::BeginTable("##pull_tbl", 2, ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("prog", ImGuiTableColumnFlags_WidthStretch, 1.0F);
        ImGui::TableSetupColumn("act", ImGuiTableColumnFlags_WidthFixed, 92.0F);
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        const float frac = (pull.chunks_total > 0U)
            ? static_cast<float>(pull.chunks_done) / static_cast<float>(pull.chunks_total)
            : (pull.succeeded ? 1.0F : 0.0F);
        char overlay[64]{};
        std::snprintf(overlay, sizeof(overlay), "%u / %u chunks", pull.chunks_done, pull.chunks_total);
        ImGui::ProgressBar(frac, ImVec2(-FLT_MIN, 20.0F), overlay);
        ImGui::TextColored(
            pull.failed ? kVecRed : (pull.succeeded ? kVecGreen : kVecMuted),
            "%s",
            pull.status_message.c_str());
        ImGui::TableSetColumnIndex(1);
        if (!pull.active && ImGui::Button("Dismiss", ImVec2(-FLT_MIN, 26.0F))) {
            state.dismiss_completed_pull_bar = true;
        }
        ImGui::EndTable();
    }
    ImGui::EndChild();
    ImGui::Spacing();
}

void render_store_detail_view(
    DesktopController& controller,
    UiState& state,
    const OnlineStoreEntry& st,
    const OnlinePackEntry& pk,
    const PullProgressState& pull) {
    const bool is_movie = (pk.media_type == "MOVIE");
    OwnedPackStatus own = controller.get_pack_ownership_status(pk.pack_id);
    if (pk.is_owned) {
        own.is_owned = true;
    }
    const auto& owned_tracks = own.local_tracks;

    if (ImGui::Button("<- Back to Storefront", ImVec2(170.0F, 32.0F))) {
        stop_active_music_preview(controller, state);
        state.selected_detail_pack_id.clear();
        state.selected_detail_store_id.clear();
        return;
    }
    ImGui::Spacing();

    // Hero Card
    ImGui::BeginChild("##detail_hero", ImVec2(0.0F, 0.0F), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
    if (ImGui::BeginTable("##hero_tbl", 2, ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("art", ImGuiTableColumnFlags_WidthFixed, 176.0F);
        ImGui::TableSetupColumn("meta", ImGuiTableColumnFlags_WidthStretch, 1.0F);
        ImGui::TableNextRow();

        ImGui::TableSetColumnIndex(0);
        const ImTextureID cover_tex = state.textures.get_or_load_b64("pack_" + pk.pack_id, pk.cover_art_b64);
        draw_cover_art_box(cover_tex, 160.0F, 160.0F, is_movie, 8.0F);

        ImGui::TableSetColumnIndex(1);
        {
            ScopedFont sf(state.fonts.caption);
            ImGui::TextColored(
                is_movie ? kVecPurple : kVecBlue,
                "%s  |  %u %s",
                pk.media_type.c_str(),
                pk.file_count,
                pk.file_count == 1U ? "FILE" : "TRACKS");
        }
        {
            ScopedFont tf(state.fonts.title);
            ImGui::TextWrapped("%s", pk.title.c_str());
        }
        const std::string store_label = !st.store_name.empty() ? st.store_name : ("Store " + short_uuid(st.store_id));
        ImGui::TextColored(
            kVecMuted,
            "Creator: %s  |  Store: %s",
            pk.artist.empty() ? store_label.c_str() : pk.artist.c_str(),
            store_label.c_str());
        ImGui::Spacing();

        draw_reputation_pill(st.reputation_tag, state.fonts.caption);
        ImGui::SameLine(0.0F, 12.0F);
        draw_star_rating_badge(st.avg_rating, st.rating_count, state.fonts.caption);
        ImGui::SameLine(0.0F, 14.0F);
        ImGui::TextColored(kVecMuted, "%d verified sale%s", st.verified_sales_count, st.verified_sales_count == 1 ? "" : "s");

        if (!pk.tags.empty()) {
            ImGui::Spacing();
            for (std::size_t ti = 0; ti < pk.tags.size(); ++ti) {
                if (ti > 0U) {
                    ImGui::SameLine(0.0F, 6.0F);
                }
                ScopedFont sf(state.fonts.caption);
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.15F, 0.21F, 0.31F, 1.0F));
                if (ImGui::SmallButton(pk.tags[ti].c_str())) {
                    stop_active_music_preview(controller, state);
                    toggle_tag_filter(state.active_tag_filters, pk.tags[ti]);
                    state.selected_detail_pack_id.clear();
                }
                ImGui::PopStyleColor();
            }
        }

        ImGui::Spacing();
        if (own.is_owned) {
            if (own.local_copy_present) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.13F, 0.60F, 0.34F, 1.0F));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.16F, 0.72F, 0.42F, 1.0F));
                if (ImGui::Button("Owned — Play", ImVec2(170.0F, 36.0F))) {
                    std::string err;
                    if (!play_album_or_list_from(controller, state, owned_tracks, 0U, err)) {
                        state.buyer_feedback_error = true;
                        state.buyer_feedback = err;
                    }
                }
                ImGui::PopStyleColor(2);
                ImGui::SameLine(0.0F, 12.0F);
                ImGui::TextColored(kVecGreen, "In Your Library (%zu file%s)", owned_tracks.size(), owned_tracks.size() == 1U ? "" : "s");
            } else {
                ImGui::BeginDisabled(pull.active || !own.seeder_online);
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.20F, 0.42F, 0.75F, 1.0F));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.26F, 0.50F, 0.86F, 1.0F));
                if (ImGui::Button("Re-download", ImVec2(150.0F, 36.0F))) {
                    std::string err;
                    state.buyer_feedback_error = !controller.start_redownload_and_pull(pk.pack_id, err);
                    state.buyer_feedback = state.buyer_feedback_error ? err : std::string{};
                }
                ImGui::PopStyleColor(2);
                ImGui::EndDisabled();
                set_redownload_tooltip(own);
                ImGui::SameLine(0.0F, 12.0F);
                draw_presence_badge(own.seeder_online, own.seeder_role, state.fonts.caption);
            }
        } else {
            ImGui::BeginDisabled(pull.active);
            const std::string buy_lbl = "Buy & Pull  " + format_usd_cents(pk.price_cents);
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.13F, 0.60F, 0.34F, 1.0F));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.16F, 0.72F, 0.42F, 1.0F));
            if (ImGui::Button(buy_lbl.c_str(), ImVec2(190.0F, 36.0F))) {
                std::string err;
                state.buyer_feedback_error = !controller.start_buy_and_pull(
                    st.seller_id, pk.pack_id, pk.price_cents, err, pk.title);
                state.buyer_feedback = state.buyer_feedback_error ? err : std::string{};
            }
            ImGui::PopStyleColor(2);
            if (!pk.trailer_pack_id.empty()) {
                ImGui::SameLine(0.0F, 10.0F);
                if (is_movie) {
                    if (ImGui::Button("Watch Trailer (60s)", ImVec2(165.0F, 36.0F))) {
                        std::string err;
                        const bool started = controller.start_trailer_pull(
                            st.seller_id,
                            pk.trailer_pack_id,
                            pk.title + " (Trailer)",
                            err);
                        state.buyer_feedback_error = !started;
                        state.buyer_feedback = started ? std::string{} : err;
                        if (started) {
                            state.pending_preview_pack_id = pk.trailer_pack_id;
                            state.pending_preview_parent_pack_id = pk.pack_id;
                            state.pending_preview_title = pk.title;
                            state.pending_preview_artist = !pk.artist.empty() ? pk.artist : st.store_name;
                            state.pending_preview_is_video = true;
                        } else {
                            controller.push_toast("error", "Trailer Pull Failed", err, 6.0F);
                        }
                    }
                } else {
                    const bool is_playing_prev = (state.active_music_preview_pack_id == pk.pack_id);
                    const bool is_loading_prev =
                        pull.active && state.pending_preview_parent_pack_id == pk.pack_id;
                    ImGui::EndDisabled();
                    ImGui::BeginDisabled(is_loading_prev || (pull.active && !is_playing_prev));
                    if (is_playing_prev) {
                        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.75F, 0.24F, 0.20F, 1.0F));
                        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.88F, 0.30F, 0.24F, 1.0F));
                    }
                    const char* prev_lbl = is_loading_prev
                        ? "Loading..."
                        : (is_playing_prev ? "Stop Preview" : "Preview (30s)");
                    if (ImGui::Button(prev_lbl, ImVec2(165.0F, 36.0F))) {
                        toggle_music_preview_for_pack(controller, state, st, pk);
                    }
                    if (is_playing_prev) {
                        ImGui::PopStyleColor(2);
                    }
                }
            }
            ImGui::EndDisabled();
            if (!is_movie && !pk.trailer_pack_id.empty()) {
                ImGui::Spacing();
                render_music_preview_progress_bar(controller, state, pk, 340.0F, 14.0F);
            }
        }
        ImGui::EndTable();
    }
    ImGui::EndChild();

    ImGui::Spacing();

    // Multi-Track List
    ImGui::BeginChild("##detail_tracks", ImVec2(0.0F, 0.0F), ImGuiChildFlags_Borders);
    {
        ScopedFont hf(state.fonts.header);
        ImGui::TextUnformatted("Pack Contents");
    }
    ImGui::Separator();

    const std::size_t row_count = !owned_tracks.empty()
        ? owned_tracks.size()
        : (!pk.track_names.empty() ? pk.track_names.size() : static_cast<std::size_t>(std::max(1U, pk.file_count)));

    if (ImGui::BeginTable(
            "##detail_track_tbl",
            4,
            ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_ScrollY)) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("#", ImGuiTableColumnFlags_WidthFixed, 44.0F);
        ImGui::TableSetupColumn("Track / File", ImGuiTableColumnFlags_WidthStretch, 1.0F);
        ImGui::TableSetupColumn("Status", ImGuiTableColumnFlags_WidthFixed, 120.0F);
        ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthFixed, 100.0F);
        ImGui::TableHeadersRow();

        for (std::size_t i = 0; i < row_count; ++i) {
            ImGui::PushID(static_cast<int>(i));
            ImGui::TableNextRow(ImGuiTableRowFlags_None, 36.0F);

            ImGui::TableSetColumnIndex(0);
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(kVecMuted, "%02zu", i + 1U);

            ImGui::TableSetColumnIndex(1);
            ImGui::AlignTextToFramePadding();
            if (i < owned_tracks.size()) {
                const auto& lt = owned_tracks[i];
                const std::string& disp = lt.relative_path.empty() ? lt.file_name : lt.relative_path;
                if (ImGui::Selectable(disp.c_str(), false, ImGuiSelectableFlags_SpanAllColumns)) {
                    std::string err;
                    if (!play_album_or_list_from(controller, state, owned_tracks, i, err)) {
                        state.buyer_feedback_error = true;
                        state.buyer_feedback = err;
                    }
                }
            } else if (i < pk.track_names.size()) {
                ImGui::TextUnformatted(pk.track_names[i].c_str());
            } else if (i == 0U && !pk.file_name.empty()) {
                ImGui::TextUnformatted(pk.file_name.c_str());
            } else {
                ImGui::TextColored(kVecMuted, "Track %zu", i + 1U);
            }

            ImGui::TableSetColumnIndex(2);
            ImGui::AlignTextToFramePadding();
            if (i < owned_tracks.size()) {
                ImGui::TextColored(kVecGreen, "%s", format_bytes_human(owned_tracks[i].size_bytes).c_str());
            } else {
                ImGui::TextColored(kVecMuted, "Remote");
            }

            ImGui::TableSetColumnIndex(3);
            if (i < owned_tracks.size()) {
                if (ImGui::Button("Play", ImVec2(-FLT_MIN, 26.0F))) {
                    std::string err;
                    if (!play_album_or_list_from(controller, state, owned_tracks, i, err)) {
                        state.buyer_feedback_error = true;
                        state.buyer_feedback = err;
                    }
                }
            } else {
                ImGui::TextColored(kVecMuted, "Buy to play");
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    ImGui::EndChild();
}

void render_storefront_view(DesktopController& controller, UiState& state) {
    const PullProgressState pull = controller.pull_progress();
    const auto stores = controller.online_stores();

    // If Store Detail view is open and the pack is still online, render Detail view
    if (!state.selected_detail_pack_id.empty()) {
        for (const auto& st : stores) {
            if (!state.selected_detail_store_id.empty() && st.store_id != state.selected_detail_store_id) {
                continue;
            }
            for (const auto& pk : st.packs) {
                if (pk.pack_id == state.selected_detail_pack_id) {
                    render_store_detail_view(controller, state, st, pk, pull);
                    return;
                }
            }
        }
    }

    // Header + Filter/Sort Bar
    ImGui::BeginChild("##sf_toolbar", ImVec2(0.0F, 0.0F), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
    if (ImGui::BeginTable("##sf_top_hdr", 2, ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("title", ImGuiTableColumnFlags_WidthStretch, 1.0F);
        ImGui::TableSetupColumn("refresh", ImGuiTableColumnFlags_WidthFixed, 100.0F);
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        {
            ScopedFont hf(state.fonts.header);
            const char* cat_title = (state.buyer_filter == BuyerMediaFilter::Music)
                ? "Music Storefront"
                : ((state.buyer_filter == BuyerMediaFilter::Movies) ? "Movies & Trailers" : "Discover Storefront");
            ImGui::TextUnformatted(cat_title);
        }
        ImGui::TableSetColumnIndex(1);
        if (ImGui::Button("Refresh", ImVec2(-FLT_MIN, 28.0F))) {
            std::string err;
            if (!controller.refresh_online_stores_now(err)) {
                state.buyer_feedback_error = true;
                state.buyer_feedback = err;
            } else {
                state.buyer_feedback.clear();
            }
        }
        ImGui::EndTable();
    }

    ImGui::Spacing();

    // Discovery Shelves (Steam-style) + Media Category + Search + Trusted Only
    {
        auto shelf_tab = [&](const char* label, DiscoveryShelf val, float w) {
            const bool active = (state.discovery_shelf == val);
            ImGui::PushStyleColor(
                ImGuiCol_Button,
                active ? ImVec4(0.18F, 0.43F, 0.85F, 1.0F) : ImVec4(0.12F, 0.14F, 0.19F, 1.0F));
            if (ImGui::Button(label, ImVec2(w, 30.0F))) {
                state.discovery_shelf = val;
            }
            ImGui::PopStyleColor();
        };
        shelf_tab("Trending", DiscoveryShelf::Trending, 96.0F);
        ImGui::SameLine(0.0F, 6.0F);
        shelf_tab("Top Rated", DiscoveryShelf::TopRated, 102.0F);
        ImGui::SameLine(0.0F, 6.0F);
        shelf_tab("New & Upcoming", DiscoveryShelf::NewUpcoming, 144.0F);
        ImGui::SameLine(0.0F, 6.0F);
        shelf_tab("Browse All", DiscoveryShelf::BrowseAll, 102.0F);

        ImGui::SameLine(0.0F, 16.0F);
        auto cat_pill = [&](const char* label, BuyerMediaFilter val) {
            const bool active = (state.buyer_filter == val);
            ImGui::PushStyleColor(
                ImGuiCol_Button,
                active ? ImVec4(0.23F, 0.51F, 0.96F, 1.0F) : ImVec4(0.14F, 0.16F, 0.21F, 1.0F));
            if (ImGui::Button(label, ImVec2(72.0F, 30.0F))) {
                state.buyer_filter = val;
            }
            ImGui::PopStyleColor();
        };
        cat_pill("All", BuyerMediaFilter::All);
        ImGui::SameLine(0.0F, 6.0F);
        cat_pill("Music", BuyerMediaFilter::Music);
        ImGui::SameLine(0.0F, 6.0F);
        cat_pill("Movies", BuyerMediaFilter::Movies);

        ImGui::SameLine(0.0F, 12.0F);
        ImGui::PushStyleColor(
            ImGuiCol_Button,
            state.trusted_only ? ImVec4(0.13F, 0.62F, 0.35F, 1.0F) : ImVec4(0.14F, 0.16F, 0.21F, 1.0F));
        if (ImGui::Button("Trusted Only", ImVec2(110.0F, 30.0F))) {
            state.trusted_only = !state.trusted_only;
        }
        ImGui::PopStyleColor();

        ImGui::SameLine(0.0F, 10.0F);
        const float clear_w = 56.0F;
        const float search_w = std::max(120.0F, ImGui::GetContentRegionAvail().x - clear_w - 8.0F);
        ImGui::SetNextItemWidth(search_w);
        ImGui::InputTextWithHint(
            "##buyer_search",
            "Search albums, movies, tags, or stores...",
            state.buyer_search_buf.data(),
            state.buyer_search_buf.size());
        ImGui::SameLine(0.0F, 6.0F);
        if (ImGui::Button("Clear", ImVec2(clear_w, 30.0F))) {
            state.buyer_search_buf[0] = '\0';
        }
    }

    // Horizontal Tag Filter Chips
    {
        static constexpr const char* kPresetFilterTags[] = {
            "Afrobeats", "Synthwave", "Lo-Fi", "Hip-Hop", "Electronic", "AI-Generated",
            "Sci-Fi", "Cyberpunk", "Anime", "Short Film", "Documentary", "AI-Cinema"
        };
        std::vector<std::string> chip_tags;
        for (const char* pt : kPresetFilterTags) {
            chip_tags.emplace_back(pt);
        }
        for (const auto& st : stores) {
            for (const auto& pk : st.packs) {
                for (const auto& tg : pk.tags) {
                    if (!contains_tag_ci(chip_tags, tg)) {
                        chip_tags.push_back(tg);
                    }
                }
            }
        }

        ImGui::Spacing();
        const bool all_tags_active = state.active_tag_filters.empty();
        ImGui::PushStyleColor(
            ImGuiCol_Button,
            all_tags_active ? ImVec4(0.23F, 0.51F, 0.96F, 1.0F) : ImVec4(0.14F, 0.16F, 0.21F, 1.0F));
        if (ImGui::SmallButton("All Tags")) {
            state.active_tag_filters.clear();
        }
        ImGui::PopStyleColor();

        const float max_x = ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x;
        for (const auto& tg : chip_tags) {
            const float btn_est_w = ImGui::CalcTextSize(tg.c_str()).x + 22.0F;
            const float last_x = ImGui::GetItemRectMax().x;
            if (last_x + btn_est_w + 8.0F < max_x) {
                ImGui::SameLine(0.0F, 6.0F);
            }
            const bool active = contains_tag_ci(state.active_tag_filters, tg);
            ImGui::PushStyleColor(
                ImGuiCol_Button,
                active ? ImVec4(0.56F, 0.30F, 0.85F, 1.0F) : ImVec4(0.14F, 0.16F, 0.21F, 1.0F));
            if (ImGui::SmallButton(tg.c_str())) {
                toggle_tag_filter(state.active_tag_filters, tg);
            }
            ImGui::PopStyleColor();
        }
    }
    ImGui::EndChild();

    ImGui::Spacing();

    if (!state.buyer_feedback.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, state.buyer_feedback_error ? kVecRed : kVecGreen);
        ImGui::TextWrapped("%s", state.buyer_feedback.c_str());
        ImGui::PopStyleColor();
        ImGui::Spacing();
    }

    // Build flattened, filtered, sorted pack card list
    struct StorePackCardItem {
        const OnlineStoreEntry* store{nullptr};
        const OnlinePackEntry* pack{nullptr};
    };

    const std::string_view search_sv(state.buyer_search_buf.data());
    std::vector<StorePackCardItem> cards;
    for (const auto& st : stores) {
        if (state.trusted_only && st.reputation_tag != "Trusted") {
            continue;
        }
        for (const auto& pk : st.packs) {
            if (pk.is_trailer) {
                continue;
            }
            const bool is_movie = (pk.media_type == "MOVIE");
            if (state.buyer_filter == BuyerMediaFilter::Music && is_movie) {
                continue;
            }
            if (state.buyer_filter == BuyerMediaFilter::Movies && !is_movie) {
                continue;
            }
            if (!state.active_tag_filters.empty()) {
                bool all_tags_match = true;
                for (const auto& req_t : state.active_tag_filters) {
                    if (!contains_tag_ci(pk.tags, req_t)) {
                        all_tags_match = false;
                        break;
                    }
                }
                if (!all_tags_match) {
                    continue;
                }
            }
            if (!search_sv.empty()) {
                bool tag_hit = false;
                for (const auto& tg : pk.tags) {
                    if (icontains(tg, search_sv)) {
                        tag_hit = true;
                        break;
                    }
                }
                const bool hit =
                    tag_hit ||
                    icontains(pk.title, search_sv) ||
                    icontains(pk.artist, search_sv) ||
                    icontains(pk.media_type, search_sv) ||
                    icontains(st.store_name, search_sv) ||
                    icontains(st.store_id, search_sv);
                if (!hit) {
                    continue;
                }
            }
            cards.push_back(StorePackCardItem{.store = &st, .pack = &pk});
        }
    }

    std::sort(cards.begin(), cards.end(), [&](const StorePackCardItem& a, const StorePackCardItem& b) {
        switch (state.discovery_shelf) {
            case DiscoveryShelf::Trending:
                if (a.pack->trending_score != b.pack->trending_score) {
                    return a.pack->trending_score > b.pack->trending_score;
                }
                if (a.pack->sales_7d != b.pack->sales_7d) {
                    return a.pack->sales_7d > b.pack->sales_7d;
                }
                if (a.store->trending_score != b.store->trending_score) {
                    return a.store->trending_score > b.store->trending_score;
                }
                return a.pack->created_at_us > b.pack->created_at_us;
            case DiscoveryShelf::TopRated: {
                const double ba = (a.pack->pack_rating_count > 0) ? a.pack->bayesian_rating : a.store->bayesian_rating;
                const double bb = (b.pack->pack_rating_count > 0) ? b.pack->bayesian_rating : b.store->bayesian_rating;
                if (ba != bb) {
                    return ba > bb;
                }
                if (a.store->rating_count != b.store->rating_count) {
                    return a.store->rating_count > b.store->rating_count;
                }
                return a.store->verified_sales_count > b.store->verified_sales_count;
            }
            case DiscoveryShelf::NewUpcoming:
                if (a.pack->created_at_us != b.pack->created_at_us) {
                    return a.pack->created_at_us > b.pack->created_at_us;
                }
                return a.pack->announced_at_unix > b.pack->announced_at_unix;
            case DiscoveryShelf::BrowseAll:
                return a.pack->title < b.pack->title;
        }
        return false;
    });

    ImGui::BeginChild("##sf_grid_scroll", ImVec2(0.0F, 0.0F), ImGuiChildFlags_None);
    if (stores.empty()) {
        ImGui::TextColored(kVecMuted, "No stores are currently online. Open Creator Studio on another node to publish.");
    } else if (cards.empty()) {
        ImGui::TextColored(kVecMuted, "No packs match the active discovery shelf, tag filters, or search query.");
    } else {
        const float avail_w = ImGui::GetContentRegionAvail().x;
        const float min_card_w = 270.0F;
        const int cols = std::clamp(static_cast<int>(avail_w / min_card_w), 1, 4);
        const float spacing_x = 14.0F;
        const float card_w = (avail_w - spacing_x * static_cast<float>(cols - 1)) / static_cast<float>(cols);

        if (ImGui::BeginTable("##sf_card_grid", cols, ImGuiTableFlags_SizingFixedSame)) {
            for (int c = 0; c < cols; ++c) {
                ImGui::TableSetupColumn("##col", ImGuiTableColumnFlags_WidthFixed, card_w);
            }
            for (std::size_t i = 0; i < cards.size(); ++i) {
                if (static_cast<int>(i % static_cast<std::size_t>(cols)) == 0) {
                    ImGui::TableNextRow();
                }
                ImGui::TableSetColumnIndex(static_cast<int>(i % static_cast<std::size_t>(cols)));

                const auto& st = *cards[i].store;
                const auto& pk = *cards[i].pack;
                const bool is_movie = (pk.media_type == "MOVIE");
                OwnedPackStatus own = controller.get_pack_ownership_status(pk.pack_id);
                if (pk.is_owned) {
                    own.is_owned = true;
                }

                ImGui::PushID(pk.pack_id.c_str());
                ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.102F, 0.114F, 0.141F, 1.0F));
                ImGui::BeginChild("##pack_card", ImVec2(card_w - 2.0F, 404.0F), ImGuiChildFlags_Borders);

                const float inner_w = ImGui::GetContentRegionAvail().x;
                const float art_h = 128.0F;
                const ImTextureID cover_tex = state.textures.get_or_load_b64("pack_" + pk.pack_id, pk.cover_art_b64);
                draw_cover_art_box(cover_tex, inner_w, art_h, is_movie, 6.0F);
                if (ImGui::IsItemClicked()) {
                    stop_active_music_preview(controller, state);
                    state.selected_detail_store_id = st.store_id;
                    state.selected_detail_pack_id = pk.pack_id;
                }

                // Media type + track count line
                {
                    ScopedFont sf(state.fonts.caption);
                    ImGui::TextColored(is_movie ? kVecPurple : kVecBlue, "%s", pk.media_type.c_str());
                    ImGui::SameLine();
                    ImGui::TextColored(
                        kVecMuted,
                        "• %u %s",
                        pk.file_count,
                        pk.file_count == 1U ? "file" : "tracks");
                }

                // Title (clickable to open Store Detail)
                {
                    ScopedFont hf(state.fonts.header);
                    if (ImGui::Selectable(pk.title.c_str(), false, ImGuiSelectableFlags_None, ImVec2(inner_w, 24.0F))) {
                        stop_active_music_preview(controller, state);
                        state.selected_detail_store_id = st.store_id;
                        state.selected_detail_pack_id = pk.pack_id;
                    }
                }

                const std::string store_label = !st.store_name.empty() ? st.store_name : short_uuid(st.store_id);
                const std::string creator = pk.artist.empty() ? store_label : pk.artist;
                ImGui::TextColored(kVecMuted, "%s", creator.c_str());

                // Compact Tag Pills (clickable)
                if (!pk.tags.empty()) {
                    ScopedFont sf(state.fonts.caption);
                    const std::size_t max_pills = std::min<std::size_t>(pk.tags.size(), 3U);
                    for (std::size_t ti = 0; ti < max_pills; ++ti) {
                        if (ti > 0U) {
                            ImGui::SameLine(0.0F, 4.0F);
                        }
                        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.15F, 0.21F, 0.31F, 1.0F));
                        if (ImGui::SmallButton(pk.tags[ti].c_str())) {
                            toggle_tag_filter(state.active_tag_filters, pk.tags[ti]);
                        }
                        ImGui::PopStyleColor();
                    }
                }

                // Reputation pill + star rating
                draw_reputation_pill(st.reputation_tag, state.fonts.caption);
                ImGui::SameLine(0.0F, 8.0F);
                draw_star_rating_badge(st.avg_rating, st.rating_count, state.fonts.caption);

                {
                    ScopedFont sf(state.fonts.caption);
                    ImGui::TextColored(
                        kVecMuted,
                        "%d verified sale%s",
                        st.verified_sales_count,
                        st.verified_sales_count == 1 ? "" : "s");
                }

                // Bottom action row pinned cleanly (Ownership-aware: NEVER show Buy when owned)
                const bool show_music_prev_bar = !own.is_owned && !is_movie && !pk.trailer_pack_id.empty();
                const float bottom_block_h = show_music_prev_bar ? 52.0F : 34.0F;
                const float rem_h = ImGui::GetContentRegionAvail().y - bottom_block_h;
                if (rem_h > 0.0F) {
                    ImGui::Dummy(ImVec2(0.0F, rem_h));
                }

                if (show_music_prev_bar) {
                    render_music_preview_progress_bar(controller, state, pk, -FLT_MIN, 12.0F);
                }

                if (own.is_owned) {
                    if (own.local_copy_present) {
                        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.13F, 0.60F, 0.34F, 1.0F));
                        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.16F, 0.72F, 0.42F, 1.0F));
                        if (ImGui::Button("Owned — Play", ImVec2(-FLT_MIN, 30.0F))) {
                            std::string err;
                            if (!play_album_or_list_from(controller, state, own.local_tracks, 0U, err)) {
                                state.buyer_feedback_error = true;
                                state.buyer_feedback = err;
                            }
                        }
                        ImGui::PopStyleColor(2);
                    } else {
                        draw_presence_badge(own.seeder_online, own.seeder_role, state.fonts.caption);
                        ImGui::SameLine(0.0F, 8.0F);
                        ImGui::BeginDisabled(pull.active || !own.seeder_online);
                        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.20F, 0.42F, 0.75F, 1.0F));
                        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.26F, 0.50F, 0.86F, 1.0F));
                        if (ImGui::Button("Re-download", ImVec2(-FLT_MIN, 30.0F))) {
                            std::string err;
                            state.buyer_feedback_error = !controller.start_redownload_and_pull(pk.pack_id, err);
                            state.buyer_feedback = state.buyer_feedback_error ? err : std::string{};
                        }
                        ImGui::PopStyleColor(2);
                        ImGui::EndDisabled();
                        set_redownload_tooltip(own);
                    }
                } else {
                    if (!pk.trailer_pack_id.empty()) {
                        if (is_movie) {
                            ImGui::BeginDisabled(pull.active);
                            if (ImGui::Button("Trailer (60s)", ImVec2(108.0F, 30.0F))) {
                                std::string err;
                                const bool started = controller.start_trailer_pull(
                                    st.seller_id,
                                    pk.trailer_pack_id,
                                    pk.title + " (Trailer)",
                                    err);
                                state.buyer_feedback_error = !started;
                                state.buyer_feedback = started ? std::string{} : err;
                                if (started) {
                                    state.pending_preview_pack_id = pk.trailer_pack_id;
                                    state.pending_preview_parent_pack_id = pk.pack_id;
                                    state.pending_preview_title = pk.title;
                                    state.pending_preview_artist = !pk.artist.empty() ? pk.artist : st.store_name;
                                    state.pending_preview_is_video = true;
                                } else {
                                    controller.push_toast("error", "Trailer Pull Failed", err, 6.0F);
                                }
                            }
                            ImGui::EndDisabled();
                        } else {
                            const bool is_playing_prev = (state.active_music_preview_pack_id == pk.pack_id);
                            const bool is_loading_prev =
                                pull.active && state.pending_preview_parent_pack_id == pk.pack_id;
                            ImGui::BeginDisabled(is_loading_prev || (pull.active && !is_playing_prev));
                            if (is_playing_prev) {
                                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.75F, 0.24F, 0.20F, 1.0F));
                                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.88F, 0.30F, 0.24F, 1.0F));
                            }
                            const char* prev_lbl = is_loading_prev
                                ? "Loading..."
                                : (is_playing_prev ? "Stop Preview" : "Preview (30s)");
                            if (ImGui::Button(prev_lbl, ImVec2(114.0F, 30.0F))) {
                                toggle_music_preview_for_pack(controller, state, st, pk);
                            }
                            if (is_playing_prev) {
                                ImGui::PopStyleColor(2);
                            }
                            ImGui::EndDisabled();
                        }
                        ImGui::SameLine(0.0F, 6.0F);
                    } else {
                        if (ImGui::Button("Tracks", ImVec2(66.0F, 30.0F))) {
                            stop_active_music_preview(controller, state);
                            state.selected_detail_store_id = st.store_id;
                            state.selected_detail_pack_id = pk.pack_id;
                        }
                        ImGui::SameLine(0.0F, 6.0F);
                    }

                    ImGui::BeginDisabled(pull.active);
                    const std::string buy_txt = "Buy " + format_usd_cents(pk.price_cents);
                    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.13F, 0.60F, 0.34F, 1.0F));
                    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.16F, 0.72F, 0.42F, 1.0F));
                    if (ImGui::Button(buy_txt.c_str(), ImVec2(-FLT_MIN, 30.0F))) {
                        stop_active_music_preview(controller, state);
                        std::string err;
                        state.buyer_feedback_error = !controller.start_buy_and_pull(
                            st.seller_id, pk.pack_id, pk.price_cents, err, pk.title);
                        state.buyer_feedback = state.buyer_feedback_error ? err : std::string{};
                    }
                    ImGui::PopStyleColor(2);
                    ImGui::EndDisabled();
                }

                ImGui::EndChild();
                ImGui::PopStyleColor();
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
    }
    ImGui::EndChild();
}

void draw_subtitle_overlay(
    ImDrawList* dl,
    ImVec2 rect_min,
    ImVec2 rect_max,
    const std::string& text,
    const UiFonts& fonts,
    int font_size_idx,
    float hud_alpha,
    bool is_fullscreen) {
    if (dl == nullptr || text.empty()) {
        return;
    }

    ImFont* font = (font_size_idx == 2 && fonts.title != nullptr)
        ? fonts.title
        : ((font_size_idx == 0 && fonts.body != nullptr) ? fonts.body : fonts.header);
    const float base_px = (font_size_idx == 0) ? 17.0F : ((font_size_idx == 2) ? 28.0F : 22.0F);
    const float font_px = is_fullscreen ? (base_px * 1.18F) : base_px;
    const float canvas_w = std::max(120.0F, rect_max.x - rect_min.x);
    const float max_wrap_w = std::max(100.0F, canvas_w * 0.84F);

    std::vector<std::string> lines;
    std::size_t start = 0;
    while (start <= text.size()) {
        const std::size_t nl = text.find('\n', start);
        if (nl == std::string::npos) {
            lines.push_back(text.substr(start));
            break;
        }
        lines.push_back(text.substr(start, nl - start));
        start = nl + 1U;
    }

    const float line_gap = 4.0F;
    float total_h = 0.0F;
    float max_line_w = 0.0F;
    std::vector<ImVec2> line_sizes;
    line_sizes.reserve(lines.size());
    for (const auto& ln : lines) {
        const ImVec2 sz = (font != nullptr)
            ? font->CalcTextSizeA(font_px, FLT_MAX, max_wrap_w, ln.c_str())
            : ImGui::CalcTextSize(ln.c_str(), nullptr, false, max_wrap_w);
        line_sizes.push_back(sz);
        max_line_w = std::max(max_line_w, sz.x);
        total_h += sz.y;
    }
    if (!lines.empty()) {
        total_h += line_gap * static_cast<float>(lines.size() - 1U);
    }

    const float bottom_clearance = (hud_alpha > 0.05F) ? (96.0F * hud_alpha + 18.0F) : 26.0F;
    const float pad_x = 14.0F;
    const float pad_y = 7.0F;
    const float center_x = (rect_min.x + rect_max.x) * 0.5F;
    const float box_bottom = rect_max.y - bottom_clearance;
    const float box_top = box_bottom - total_h - pad_y * 2.0F;

    if (max_line_w > 0.0F && box_top > rect_min.y + 8.0F) {
        dl->AddRectFilled(
            ImVec2(center_x - max_line_w * 0.5F - pad_x, box_top),
            ImVec2(center_x + max_line_w * 0.5F + pad_x, box_bottom),
            IM_COL32(8, 10, 14, 155),
            6.0F);
    }

    float cur_y = box_top + pad_y;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const ImVec2& sz = line_sizes[i];
        const ImVec2 pos(center_x - sz.x * 0.5F, cur_y);
        const char* txt_ptr = lines[i].c_str();
        constexpr int kOffsets[8][2] = {
            {-1, -1}, {0, -1}, {1, -1},
            {-1, 0},           {1, 0},
            {-1, 1},  {0, 1},  {1, 1},
        };
        for (const auto& off : kOffsets) {
            dl->AddText(
                font,
                font_px,
                ImVec2(pos.x + static_cast<float>(off[0]) * 1.5F, pos.y + static_cast<float>(off[1]) * 1.5F),
                IM_COL32(0, 0, 0, 235),
                txt_ptr,
                nullptr,
                max_wrap_w);
        }
        dl->AddText(font, font_px, pos, IM_COL32(250, 252, 255, 255), txt_ptr, nullptr, max_wrap_w);
        cur_y += sz.y + line_gap;
    }
}

void render_video_canvas_with_hud(
    HWND hwnd,
    DesktopController& controller,
    UiState& state,
    ImVec2 canvas_size,
    bool is_fullscreen) {
    const VideoPlaybackStatus v_st = controller.video_player().status();
    if (!v_st.loaded) {
        return;
    }

    if (controller.video_player().fetch_latest_frame_rgba(
            state.video_frame_serial,
            state.video_rgba_scratch,
            state.video_tex_w,
            state.video_tex_h)) {
        (void)state.textures.update_video_frame(
            state.video_rgba_scratch, state.video_tex_w, state.video_tex_h);
    }

    const float w = std::max(120.0F, canvas_size.x);
    const float h = std::max(120.0F, canvas_size.y);
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImVec2 max_pt(origin.x + w, origin.y + h);
    ImDrawList* dl = ImGui::GetWindowDrawList();

    // Cinema black backdrop
    dl->AddRectFilled(origin, max_pt, IM_COL32(6, 7, 10, 255));

    const ImTextureID vid_tex = state.textures.current_video_texture();
    if (vid_tex != 0 && v_st.width > 0 && v_st.height > 0) {
        const float aspect = static_cast<float>(v_st.width) / static_cast<float>(v_st.height);
        float draw_w = w;
        float draw_h = draw_w / aspect;
        if (draw_h > h) {
            draw_h = h;
            draw_w = draw_h * aspect;
        }
        const ImVec2 img_min(origin.x + (w - draw_w) * 0.5F, origin.y + (h - draw_h) * 0.5F);
        const ImVec2 img_max(img_min.x + draw_w, img_min.y + draw_h);
        dl->AddImage(vid_tex, img_min, img_max);
    }

    // Track mouse activity & keyboard shortcuts
    const auto now = std::chrono::steady_clock::now();
    const ImGuiIO& io = ImGui::GetIO();
    const bool mouse_in_canvas = ImGui::IsMouseHoveringRect(origin, max_pt, false);
    if (mouse_in_canvas) {
        const float dx = std::abs(io.MousePos.x - state.video_last_mouse_pos.x);
        const float dy = std::abs(io.MousePos.y - state.video_last_mouse_pos.y);
        if (dx > 1.5F || dy > 1.5F || ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            state.video_last_mouse_pos = io.MousePos;
            state.video_hud_last_activity = now;
        }
    }

    const bool modal_open = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
    const bool hud_popup_open = ImGui::IsPopupOpen("##vid_speed_popup") || ImGui::IsPopupOpen("##vid_cc_popup");
    if (!io.WantTextInput && !modal_open) {
        if (ImGui::IsKeyPressed(ImGuiKey_F, false)) {
            set_video_fullscreen(hwnd, state, !state.video_fullscreen);
            state.video_hud_last_activity = now;
        } else if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            if (state.video_fullscreen) {
                set_video_fullscreen(hwnd, state, false);
                state.video_hud_last_activity = now;
            } else if (state.video_theater_mode) {
                state.video_theater_mode = false;
                state.video_hud_last_activity = now;
            }
        } else if (ImGui::IsKeyPressed(ImGuiKey_Space, false)) {
            if (v_st.playing) {
                controller.video_player().pause();
            } else {
                (void)controller.video_player().play();
            }
            state.video_hud_last_activity = now;
        } else if (ImGui::IsKeyPressed(ImGuiKey_M, false)) {
            const bool next_mute = !v_st.muted;
            controller.video_player().set_muted(next_mute);
            controller.audio_player().set_muted(next_mute);
            state.video_hud_last_activity = now;
        }
    }

    // Double-click canvas (above bottom HUD) toggles fullscreen
    const float hud_h = 84.0F;
    const float hit_h = std::max(24.0F, h - hud_h);
    ImGui::SetCursorScreenPos(origin);
    ImGui::InvisibleButton("##vid_canvas_hit", ImVec2(w, hit_h));
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        set_video_fullscreen(hwnd, state, !state.video_fullscreen);
        state.video_hud_last_activity = now;
    }

    // Auto-hide HUD after 2.5s of inactivity in Fullscreen or Theater Mode
    const bool auto_hide_enabled = is_fullscreen || state.video_theater_mode;
    const float dt = std::clamp(io.DeltaTime, 0.001F, 0.10F);
    const float inactive_sec = std::chrono::duration<float>(now - state.video_hud_last_activity).count();
    const bool should_hide = auto_hide_enabled && v_st.playing && !hud_popup_open && inactive_sec >= 2.5F;
    if (should_hide) {
        state.video_hud_alpha = std::max(0.0F, state.video_hud_alpha - dt / 0.35F);
    } else {
        state.video_hud_alpha = std::min(1.0F, state.video_hud_alpha + dt / 0.18F);
    }

    if (is_fullscreen && state.video_hud_alpha < 0.05F) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_None);
    }

    // Subtitles overlay
    if (state.subtitles_enabled && !state.active_subtitles.empty()) {
        const std::string sub_text = state.active_subtitles.active_text_at(v_st.position_seconds);
        if (!sub_text.empty()) {
            draw_subtitle_overlay(
                dl,
                origin,
                max_pt,
                sub_text,
                state.fonts,
                state.subtitle_font_size_idx,
                state.video_hud_alpha,
                is_fullscreen);
        }
    }

    // Bottom HUD overlay
    if (state.video_hud_alpha > 0.02F) {
        const float hud_top = max_pt.y - hud_h;
        const ImU32 grad_top = IM_COL32(8, 10, 14, static_cast<int>(40.0F * state.video_hud_alpha));
        const ImU32 grad_bot = IM_COL32(8, 10, 14, static_cast<int>(220.0F * state.video_hud_alpha));
        dl->AddRectFilledMultiColor(
            ImVec2(origin.x, hud_top - 22.0F),
            max_pt,
            grad_top,
            grad_top,
            grad_bot,
            grad_bot);

        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, state.video_hud_alpha);
        ImGui::SetCursorScreenPos(ImVec2(origin.x + 12.0F, hud_top + 4.0F));
        ImGui::BeginChild(
            "##vid_hud_bar",
            ImVec2(std::max(100.0F, w - 24.0F), hud_h - 8.0F),
            ImGuiChildFlags_None,
            ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoBackground);

        if (ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem)) {
            state.video_hud_last_activity = now;
        }

        // Row 1: Seek scrubber with hover timestamp preview
        const float dur_sec = std::max(0.1F, static_cast<float>(v_st.duration_seconds));
        float seek_sec = std::clamp(static_cast<float>(v_st.position_seconds), 0.0F, dur_sec);
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::SliderFloat("##vid_hud_seek", &seek_sec, 0.0F, dur_sec, "")) {
            (void)controller.video_player().seek(static_cast<double>(seek_sec));
            state.video_hud_last_activity = now;
        }
        if (ImGui::IsItemHovered() && v_st.duration_seconds > 0.0) {
            const ImVec2 r_min = ImGui::GetItemRectMin();
            const ImVec2 r_max = ImGui::GetItemRectMax();
            const float frac = std::clamp((io.MousePos.x - r_min.x) / std::max(1.0F, r_max.x - r_min.x), 0.0F, 1.0F);
            const float hover_sec = frac * dur_sec;
            const std::string tip = format_mm_ss(hover_sec);
            const ImVec2 tip_sz = ImGui::CalcTextSize(tip.c_str());
            const float pill_w = tip_sz.x + 14.0F;
            const float pill_h = tip_sz.y + 8.0F;
            const float pill_x = std::clamp(io.MousePos.x - pill_w * 0.5F, r_min.x, std::max(r_min.x, r_max.x - pill_w));
            const float pill_y = r_min.y - pill_h - 6.0F;
            ImDrawList* fg = ImGui::GetForegroundDrawList();
            fg->AddRectFilled(
                ImVec2(pill_x, pill_y),
                ImVec2(pill_x + pill_w, pill_y + pill_h),
                IM_COL32(16, 20, 28, 240),
                4.0F);
            fg->AddRect(
                ImVec2(pill_x, pill_y),
                ImVec2(pill_x + pill_w, pill_y + pill_h),
                IM_COL32(59, 130, 246, 180),
                4.0F);
            fg->AddText(ImVec2(pill_x + 7.0F, pill_y + 4.0F), kColWhite, tip.c_str());
        }

        // Row 2: Transport, Time, Volume/Mute, Speed, CC, Theater, Fullscreen
        if (icon_transport_button(
                "vhud_pp",
                v_st.playing ? icons::draw_pause_bars : icons::draw_play_triangle,
                kColWhite,
                34.0F,
                28.0F,
                true)) {
            if (v_st.playing) {
                controller.video_player().pause();
            } else {
                (void)controller.video_player().play();
            }
            state.video_hud_last_activity = now;
        }
        ImGui::SameLine(0.0F, 6.0F);
        if (icon_transport_button(
                "vhud_mute",
                v_st.muted ? icons::draw_volume_muted_icon : icons::draw_volume_icon,
                v_st.muted ? kColRed : kColWhite,
                30.0F,
                28.0F)) {
            const bool next_mute = !v_st.muted;
            controller.video_player().set_muted(next_mute);
            controller.audio_player().set_muted(next_mute);
            state.video_hud_last_activity = now;
        }
        ImGui::SameLine(0.0F, 4.0F);
        float vol_pct = v_st.volume * 100.0F;
        ImGui::SetNextItemWidth(76.0F);
        if (ImGui::SliderFloat("##vhud_vol", &vol_pct, 0.0F, 100.0F, "%.0f%%")) {
            const float norm_vol = std::clamp(vol_pct / 100.0F, 0.0F, 1.0F);
            controller.video_player().set_volume(norm_vol);
            controller.audio_player().set_volume(norm_vol);
            state.video_hud_last_activity = now;
        }
        ImGui::SameLine(0.0F, 10.0F);
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(
            kVecText,
            "%s / %s",
            format_mm_ss(static_cast<float>(v_st.position_seconds)).c_str(),
            format_mm_ss(static_cast<float>(v_st.duration_seconds)).c_str());

        // Right-aligned controls: Speed, CC, Theater, Fullscreen, Close
        const float right_group_w = is_fullscreen ? 200.0F : 310.0F;
        const float cur_x = ImGui::GetCursorPosX();
        const float target_x = std::max(cur_x + 8.0F, ImGui::GetWindowWidth() - right_group_w);
        ImGui::SameLine();
        ImGui::SetCursorPosX(target_x);

        char speed_lbl[24]{};
        std::snprintf(speed_lbl, sizeof(speed_lbl), "%.2gx", static_cast<double>(v_st.playback_speed));
        if (ImGui::Button(speed_lbl, ImVec2(52.0F, 28.0F))) {
            ImGui::OpenPopup("##vid_speed_popup");
            state.video_hud_last_activity = now;
        }
        if (ImGui::BeginPopup("##vid_speed_popup")) {
            static constexpr float kSpeeds[] = {0.5F, 1.0F, 1.25F, 1.5F, 2.0F};
            static constexpr const char* kSpeedNames[] = {"0.5x", "1x", "1.25x", "1.5x", "2x"};
            for (int si = 0; si < 5; ++si) {
                const bool active_spd = std::abs(v_st.playback_speed - kSpeeds[si]) < 0.02F;
                if (ImGui::Selectable(kSpeedNames[si], active_spd)) {
                    controller.video_player().set_playback_speed(kSpeeds[si]);
                    state.video_hud_last_activity = now;
                }
            }
            ImGui::EndPopup();
        }

        ImGui::SameLine(0.0F, 6.0F);
        const bool cc_active = state.subtitles_enabled && !state.active_subtitles.empty();
        ImGui::PushStyleColor(
            ImGuiCol_Button,
            cc_active ? ImVec4(0.23F, 0.51F, 0.96F, 1.0F) : ImVec4(0.14F, 0.16F, 0.21F, 1.0F));
        if (ImGui::Button("CC", ImVec2(40.0F, 28.0F))) {
            ImGui::OpenPopup("##vid_cc_popup");
            state.video_hud_last_activity = now;
        }
        ImGui::PopStyleColor();
        if (ImGui::BeginPopup("##vid_cc_popup")) {
            ImGui::TextUnformatted("Subtitles (.srt / .vtt)");
            ImGui::Separator();
            ImGui::Checkbox("Enable Subtitles (CC)", &state.subtitles_enabled);
            static constexpr const char* kFontSizes[] = {"Small", "Medium", "Large"};
            ImGui::SetNextItemWidth(130.0F);
            ImGui::Combo("Size", &state.subtitle_font_size_idx, kFontSizes, 3);
            if (!state.active_subtitles.empty()) {
                ImGui::TextColored(
                    kVecGreen,
                    "Loaded: %s (%zu cues)",
                    state.active_subtitles.source_path().filename().string().c_str(),
                    state.active_subtitles.cue_count());
            } else {
                ImGui::TextColored(kVecMuted, "No subtitle file loaded");
            }
            if (ImGui::Button("Load .srt / .vtt...", ImVec2(170.0F, 28.0F))) {
                std::filesystem::path picked_sub;
                if (pick_subtitle_file_dialog(hwnd, picked_sub)) {
                    std::string sub_err;
                    if (state.active_subtitles.load_from_file(picked_sub, sub_err)) {
                        state.subtitles_enabled = true;
                        state.subtitle_feedback.clear();
                    } else {
                        state.subtitle_feedback = sub_err;
                    }
                }
            }
            if (!state.active_subtitles.empty()) {
                ImGui::SameLine();
                if (ImGui::Button("Clear", ImVec2(64.0F, 28.0F))) {
                    state.active_subtitles.clear();
                    state.subtitle_feedback.clear();
                }
            }
            if (!state.folder_subtitles.empty()) {
                ImGui::Separator();
                ImGui::TextColored(kVecMuted, "Pack Sidecars:");
                for (const auto& sp : state.folder_subtitles) {
                    const bool is_cur = (sp == state.active_subtitles.source_path());
                    if (ImGui::Selectable(sp.filename().string().c_str(), is_cur)) {
                        std::string sub_err;
                        if (state.active_subtitles.load_from_file(sp, sub_err)) {
                            state.subtitles_enabled = true;
                            state.subtitle_feedback.clear();
                        } else {
                            state.subtitle_feedback = sub_err;
                        }
                    }
                }
            }
            if (!state.subtitle_feedback.empty()) {
                ImGui::TextColored(kVecRed, "%s", state.subtitle_feedback.c_str());
            }
            ImGui::EndPopup();
        }

        if (!is_fullscreen) {
            ImGui::SameLine(0.0F, 6.0F);
            ImGui::PushStyleColor(
                ImGuiCol_Button,
                state.video_theater_mode ? ImVec4(0.23F, 0.51F, 0.96F, 1.0F) : ImVec4(0.14F, 0.16F, 0.21F, 1.0F));
            if (ImGui::Button(state.video_theater_mode ? "Exit Theater" : "Theater", ImVec2(88.0F, 28.0F))) {
                state.video_theater_mode = !state.video_theater_mode;
                state.video_hud_last_activity = now;
            }
            ImGui::PopStyleColor();
        }

        ImGui::SameLine(0.0F, 6.0F);
        if (icon_transport_button(
                "vhud_fs",
                is_fullscreen ? icons::draw_fullscreen_exit_icon : icons::draw_fullscreen_enter_icon,
                kColWhite,
                32.0F,
                28.0F)) {
            set_video_fullscreen(hwnd, state, !state.video_fullscreen);
            state.video_hud_last_activity = now;
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%s (F)", is_fullscreen ? "Exit Fullscreen" : "Fullscreen");
        }

        if (!is_fullscreen) {
            ImGui::SameLine(0.0F, 6.0F);
            if (ImGui::Button("Close", ImVec2(56.0F, 28.0F))) {
                set_video_fullscreen(hwnd, state, false);
                state.video_theater_mode = false;
                controller.video_player().unload();
                state.textures.clear_video_texture();
                state.video_frame_serial = 0;
                state.video_pane_open = false;
            }
        }

        ImGui::EndChild();
        ImGui::PopStyleVar();
    }

    ImGui::SetCursorScreenPos(ImVec2(origin.x, max_pt.y));
    ImGui::Dummy(ImVec2(w, 0.0F));
}

void render_eq_drawer(DesktopController& controller, UiState& state) {
    if (!state.show_eq_drawer) {
        return;
    }

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    constexpr float kW = 410.0F;
    constexpr float kH = 330.0F;
    ImGui::SetNextWindowPos(
        ImVec2(vp->Pos.x + vp->Size.x - 16.0F, vp->Pos.y + vp->Size.y - 96.0F),
        ImGuiCond_Always,
        ImVec2(1.0F, 1.0F));
    ImGui::SetNextWindowSize(ImVec2(kW, kH), ImGuiCond_Always);

    constexpr ImGuiWindowFlags kFlags =
        ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoCollapse |
        ImGuiWindowFlags_NoSavedSettings;

    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.086F, 0.098F, 0.125F, 0.98F));
    if (ImGui::Begin("5-Band Equalizer##eq_drawer", &state.show_eq_drawer, kFlags)) {
        bool changed_live = false;
        bool persist_now = false;

        if (ImGui::Checkbox("EQ Enabled", &state.eq_ui_settings.enabled)) {
            changed_live = true;
            persist_now = true;
        }
        ImGui::SameLine();
        ImGui::TextColored(kVecMuted, "Preset: %s", state.eq_ui_settings.preset_name.c_str());

        ImGui::Spacing();
        struct PresetBtn {
            const char* label;
            EqPreset preset;
        };
        static constexpr PresetBtn kPresets[] = {
            {"Flat", EqPreset::Flat},
            {"Bass Boost", EqPreset::BassBoost},
            {"Vocal", EqPreset::Vocal},
            {"Electronic", EqPreset::Electronic},
            {"Cinematic", EqPreset::Cinematic},
        };
        for (int i = 0; i < 5; ++i) {
            if (i > 0) {
                ImGui::SameLine(0.0F, 4.0F);
            }
            const bool active = (state.eq_ui_settings.preset_name == kPresets[i].label);
            ImGui::PushStyleColor(
                ImGuiCol_Button,
                active ? ImVec4(0.23F, 0.51F, 0.96F, 1.0F) : ImVec4(0.14F, 0.16F, 0.21F, 1.0F));
            if (ImGui::SmallButton(kPresets[i].label)) {
                const bool was_enabled = state.eq_ui_settings.enabled;
                state.eq_ui_settings = eq_preset_settings(kPresets[i].preset);
                state.eq_ui_settings.enabled = was_enabled;
                changed_live = true;
                persist_now = true;
            }
            ImGui::PopStyleColor();
        }

        ImGui::Separator();
        ImGui::Spacing();

        if (ImGui::BeginTable("##eq_sliders_tbl", 5, ImGuiTableFlags_SizingStretchSame)) {
            for (std::size_t b = 0; b < kEqBandCount; ++b) {
                ImGui::TableSetupColumn(kEqBandLabels[b], ImGuiTableColumnFlags_WidthStretch, 1.0F);
            }
            ImGui::TableNextRow();
            for (std::size_t b = 0; b < kEqBandCount; ++b) {
                ImGui::TableSetColumnIndex(static_cast<int>(b));
                ImGui::PushID(static_cast<int>(b));
                ImGui::TextColored(kVecMuted, "%+.1f", static_cast<double>(state.eq_ui_settings.band_gains_db[b]));
                if (ImGui::VSliderFloat(
                        "##band",
                        ImVec2(34.0F, 150.0F),
                        &state.eq_ui_settings.band_gains_db[b],
                        kEqMinGainDb,
                        kEqMaxGainDb,
                        "")) {
                    state.eq_ui_settings.preset_name = "Custom";
                    changed_live = true;
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) {
                    persist_now = true;
                }
                ImGui::TextUnformatted(kEqBandLabels[b]);
                ImGui::PopID();
            }
            ImGui::EndTable();
        }

        if (changed_live || persist_now) {
            controller.set_equalizer_settings(state.eq_ui_settings, persist_now);
        }
    }
    ImGui::End();
    ImGui::PopStyleColor();
}

void render_queue_drawer(DesktopController& controller, UiState& state) {
    if (!state.show_queue_drawer) {
        return;
    }

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    constexpr float kW = 390.0F;
    constexpr float kH = 360.0F;
    ImGui::SetNextWindowPos(
        ImVec2(vp->Pos.x + vp->Size.x - 16.0F, vp->Pos.y + vp->Size.y - 96.0F),
        ImGuiCond_Always,
        ImVec2(1.0F, 1.0F));
    ImGui::SetNextWindowSize(ImVec2(kW, kH), ImGuiCond_Always);

    constexpr ImGuiWindowFlags kFlags =
        ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoCollapse |
        ImGuiWindowFlags_NoSavedSettings;

    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.086F, 0.098F, 0.125F, 0.98F));
    if (ImGui::Begin("Up Next Queue##queue_drawer", &state.show_queue_drawer, kFlags)) {
        const char* rep_lbl = (state.audio_queue.repeat_mode() == RepeatMode::All)
            ? "All"
            : ((state.audio_queue.repeat_mode() == RepeatMode::One) ? "One" : "Off");
        ImGui::TextColored(
            kVecMuted,
            "%zu track(s)  |  Shuffle: %s  |  Repeat: %s",
            state.audio_queue.size(),
            state.audio_queue.shuffle() ? "On" : "Off",
            rep_lbl);
        ImGui::SameLine();
        if (!state.audio_queue.empty() && ImGui::SmallButton("Clear")) {
            controller.audio_player().stop();
            state.audio_auto_advance_armed = false;
            state.audio_queue.clear();
        }
        ImGui::Separator();

        if (state.audio_queue.empty()) {
            ImGui::TextColored(kVecMuted, "Queue is empty. Play an album or track from My Library.");
        } else {
            const auto cur_pos = state.audio_queue.current_order_pos();
            const auto ordered = state.audio_queue.ordered_tracks();
            ImGui::BeginChild("##queue_scroll", ImVec2(0.0F, 0.0F), ImGuiChildFlags_None);
            for (const auto& [pos, tr] : ordered) {
                const bool is_cur = (cur_pos.has_value() && *cur_pos == pos);
                ImGui::PushID(static_cast<int>(pos));
                const std::string disp = tr.relative_path.empty() ? tr.file_name : tr.relative_path;
                const float rem_btn_w = is_cur ? 0.0F : 28.0F;
                const float sel_w = std::max(80.0F, ImGui::GetContentRegionAvail().x - rem_btn_w - 6.0F);
                if (is_cur) {
                    ImGui::PushStyleColor(ImGuiCol_Text, kVecGreen);
                }
                char row_lbl[256]{};
                std::snprintf(row_lbl, sizeof(row_lbl), "%02zu. %s", pos + 1U, disp.c_str());
                if (ImGui::Selectable(row_lbl, is_cur, ImGuiSelectableFlags_None, ImVec2(sel_w, 24.0F))) {
                    if (state.audio_queue.jump_to_order_pos(pos)) {
                        if (const LibraryTrack* picked = state.audio_queue.current_track()) {
                            std::string err;
                            if (!start_audio_track(controller, state, *picked, err)) {
                                state.library_feedback_error = true;
                                state.library_feedback = err;
                            }
                        }
                    }
                }
                if (is_cur) {
                    ImGui::PopStyleColor();
                } else {
                    ImGui::SameLine();
                    if (ImGui::SmallButton("x")) {
                        (void)state.audio_queue.remove_at_order_pos(pos);
                        ImGui::PopID();
                        break;
                    }
                }
                ImGui::PopID();
            }
            ImGui::EndChild();
        }
    }
    ImGui::End();
    ImGui::PopStyleColor();
}

void render_library_view(HWND hwnd, DesktopController& controller, UiState& state) {
    const DesktopConfig cfg = controller.config();
    const auto tracks = controller.library_tracks();
    const auto buyer_inv = controller.buyer_invoices();
    const VideoPlaybackStatus v_st = controller.video_player().status();
    const PlaybackStatus a_st = controller.audio_player().status();

    // Header Bar
    ImGui::BeginChild("##lib_toolbar", ImVec2(0.0F, 0.0F), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
    if (ImGui::BeginTable("##lib_hdr_tbl", 4, ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("title", ImGuiTableColumnFlags_WidthFixed, 170.0F);
        ImGui::TableSetupColumn("search", ImGuiTableColumnFlags_WidthStretch, 1.0F);
        ImGui::TableSetupColumn("open", ImGuiTableColumnFlags_WidthFixed, 156.0F);
        ImGui::TableSetupColumn("scan", ImGuiTableColumnFlags_WidthFixed, 86.0F);
        ImGui::TableNextRow();

        ImGui::TableSetColumnIndex(0);
        {
            ScopedFont hf(state.fonts.header);
            ImGui::AlignTextToFramePadding();
            ImGui::Text("My Library (%zu)", tracks.size());
        }

        ImGui::TableSetColumnIndex(1);
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::InputTextWithHint(
            "##lib_search",
            "Filter tracks or albums...",
            state.library_search_buf.data(),
            state.library_search_buf.size());

        ImGui::TableSetColumnIndex(2);
        if (ImGui::Button("Open Downloads", ImVec2(-FLT_MIN, 28.0F))) {
            std::string open_err;
            if (!open_folder_in_explorer(hwnd, cfg.download_dir, open_err)) {
                state.library_feedback_error = true;
                state.library_feedback = open_err;
            }
        }

        ImGui::TableSetColumnIndex(3);
        if (ImGui::Button("Scan", ImVec2(-FLT_MIN, 28.0F))) {
            controller.rescan_library();
            state.library_feedback.clear();
        }
        ImGui::EndTable();
    }
    if (!state.library_feedback.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, state.library_feedback_error ? kVecRed : kVecGreen);
        ImGui::TextWrapped("%s", state.library_feedback.c_str());
        ImGui::PopStyleColor();
    }
    ImGui::EndChild();

    ImGui::Spacing();

    // Optional Video Player Pane
    if (state.video_pane_open && v_st.loaded && !state.video_theater_mode && !state.video_fullscreen) {
        ImGui::BeginChild("##video_pane", ImVec2(0.0F, 340.0F), ImGuiChildFlags_Borders);
        ImGui::TextColored(
            kVecPurple,
            "NOW PLAYING VIDEO  |  %s (%dx%d)",
            v_st.current_file_name.c_str(),
            v_st.width,
            v_st.height);
        const ImVec2 avail = ImGui::GetContentRegionAvail();
        render_video_canvas_with_hud(
            hwnd,
            controller,
            state,
            ImVec2(avail.x, std::max(220.0F, avail.y - 4.0F)),
            false);
        ImGui::EndChild();
        ImGui::Spacing();
    }

    // Owned packs with missing/deleted local files -> Re-download + live Store Presence
    {
        const auto owned = controller.owned_packs();
        const auto pull = controller.pull_progress();
        std::vector<OwnedPackEntry> missing_owned;
        for (const auto& op : owned.owned_packs) {
            if (!controller.get_pack_ownership_status(op.pack_id).local_copy_present) {
                missing_owned.push_back(op);
            }
        }
        if (!missing_owned.empty()) {
            ImGui::BeginChild("##lib_missing_owned", ImVec2(0.0F, 0.0F), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
            ImGui::TextColored(kVecAmber, "OWNED PACKS NOT ON DISK (%zu)", missing_owned.size());
            ImGui::Separator();
            for (const auto& op : missing_owned) {
                ImGui::PushID(("miss_" + op.pack_id).c_str());
                const OwnedPackStatus own = controller.get_pack_ownership_status(op.pack_id);
                const std::string title_lbl = op.pack_title.empty() ? short_uuid(op.pack_id) : op.pack_title;
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted(title_lbl.c_str());
                ImGui::SameLine(0.0F, 12.0F);
                draw_presence_badge(own.seeder_online, own.seeder_role, state.fonts.caption);
                ImGui::SameLine(0.0F, 12.0F);
                ImGui::BeginDisabled(pull.active || !own.seeder_online);
                if (ImGui::SmallButton("Re-download")) {
                    std::string err;
                    state.library_feedback_error = !controller.start_redownload_and_pull(op.pack_id, err);
                    state.library_feedback = state.library_feedback_error
                        ? err
                        : ("Re-downloading " + title_lbl + "...");
                }
                ImGui::EndDisabled();
                set_redownload_tooltip(own);
                ImGui::PopID();
            }
            ImGui::EndChild();
            ImGui::Spacing();
        }
    }

    // Group tracks by pack_id
    struct AlbumGroup {
        std::string pack_id;
        std::string title;
        std::string artist;
        bool has_video{false};
        std::vector<const LibraryTrack*> tracks;
    };
    std::map<std::string, AlbumGroup> groups;
    for (const auto& tr : tracks) {
        auto& g = groups[tr.pack_id];
        if (g.pack_id.empty()) {
            g.pack_id = tr.pack_id;
            g.title = !tr.pack_title.empty() ? tr.pack_title : ("Pack " + short_uuid(tr.pack_id));
            g.artist = tr.artist;
        }
        if (tr.is_video) {
            g.has_video = true;
        }
        g.tracks.push_back(&tr);
    }

    const float split_h = std::max(180.0F, ImGui::GetContentRegionAvail().y);
    if (ImGui::BeginTable("##lib_split", 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_SizingStretchProp, ImVec2(0.0F, split_h))) {
        ImGui::TableSetupColumn("albums_col", ImGuiTableColumnFlags_WidthStretch, 0.34F);
        ImGui::TableSetupColumn("tracks_col", ImGuiTableColumnFlags_WidthStretch, 0.66F);
        ImGui::TableNextRow();

        // Left: Album / Pack Selector
        ImGui::TableSetColumnIndex(0);
        ImGui::BeginChild("##lib_albums", ImVec2(0.0F, split_h - 4.0F), ImGuiChildFlags_Borders);
        ImGui::TextColored(kVecMuted, "ALBUMS & PACKS (%zu)", groups.size());
        ImGui::Separator();

        if (ImGui::Selectable("All Tracks", state.selected_library_pack_id.empty(), ImGuiSelectableFlags_None, ImVec2(0.0F, 30.0F))) {
            state.selected_library_pack_id.clear();
        }
        ImGui::Spacing();

        for (const auto& [pid, grp] : groups) {
            ImGui::PushID(pid.c_str());
            const bool selected = (state.selected_library_pack_id == pid);
            ImGui::PushStyleColor(
                ImGuiCol_ChildBg,
                selected ? ImVec4(0.15F, 0.25F, 0.44F, 0.90F) : ImVec4(0.102F, 0.114F, 0.141F, 1.0F));
            ImGui::BeginChild("##album_row", ImVec2(0.0F, 76.0F), ImGuiChildFlags_Borders);
            const ImTextureID cover_tex = state.textures.get_or_load_b64(
                "pack_" + pid, lookup_pack_cover_b64(controller, pid));
            draw_cover_art_box(cover_tex, 48.0F, 48.0F, grp.has_video, 5.0F);
            ImGui::SameLine(0.0F, 10.0F);
            ImGui::BeginGroup();
            if (ImGui::Selectable(grp.title.c_str(), selected, ImGuiSelectableFlags_None, ImVec2(0.0F, 22.0F))) {
                state.selected_library_pack_id = pid;
            }
            {
                ScopedFont sf(state.fonts.caption);
                ImGui::TextColored(
                    kVecMuted,
                    "%zu %s%s%s",
                    grp.tracks.size(),
                    grp.tracks.size() == 1U ? "file" : "tracks",
                    grp.artist.empty() ? "" : " • ",
                    grp.artist.c_str());
            }
            ImGui::EndGroup();
            ImGui::EndChild();
            ImGui::PopStyleColor();
            ImGui::PopID();
        }
        ImGui::EndChild();

        // Right: Full Multi-Track List Table
        ImGui::TableSetColumnIndex(1);
        ImGui::BeginChild("##lib_tracks", ImVec2(0.0F, split_h - 4.0F), ImGuiChildFlags_Borders);

        const std::string_view lib_search(state.library_search_buf.data());
        std::vector<const LibraryTrack*> visible_tracks;
        for (const auto& tr : tracks) {
            if (!state.selected_library_pack_id.empty() && tr.pack_id != state.selected_library_pack_id) {
                continue;
            }
            if (!lib_search.empty()) {
                const bool hit =
                    icontains(tr.file_name, lib_search) ||
                    icontains(tr.relative_path, lib_search) ||
                    icontains(tr.pack_title, lib_search) ||
                    icontains(tr.artist, lib_search);
                if (!hit) {
                    continue;
                }
            }
            visible_tracks.push_back(&tr);
        }

        // Album action bar when a single pack is selected
        if (!state.selected_library_pack_id.empty()) {
            const auto git = groups.find(state.selected_library_pack_id);
            if (git != groups.end()) {
                ScopedFont hf(state.fonts.header);
                ImGui::Text("%s", git->second.title.c_str());
            }
            if (!visible_tracks.empty()) {
                ImGui::SameLine(0.0F, 14.0F);
                if (ImGui::SmallButton("Play Album")) {
                    std::vector<LibraryTrack> album_tracks;
                    album_tracks.reserve(visible_tracks.size());
                    for (const LibraryTrack* ptr : visible_tracks) {
                        album_tracks.push_back(*ptr);
                    }
                    std::string err;
                    if (!play_album_or_list_from(controller, state, album_tracks, 0U, err)) {
                        state.library_feedback_error = true;
                        state.library_feedback = err;
                    } else {
                        state.library_feedback.clear();
                    }
                }
            }
            const BuyerInvoiceEntry* matched_inv = nullptr;
            for (const auto& inv : buyer_inv.invoices) {
                if (inv.pack_id == state.selected_library_pack_id && inv.event_type == "PACK_PURCHASE") {
                    matched_inv = &inv;
                    break;
                }
            }
            if (matched_inv != nullptr) {
                ImGui::SameLine(0.0F, 14.0F);
                if (ImGui::SmallButton("Rate Seller")) {
                    open_rate_modal(
                        state,
                        matched_inv->receipt_id,
                        matched_inv->pack_title.empty() ? state.selected_library_pack_id : matched_inv->pack_title);
                }
                ImGui::SameLine(0.0F, 6.0F);
                if (ImGui::SmallButton("Report")) {
                    open_report_modal(
                        state,
                        matched_inv->seller_id,
                        matched_inv->pack_id,
                        matched_inv->receipt_id,
                        matched_inv->pack_title.empty() ? state.selected_library_pack_id : matched_inv->pack_title);
                }
            }
            ImGui::Separator();
        } else {
            ImGui::TextColored(kVecMuted, "ALL TRACKS (%zu)", visible_tracks.size());
            ImGui::Separator();
        }

        if (visible_tracks.empty()) {
            ImGui::TextColored(kVecMuted, "No media files found in library yet. Purchase or re-download a pack from Storefront.");
        } else if (ImGui::BeginTable(
                       "##lib_tbl",
                       5,
                       ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY)) {
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableSetupColumn("#", ImGuiTableColumnFlags_WidthFixed, 40.0F);
            ImGui::TableSetupColumn("Track", ImGuiTableColumnFlags_WidthStretch, 0.56F);
            ImGui::TableSetupColumn("Album", ImGuiTableColumnFlags_WidthStretch, 0.28F);
            ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthFixed, 64.0F);
            ImGui::TableSetupColumn("Size", ImGuiTableColumnFlags_WidthFixed, 86.0F);
            ImGui::TableHeadersRow();

            for (std::size_t idx = 0; idx < visible_tracks.size(); ++idx) {
                const auto& tr = *visible_tracks[idx];
                ImGui::PushID(tr.full_path.string().c_str());
                ImGui::TableNextRow(ImGuiTableRowFlags_None, 36.0F);

                const bool is_active = tr.is_video
                    ? (v_st.loaded && v_st.current_path == tr.full_path)
                    : (a_st.loaded && a_st.current_path == tr.full_path);

                ImGui::TableSetColumnIndex(0);
                ImGui::AlignTextToFramePadding();
                ImGui::TextColored(is_active ? kVecGreen : kVecMuted, "%02zu", idx + 1U);

                ImGui::TableSetColumnIndex(1);
                ImGui::AlignTextToFramePadding();
                const std::string& track_disp = tr.relative_path.empty() ? tr.file_name : tr.relative_path;
                if (ImGui::Selectable(track_disp.c_str(), is_active, ImGuiSelectableFlags_SpanAllColumns)) {
                    std::vector<LibraryTrack> list_tracks;
                    list_tracks.reserve(visible_tracks.size());
                    for (const LibraryTrack* ptr : visible_tracks) {
                        list_tracks.push_back(*ptr);
                    }
                    std::string err;
                    if (!play_album_or_list_from(controller, state, list_tracks, idx, err)) {
                        state.library_feedback_error = true;
                        state.library_feedback = err;
                    } else {
                        state.library_feedback.clear();
                    }
                }

                ImGui::TableSetColumnIndex(2);
                ImGui::AlignTextToFramePadding();
                const std::string alb = !tr.pack_title.empty() ? tr.pack_title : short_uuid(tr.pack_id);
                ImGui::TextColored(kVecMuted, "%s", alb.c_str());

                ImGui::TableSetColumnIndex(3);
                ImGui::AlignTextToFramePadding();
                ImGui::TextColored(tr.is_video ? kVecPurple : kVecBlue, "%s", tr.is_video ? "VIDEO" : "AUDIO");

                ImGui::TableSetColumnIndex(4);
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted(format_bytes_human(tr.size_bytes).c_str());
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
        ImGui::EndChild();

        ImGui::EndTable();
    }
}

void render_seller_view(HWND hwnd, DesktopController& controller, UiState& state) {
    const bool is_open = controller.is_store_open();
    const WalletBalanceInfo bal = controller.wallet_balance();
    const std::string store_icon_b64 = controller.store_icon_b64();

    // Storefront Toggle Banner
    ImGui::BeginChild("##seller_banner", ImVec2(0.0F, 0.0F), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
    if (ImGui::BeginTable("##seller_banner_tbl", 3, ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("info", ImGuiTableColumnFlags_WidthStretch, 1.0F);
        ImGui::TableSetupColumn("icon_btn", ImGuiTableColumnFlags_WidthFixed, 130.0F);
        ImGui::TableSetupColumn("action", ImGuiTableColumnFlags_WidthFixed, 180.0F);
        ImGui::TableNextRow();

        ImGui::TableSetColumnIndex(0);
        {
            const ImTextureID store_tex = state.textures.get_or_load_b64("self_store_icon", store_icon_b64);
            if (store_tex != 0) {
                ImGui::Image(store_tex, ImVec2(42.0F, 42.0F));
            } else {
                ImDrawList* dl = ImGui::GetWindowDrawList();
                const ImVec2 p = ImGui::GetCursorScreenPos();
                icons::draw_status_dot(dl, ImVec2(p.x + 14.0F, p.y + 21.0F), 7.5F, is_open ? kColGreen : kColRed);
                ImGui::Dummy(ImVec2(28.0F, 42.0F));
            }
            ImGui::SameLine();
            ImGui::BeginGroup();
            {
                ScopedFont hf(state.fonts.header);
                ImGui::TextColored(
                    is_open ? kVecGreen : kVecRed,
                    "%s",
                    is_open ? "STORE OPEN  (Live Presence)" : "STORE CLOSED");
            }
            ImGui::TextColored(kVecMuted, "Creator Payable: %s", format_usd_cents(bal.seller_payable_cents).c_str());
            ImGui::EndGroup();
        }

        ImGui::TableSetColumnIndex(1);
        if (ImGui::Button("Store Icon...", ImVec2(-FLT_MIN, 40.0F))) {
            std::filesystem::path img_path;
            if (pick_image_file_dialog(hwnd, img_path)) {
                std::string err;
                state.seller_feedback_error = !controller.set_store_icon(img_path, err);
                state.seller_feedback = state.seller_feedback_error ? err : "Store icon updated.";
            }
        }

        ImGui::TableSetColumnIndex(2);
        if (is_open) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.75F, 0.22F, 0.17F, 1.0F));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.88F, 0.28F, 0.22F, 1.0F));
            if (ImGui::Button("CLOSE STORE", ImVec2(-FLT_MIN, 40.0F))) {
                std::string err;
                state.seller_feedback_error = !controller.seller_set_store_open(false, err);
                state.seller_feedback = state.seller_feedback_error ? err : "Store closed.";
            }
            ImGui::PopStyleColor(2);
        } else {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.14F, 0.62F, 0.34F, 1.0F));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.18F, 0.75F, 0.42F, 1.0F));
            if (ImGui::Button("OPEN STORE", ImVec2(-FLT_MIN, 40.0F))) {
                std::string err;
                state.seller_feedback_error = !controller.seller_set_store_open(true, err);
                state.seller_feedback = state.seller_feedback_error ? err : "Store is now LIVE.";
            }
            ImGui::PopStyleColor(2);
        }

        ImGui::EndTable();
    }
    ImGui::EndChild();

    ImGui::Spacing();

    const float body_h = std::max(220.0F, ImGui::GetContentRegionAvail().y);
    if (ImGui::BeginTable("##seller_split", 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_SizingStretchProp, ImVec2(0.0F, body_h))) {
        ImGui::TableSetupColumn("mount_col", ImGuiTableColumnFlags_WidthStretch, 0.50F);
        ImGui::TableSetupColumn("list_col", ImGuiTableColumnFlags_WidthStretch, 0.50F);
        ImGui::TableNextRow();

        ImGui::TableSetColumnIndex(0);
        ImGui::BeginChild("##seller_mount", ImVec2(0.0F, body_h - 4.0F), ImGuiChildFlags_Borders);
        {
            ScopedFont hf(state.fonts.header);
            ImGui::TextUnformatted("Mount Album / Pack");
        }
        ImGui::Separator();

        const float browse_btn_w = 96.0F;
        const float item_spacing = ImGui::GetStyle().ItemSpacing.x;

        ImGui::TextUnformatted("Pack Folder");
        ImGui::SetNextItemWidth(std::max(100.0F, ImGui::GetContentRegionAvail().x - browse_btn_w - item_spacing));
        ImGui::InputText("##folder_path", state.folder_path_buf.data(), state.folder_path_buf.size());
        ImGui::SameLine();
        if (ImGui::Button("Browse...", ImVec2(browse_btn_w, 0.0F))) {
            std::filesystem::path picked;
            if (pick_folder_dialog(hwnd, picked)) {
                copy_to_buf(state.folder_path_buf.data(), state.folder_path_buf.size(), picked.string());
                state.scanned_folder_preview = DesktopController::scan_supported_media_files(picked);

                DuplicatePackWarning dup_warn{};
                if (controller.check_folder_duplicate_uid(picked, dup_warn)) {
                    controller.record_duplicate_warning(std::move(dup_warn));
                    state.seller_feedback_error = true;
                    state.seller_feedback = "Duplicate Pack UID found in folder manifest.";
                } else {
                    PackManifest existing_m{};
                    if (DesktopController::read_pack_manifest(picked, existing_m)) {
                        if (!existing_m.pack_id.empty()) {
                            copy_to_buf(state.pack_id_buf.data(), state.pack_id_buf.size(), existing_m.pack_id);
                        }
                        if (!existing_m.title.empty()) {
                            copy_to_buf(state.title_buf.data(), state.title_buf.size(), existing_m.title);
                        }
                        if (!existing_m.artist.empty()) {
                            copy_to_buf(state.artist_buf.data(), state.artist_buf.size(), existing_m.artist);
                        }
                        if (existing_m.price_cents > 0) {
                            state.price_usd = static_cast<float>(existing_m.price_cents) / 100.0F;
                        }
                        state.media_type_idx = (existing_m.media_type == "MOVIE") ? 1 : 0;
                        copy_to_buf(state.desc_buf.data(), state.desc_buf.size(), existing_m.description);
                        if (!existing_m.tags.empty()) {
                            state.creator_tags = existing_m.tags;
                        }
                        state.creator_preview_track_idx = 0;
                    }
                    state.seller_feedback_error = state.scanned_folder_preview.empty();
                    state.seller_feedback = state.scanned_folder_preview.empty()
                        ? "No supported media files found in folder."
                        : ("Scanned " + std::to_string(state.scanned_folder_preview.size()) + " media file(s) ready to mount.");
                }
            }
        }

        if (!state.scanned_folder_preview.empty()) {
            ImGui::TextColored(
                kVecGreen,
                "Detected %zu supported media file(s):",
                state.scanned_folder_preview.size());
            const float preview_h = std::min(100.0F, 24.0F + static_cast<float>(state.scanned_folder_preview.size()) * 20.0F);
            ImGui::BeginChild("##folder_preview", ImVec2(0.0F, preview_h), ImGuiChildFlags_Borders);
            for (const auto& mf : state.scanned_folder_preview) {
                ImGui::Text("  %s (%s)", mf.relative_path.c_str(), format_bytes_human(mf.size_bytes).c_str());
            }
            ImGui::EndChild();
        }

        ImGui::TextUnformatted("Pack UUID");
        ImGui::SetNextItemWidth(std::max(100.0F, ImGui::GetContentRegionAvail().x - browse_btn_w - item_spacing));
        ImGui::InputText("##pack_id", state.pack_id_buf.data(), state.pack_id_buf.size());
        ImGui::SameLine();
        if (ImGui::Button("Gen ID", ImVec2(browse_btn_w, 0.0F))) {
            copy_to_buf(state.pack_id_buf.data(), state.pack_id_buf.size(), DesktopController::generate_uuid_v4());
        }

        ImGui::TextUnformatted("Title");
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::InputText("##title", state.title_buf.data(), state.title_buf.size());

        ImGui::TextUnformatted("Artist");
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::InputText("##artist", state.artist_buf.data(), state.artist_buf.size());

        ImGui::TextUnformatted("Price (USD)");
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::InputFloat("##price_usd", &state.price_usd, 1.0F, 5.0F, "%.2f");
        if (state.price_usd < 0.50F) {
            state.price_usd = 0.50F;
        }

        ImGui::TextUnformatted("Notes");
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::InputText("##desc", state.desc_buf.data(), state.desc_buf.size());

        ImGui::Spacing();
        ImGui::TextUnformatted("Media Category");
        ImGui::RadioButton("Music Pack##mt_music", &state.media_type_idx, 0);
        ImGui::SameLine();
        ImGui::RadioButton("Movie (Requires Trailer)##mt_movie", &state.media_type_idx, 1);

        ImGui::TextUnformatted("Cover Art / Poster (Optional PNG/JPG)");
        ImGui::SetNextItemWidth(std::max(100.0F, ImGui::GetContentRegionAvail().x - browse_btn_w - item_spacing));
        ImGui::InputText("##cover_art", state.cover_art_path_buf.data(), state.cover_art_path_buf.size());
        ImGui::SameLine();
        if (ImGui::Button("Image...", ImVec2(browse_btn_w, 0.0F))) {
            std::filesystem::path img;
            if (pick_image_file_dialog(hwnd, img)) {
                copy_to_buf(state.cover_art_path_buf.data(), state.cover_art_path_buf.size(), img.string());
            }
        }
        if (state.cover_art_path_buf[0] != '\0') {
            const ImTextureID preview_tex = state.textures.get_or_load_file(
                std::filesystem::path(state.cover_art_path_buf.data()));
            if (preview_tex != 0) {
                ImGui::Image(preview_tex, ImVec2(48.0F, 48.0F));
            }
        }

        const bool is_movie = (state.media_type_idx == 1);
        if (is_movie) {
            ImGui::TextColored(kVecAmber, "Mandatory Trailer Video (.mp4/.mov/.mkv/.webm, auto-capped to 60s)");
            ImGui::SetNextItemWidth(std::max(100.0F, ImGui::GetContentRegionAvail().x - browse_btn_w - item_spacing));
            ImGui::InputText("##trailer_path", state.trailer_path_buf.data(), state.trailer_path_buf.size());
            ImGui::SameLine();
            if (ImGui::Button("Trailer...", ImVec2(browse_btn_w, 0.0F))) {
                std::filesystem::path tr_vid;
                if (pick_video_file_dialog(hwnd, tr_vid)) {
                    copy_to_buf(state.trailer_path_buf.data(), state.trailer_path_buf.size(), tr_vid.string());
                }
            }
            if (state.trailer_path_buf[0] == '\0') {
                ImGui::TextColored(kVecRed, "A trailer file is required before mounting a MOVIE listing.");
            }
        } else if (state.scanned_folder_preview.size() > 1U) {
            ImGui::TextUnformatted("Preview Track (30s auto-clip)");
            if (state.creator_preview_track_idx < 0 ||
                state.creator_preview_track_idx >= static_cast<int>(state.scanned_folder_preview.size())) {
                state.creator_preview_track_idx = 0;
            }
            const char* cur_prev_name =
                state.scanned_folder_preview[static_cast<std::size_t>(state.creator_preview_track_idx)].relative_path.c_str();
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::BeginCombo("##preview_track_combo", cur_prev_name)) {
                for (int ti = 0; ti < static_cast<int>(state.scanned_folder_preview.size()); ++ti) {
                    const bool is_sel = (ti == state.creator_preview_track_idx);
                    if (ImGui::Selectable(
                            state.scanned_folder_preview[static_cast<std::size_t>(ti)].relative_path.c_str(),
                            is_sel)) {
                        state.creator_preview_track_idx = ti;
                    }
                    if (is_sel) {
                        ImGui::SetItemDefaultFocus();
                    }
                }
                ImGui::EndCombo();
            }
        }

        // Mandatory Tagging (1 to 5 tags)
        ImGui::Spacing();
        ImGui::Text("Tags (%zu / 5) — Required", state.creator_tags.size());
        {
            static constexpr const char* kMusicPresetTags[] = {
                "Afrobeats", "Synthwave", "Lo-Fi", "Hip-Hop", "Electronic", "AI-Generated"
            };
            static constexpr const char* kMoviePresetTags[] = {
                "Sci-Fi", "Cyberpunk", "Anime", "Short Film", "Documentary", "AI-Cinema"
            };
            const char* const* presets = is_movie ? kMoviePresetTags : kMusicPresetTags;
            for (int pi = 0; pi < 6; ++pi) {
                if (pi > 0 && pi != 3) {
                    ImGui::SameLine(0.0F, 6.0F);
                }
                const bool selected = contains_tag_ci(state.creator_tags, presets[pi]);
                ImGui::PushStyleColor(
                    ImGuiCol_Button,
                    selected ? ImVec4(0.56F, 0.30F, 0.85F, 1.0F) : ImVec4(0.14F, 0.16F, 0.21F, 1.0F));
                if (ImGui::SmallButton(presets[pi])) {
                    if (selected) {
                        toggle_tag_filter(state.creator_tags, presets[pi]);
                    } else if (state.creator_tags.size() < 5U) {
                        state.creator_tags.emplace_back(presets[pi]);
                    }
                }
                ImGui::PopStyleColor();
            }
        }

        ImGui::SetNextItemWidth(std::max(100.0F, ImGui::GetContentRegionAvail().x - browse_btn_w - item_spacing));
        ImGui::InputTextWithHint("##custom_tag", "Custom tag...", state.custom_tag_buf.data(), state.custom_tag_buf.size());
        ImGui::SameLine();
        ImGui::BeginDisabled(state.creator_tags.size() >= 5U);
        if (ImGui::Button("Add Tag", ImVec2(browse_btn_w, 0.0F))) {
            std::string_view tv(state.custom_tag_buf.data());
            while (!tv.empty() && tv.front() == ' ') tv.remove_prefix(1);
            while (!tv.empty() && tv.back() == ' ') tv.remove_suffix(1);
            if (!tv.empty() && tv.size() <= 32U && !contains_tag_ci(state.creator_tags, tv) &&
                state.creator_tags.size() < 5U) {
                state.creator_tags.emplace_back(tv);
                state.custom_tag_buf[0] = '\0';
            }
        }
        ImGui::EndDisabled();

        if (!state.creator_tags.empty()) {
            for (std::size_t ti = 0; ti < state.creator_tags.size(); ++ti) {
                if (ti > 0U) {
                    ImGui::SameLine(0.0F, 6.0F);
                }
                ImGui::PushID(static_cast<int>(ti));
                const std::string chip = state.creator_tags[ti] + " x";
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18F, 0.38F, 0.68F, 1.0F));
                if (ImGui::SmallButton(chip.c_str())) {
                    state.creator_tags.erase(state.creator_tags.begin() + static_cast<std::ptrdiff_t>(ti));
                    ImGui::PopStyleColor();
                    ImGui::PopID();
                    break;
                }
                ImGui::PopStyleColor();
                ImGui::PopID();
            }
        } else {
            ImGui::TextColored(kVecRed, "Select 1 to 5 tags before publishing.");
        }

        const MountProgressState mount = controller.mount_progress();
        if (state.mount_was_active && !mount.active) {
            if (mount.succeeded) {
                state.seller_feedback_error = false;
                state.seller_feedback = (mount.media_type == "MOVIE")
                    ? "Movie + 60s-capped Trailer mounted & published."
                    : "Music pack + 30s preview mounted & published.";
                copy_to_buf(state.pack_id_buf.data(), state.pack_id_buf.size(), DesktopController::generate_uuid_v4());
                state.scanned_folder_preview.clear();
            } else if (mount.cancelled) {
                state.seller_feedback_error = false;
                state.seller_feedback = "Pack mount cancelled.";
            } else if (mount.failed) {
                state.seller_feedback_error = true;
                state.seller_feedback = mount.error_message.empty() ? "Pack mount failed." : mount.error_message;
            }
        }
        state.mount_was_active = mount.active;

        ImGui::Spacing();
        const bool publish_disabled = mount.active || state.creator_tags.empty() || state.creator_tags.size() > 5U ||
            (is_movie && state.trailer_path_buf[0] == '\0');
        ImGui::BeginDisabled(publish_disabled);
        if (ImGui::Button(
                mount.active ? "Processing..." : "Mount Pack",
                ImVec2(std::min(190.0F, ImGui::GetContentRegionAvail().x), 34.0F))) {
            const auto price_cents = static_cast<std::int64_t>(std::llround(static_cast<double>(state.price_usd) * 100.0));
            std::string preview_rel;
            if (!is_movie && !state.scanned_folder_preview.empty()) {
                const int idx = std::clamp(
                    state.creator_preview_track_idx,
                    0,
                    static_cast<int>(state.scanned_folder_preview.size()) - 1);
                preview_rel = state.scanned_folder_preview[static_cast<std::size_t>(idx)].relative_path;
            }
            std::string err;
            const bool started = controller.start_seller_mount_pack_async(
                SellerMountPackRequest{
                    .pack_id = state.pack_id_buf.data(),
                    .folder_path = std::filesystem::path(state.folder_path_buf.data()),
                    .title = state.title_buf.data(),
                    .artist = state.artist_buf.data(),
                    .price_cents = price_cents,
                    .description = state.desc_buf.data(),
                    .media_type = is_movie ? "MOVIE" : "MUSIC",
                    .trailer_file_path = is_movie ? std::filesystem::path(state.trailer_path_buf.data()) : std::filesystem::path{},
                    .cover_art_path = std::filesystem::path(state.cover_art_path_buf.data()),
                    .tags = state.creator_tags,
                    .preview_track_rel_path = std::move(preview_rel),
                },
                err);
            if (!started) {
                state.seller_feedback_error = true;
                state.seller_feedback = err;
                controller.push_toast("error", "Mount Failed", err, 6.0F);
            } else {
                state.mount_was_active = true;
                state.seller_feedback_error = false;
                state.seller_feedback = "Processing media & preview in background...";
            }
        }
        ImGui::EndDisabled();

        if (mount.active) {
            ImGui::SameLine(0.0F, 10.0F);
            ImGui::BeginDisabled(mount.cancelling);
            if (ImGui::Button("Cancel", ImVec2(90.0F, 34.0F))) {
                controller.cancel_seller_mount();
            }
            ImGui::EndDisabled();
            ImGui::TextColored(kVecAmber, "%s", mount.stage_message.c_str());
        }

        if (!state.seller_feedback.empty()) {
            ImGui::Spacing();
            ImGui::PushStyleColor(ImGuiCol_Text, state.seller_feedback_error ? kVecRed : kVecGreen);
            ImGui::TextWrapped("%s", state.seller_feedback.c_str());
            ImGui::PopStyleColor();
        }
        ImGui::EndChild();

        ImGui::TableSetColumnIndex(1);
        ImGui::BeginChild("##seller_list", ImVec2(0.0F, body_h - 4.0F), ImGuiChildFlags_Borders);
        const auto packs = controller.mounted_packs();
        {
            ScopedFont hf(state.fonts.header);
            ImGui::Text("Mounted Packs (%zu)", packs.size());
        }
        ImGui::Separator();

        if (packs.empty()) {
            ImGui::TextColored(kVecMuted, "No packs mounted yet.");
        } else if (ImGui::BeginTable(
                       "##mounted_packs_tbl",
                       4,
                       ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY)) {
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableSetupColumn("Title", ImGuiTableColumnFlags_WidthStretch, 0.42F);
            ImGui::TableSetupColumn("Price", ImGuiTableColumnFlags_WidthFixed, 82.0F);
            ImGui::TableSetupColumn("Files", ImGuiTableColumnFlags_WidthFixed, 60.0F);
            ImGui::TableSetupColumn("Folder / UID", ImGuiTableColumnFlags_WidthStretch, 0.38F);
            ImGui::TableHeadersRow();

            for (const auto& p_item : packs) {
                ImGui::TableNextRow(ImGuiTableRowFlags_None, 44.0F);
                ImGui::TableSetColumnIndex(0);
                const bool item_is_movie = (p_item.media_type == "MOVIE");
                const ImTextureID thumb = state.textures.get_or_load_b64("mounted_" + p_item.pack_id, p_item.cover_art_b64);
                draw_cover_art_box(thumb, 32.0F, 32.0F, item_is_movie, 4.0F);
                ImGui::SameLine(0.0F, 8.0F);
                ImGui::BeginGroup();
                ImGui::TextUnformatted(p_item.title.c_str());
                {
                    ScopedFont sf(state.fonts.caption);
                    ImGui::TextColored(item_is_movie ? kVecPurple : kVecBlue, "%s", p_item.media_type.c_str());
                }
                ImGui::EndGroup();

                ImGui::TableSetColumnIndex(1);
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted(format_usd_cents(p_item.price_cents).c_str());

                ImGui::TableSetColumnIndex(2);
                ImGui::AlignTextToFramePadding();
                ImGui::Text("%zu", p_item.media_files.size());
                if (ImGui::IsItemHovered() && !p_item.media_files.empty()) {
                    ImGui::BeginTooltip();
                    for (const auto& mf : p_item.media_files) {
                        ImGui::Text("%s (%s)", mf.relative_path.c_str(), format_bytes_human(mf.size_bytes).c_str());
                    }
                    ImGui::EndTooltip();
                }

                ImGui::TableSetColumnIndex(3);
                ImGui::AlignTextToFramePadding();
                ImGui::Text("%s", p_item.folder_path.filename().string().c_str());
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("UID: %s\nFolder: %s", p_item.pack_id.c_str(), p_item.folder_path.string().c_str());
                }
            }
            ImGui::EndTable();
        }
        ImGui::EndChild();

        ImGui::EndTable();
    }
}

void render_sales_invoices_view(HWND hwnd, DesktopController& controller, UiState& state) {
    const SellerSalesApiResponse sales = controller.seller_sales();
    const BuyerInvoicesApiResponse invoices = controller.buyer_invoices();
    const PullProgressState pull = controller.pull_progress();

    ImGui::BeginChild("##ledger_header", ImVec2(0.0F, 0.0F), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
    if (ImGui::BeginTable("##ledger_hdr_tbl", 2, ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("summary", ImGuiTableColumnFlags_WidthStretch, 1.0F);
        ImGui::TableSetupColumn("actions", ImGuiTableColumnFlags_WidthFixed, 236.0F);
        ImGui::TableNextRow();

        ImGui::TableSetColumnIndex(0);
        {
            ScopedFont hf(state.fonts.header);
            ImGui::TextUnformatted("Sales & Invoices Ledger");
        }
        ImGui::TextColored(
            kVecMuted,
            "Seller Gross: %s (Payable 85%%: %s)  |  Buyer Spent: %s",
            format_usd_cents(sales.total_gross_cents).c_str(),
            format_usd_cents(sales.total_seller_payable_cents).c_str(),
            format_usd_cents(invoices.total_spent_cents).c_str());

        ImGui::TableSetColumnIndex(1);
        if (ImGui::Button("Refresh", ImVec2(100.0F, 32.0F))) {
            std::string err;
            state.ledger_feedback_error = !controller.refresh_sales_and_invoices_now(err);
            state.ledger_feedback = state.ledger_feedback_error ? err : "Sales & invoices refreshed.";
        }
        ImGui::SameLine();
        if (ImGui::Button("Export CSV", ImVec2(124.0F, 32.0F))) {
            std::filesystem::path csv_path;
            if (pick_save_csv_dialog(hwnd, csv_path)) {
                std::string err;
                state.ledger_feedback_error = !controller.export_ledger_csv(csv_path, err);
                state.ledger_feedback = state.ledger_feedback_error
                    ? err
                    : ("Exported CSV to " + csv_path.string());
            }
        }
        ImGui::EndTable();
    }
    if (!state.ledger_feedback.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, state.ledger_feedback_error ? kVecRed : kVecGreen);
        ImGui::TextWrapped("%s", state.ledger_feedback.c_str());
        ImGui::PopStyleColor();
    }
    ImGui::EndChild();

    ImGui::Spacing();

    const float avail_y = std::max(240.0F, ImGui::GetContentRegionAvail().y);
    const float half_y = std::max(120.0F, (avail_y - 12.0F) * 0.50F);

    ImGui::BeginChild("##seller_sales_panel", ImVec2(0.0F, half_y), ImGuiChildFlags_Borders);
    ImGui::TextColored(kVecGreen, "SELLER SALES & RE-DOWNLOAD FEES (%zu)", sales.sales.size());
    ImGui::Separator();

    if (sales.sales.empty()) {
        ImGui::TextColored(kVecMuted, "No sales recorded for this User ID yet.");
    } else if (ImGui::BeginTable(
                   "##seller_sales_tbl",
                   8,
                   ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY)) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Date (UTC)", ImGuiTableColumnFlags_WidthFixed, 165.0F);
        ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthFixed, 130.0F);
        ImGui::TableSetupColumn("Pack", ImGuiTableColumnFlags_WidthStretch, 0.34F);
        ImGui::TableSetupColumn("Buyer", ImGuiTableColumnFlags_WidthStretch, 0.20F);
        ImGui::TableSetupColumn("Gross", ImGuiTableColumnFlags_WidthFixed, 80.0F);
        ImGui::TableSetupColumn("Payable 85%", ImGuiTableColumnFlags_WidthFixed, 94.0F);
        ImGui::TableSetupColumn("Fee 15%", ImGuiTableColumnFlags_WidthFixed, 80.0F);
        ImGui::TableSetupColumn("DL #", ImGuiTableColumnFlags_WidthFixed, 52.0F);
        ImGui::TableHeadersRow();

        for (const auto& s : sales.sales) {
            ImGui::TableNextRow(ImGuiTableRowFlags_None, 34.0F);
            ImGui::TableSetColumnIndex(0);
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(s.created_at_utc.c_str());
            ImGui::TableSetColumnIndex(1);
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(s.event_type == "REDOWNLOAD_FEE" ? kVecAmber : kVecGreen, "%s", s.event_type.c_str());
            ImGui::TableSetColumnIndex(2);
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(s.pack_title.empty() ? short_uuid(s.pack_id).c_str() : s.pack_title.c_str());
            ImGui::TableSetColumnIndex(3);
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(short_uuid(s.buyer_id).c_str());
            ImGui::TableSetColumnIndex(4);
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(format_usd_cents(s.gross_amount_cents).c_str());
            ImGui::TableSetColumnIndex(5);
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(kVecGreen, "%s", format_usd_cents(s.seller_payable_cents).c_str());
            ImGui::TableSetColumnIndex(6);
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(format_usd_cents(s.platform_fee_cents).c_str());
            ImGui::TableSetColumnIndex(7);
            ImGui::AlignTextToFramePadding();
            ImGui::Text("%d", s.download_count);
        }
        ImGui::EndTable();
    }
    ImGui::EndChild();

    ImGui::Spacing();

    ImGui::BeginChild("##buyer_invoices_panel", ImVec2(0.0F, 0.0F), ImGuiChildFlags_Borders);
    ImGui::TextColored(kVecBlue, "BUYER PURCHASE & RE-DOWNLOAD INVOICES (%zu)", invoices.invoices.size());
    ImGui::Separator();

    if (invoices.invoices.empty()) {
        ImGui::TextColored(kVecMuted, "No purchases recorded for this User ID yet.");
    } else if (ImGui::BeginTable(
                   "##buyer_invoices_tbl",
                   8,
                   ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY)) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Date (UTC)", ImGuiTableColumnFlags_WidthFixed, 165.0F);
        ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthFixed, 130.0F);
        ImGui::TableSetupColumn("Pack", ImGuiTableColumnFlags_WidthStretch, 0.32F);
        ImGui::TableSetupColumn("Seller", ImGuiTableColumnFlags_WidthStretch, 0.18F);
        ImGui::TableSetupColumn("Amount", ImGuiTableColumnFlags_WidthFixed, 80.0F);
        ImGui::TableSetupColumn("DLs", ImGuiTableColumnFlags_WidthFixed, 54.0F);
        ImGui::TableSetupColumn("Free Left", ImGuiTableColumnFlags_WidthFixed, 74.0F);
        ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthFixed, 250.0F);
        ImGui::TableHeadersRow();

        for (std::size_t idx = 0; idx < invoices.invoices.size(); ++idx) {
            const auto& inv = invoices.invoices[idx];
            ImGui::PushID(static_cast<int>(idx));
            ImGui::TableNextRow(ImGuiTableRowFlags_None, 36.0F);
            ImGui::TableSetColumnIndex(0);
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(inv.created_at_utc.c_str());
            ImGui::TableSetColumnIndex(1);
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(inv.event_type.c_str());
            ImGui::TableSetColumnIndex(2);
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(inv.pack_title.empty() ? short_uuid(inv.pack_id).c_str() : inv.pack_title.c_str());
            ImGui::TableSetColumnIndex(3);
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(short_uuid(inv.seller_id).c_str());
            ImGui::TableSetColumnIndex(4);
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(format_usd_cents(inv.amount_cents).c_str());
            ImGui::TableSetColumnIndex(5);
            ImGui::AlignTextToFramePadding();
            ImGui::Text("%d", inv.download_count);
            ImGui::TableSetColumnIndex(6);
            ImGui::AlignTextToFramePadding();
            ImGui::Text("%d", inv.remaining_free_downloads);
            ImGui::TableSetColumnIndex(7);
            if (inv.event_type == "PACK_PURCHASE") {
                ImGui::BeginDisabled(pull.active);
                const char* btn_label = (inv.remaining_free_downloads > 0) ? "Re-dl (Free)" : "Re-dl (10%)";
                if (ImGui::SmallButton(btn_label)) {
                    std::string err;
                    state.ledger_feedback_error = !controller.start_redownload_and_pull(inv.pack_id, err);
                    state.ledger_feedback = state.ledger_feedback_error
                        ? err
                        : ("Started re-download for " + (inv.pack_title.empty() ? short_uuid(inv.pack_id) : inv.pack_title));
                }
                ImGui::EndDisabled();
                ImGui::SameLine(0.0F, 6.0F);
                if (ImGui::SmallButton("Rate")) {
                    open_rate_modal(
                        state,
                        inv.receipt_id,
                        inv.pack_title.empty() ? short_uuid(inv.pack_id) : inv.pack_title);
                }
                ImGui::SameLine(0.0F, 6.0F);
                if (ImGui::SmallButton("Report")) {
                    open_report_modal(
                        state,
                        inv.seller_id,
                        inv.pack_id,
                        inv.receipt_id,
                        inv.pack_title.empty() ? short_uuid(inv.pack_id) : inv.pack_title);
                }
            } else {
                ImGui::TextColored(kVecMuted, "-");
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    ImGui::EndChild();
}

void render_relay_view(DesktopController& controller, UiState& state) {
    const RelayStats rs = controller.relay_stats();
    const WalletBalanceInfo bal = controller.wallet_balance();

    ImGui::BeginChild("##relay_panel", ImVec2(0.0F, 0.0F), ImGuiChildFlags_Borders);
    {
        ScopedFont hf(state.fonts.header);
        ImGui::TextColored(kVecAmber, "Opt-In Relay Mode (Retention Engine)");
    }
    ImGui::TextColored(kVecMuted, "Seed encrypted canonical blobs only (never watermarked audio) and earn 3%% store credit.");
    ImGui::Separator();
    ImGui::Spacing();

    const float slider_w = std::clamp(ImGui::GetContentRegionAvail().x * 0.55F, 180.0F, 440.0F);
    bool changed = false;
    if (ImGui::Checkbox("Enable Opt-In Relay Seeding", &state.relay_enabled)) {
        changed = true;
    }
    ImGui::SetNextItemWidth(slider_w);
    if (ImGui::SliderInt("Max Upload Speed (kbps)", &state.relay_max_kbps, 250, 20000)) {
        changed = true;
    }
    ImGui::SetNextItemWidth(slider_w);
    if (ImGui::SliderInt("Max Disk Cache (GB)", &state.relay_max_cache_gb, 1, 100)) {
        changed = true;
    }

    if (ImGui::Button("Apply Relay Settings", ImVec2(195.0F, 34.0F)) || changed) {
        std::string err;
        state.relay_feedback_error = !controller.configure_relay(
            state.relay_enabled,
            static_cast<std::uint32_t>(state.relay_max_kbps),
            static_cast<std::uint32_t>(state.relay_max_cache_gb),
            err);
        state.relay_feedback = state.relay_feedback_error ? err : (state.relay_enabled ? "Relay active." : "Relay disabled.");
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    ImGui::Text("Status: %s", rs.enabled ? "SEEDING ACTIVE" : "DISABLED");
    ImGui::Text(
        "Cached Canonical Blobs: %zu (%llu MiB)",
        rs.cached_blobs,
        static_cast<unsigned long long>(rs.cached_bytes / (1024ULL * 1024ULL)));
    ImGui::TextColored(kVecGreen, "Live Relay Earnings: %s", format_usd_cents(bal.relay_earnings_cents).c_str());

    if (!state.relay_feedback.empty()) {
        ImGui::Spacing();
        ImGui::PushStyleColor(ImGuiCol_Text, state.relay_feedback_error ? kVecRed : kVecGreen);
        ImGui::TextWrapped("%s", state.relay_feedback.c_str());
        ImGui::PopStyleColor();
    }
    ImGui::EndChild();
}

void render_inspector_view(HWND hwnd, DesktopController& controller, UiState& state) {
    ImGui::BeginChild("##inspector_panel", ImVec2(0.0F, 0.0F), ImGuiChildFlags_Borders);
    {
        ScopedFont hf(state.fonts.header);
        ImGui::TextColored(kVecBlue, "Watermark Provenance Inspector");
    }
    ImGui::TextColored(kVecMuted, "Verify any local .wav file for an embedded 128-bit ReceiptID watermark.");
    ImGui::Separator();
    ImGui::Spacing();

    const float browse_w = 135.0F;
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    ImGui::TextUnformatted("WAV File");
    ImGui::SetNextItemWidth(std::max(140.0F, ImGui::GetContentRegionAvail().x - browse_w - spacing));
    ImGui::InputText("##inspect_wav", state.inspect_wav_buf.data(), state.inspect_wav_buf.size());
    ImGui::SameLine();
    if (ImGui::Button("Browse WAV...", ImVec2(browse_w, 0.0F))) {
        std::filesystem::path picked;
        if (pick_wav_file_dialog(hwnd, picked)) {
            copy_to_buf(state.inspect_wav_buf.data(), state.inspect_wav_buf.size(), picked.string());
            state.last_watermark = controller.verify_watermark(picked);
        }
    }

    if (ImGui::Button("Verify Watermark", ImVec2(175.0F, 34.0F))) {
        state.last_watermark = controller.verify_watermark(std::filesystem::path(state.inspect_wav_buf.data()));
    }

    ImGui::Spacing();
    if (state.last_watermark.checked) {
        ImGui::BeginChild("##wm_result", ImVec2(0.0F, 0.0F), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
        if (state.last_watermark.verified) {
            ImGui::TextColored(kVecGreen, "VERIFIED PROVENANCE");
            ImGui::Text("Embedded ReceiptID: %s", state.last_watermark.receipt_id.c_str());
            if (ImGui::Button("Copy ReceiptID")) {
                ImGui::SetClipboardText(state.last_watermark.receipt_id.c_str());
            }
        } else {
            ImGui::TextColored(kVecRed, "Unverified / No Watermark");
            ImGui::TextWrapped("%s", state.last_watermark.file_path.c_str());
        }
        ImGui::EndChild();
    }

    ImGui::EndChild();
}

void render_now_playing_bar(DesktopController& controller, UiState& state, float bar_h) {
    const PlaybackStatus a_st = controller.audio_player().status();
    const VideoPlaybackStatus v_st = controller.video_player().status();
    const bool use_video = state.now_playing_is_video && v_st.loaded;
    const bool has_media = use_video || a_st.loaded;

    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.071F, 0.078F, 0.098F, 1.0F));
    ImGui::BeginChild("##now_playing_bar", ImVec2(0.0F, bar_h), ImGuiChildFlags_Borders);

    if (ImGui::BeginTable("##np_tbl", 3, ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("meta", ImGuiTableColumnFlags_WidthFixed, 260.0F);
        ImGui::TableSetupColumn("center", ImGuiTableColumnFlags_WidthStretch, 1.0F);
        ImGui::TableSetupColumn("vol", ImGuiTableColumnFlags_WidthFixed, 300.0F);
        ImGui::TableNextRow();

        // Left: Cover thumbnail + Active track/movie title
        ImGui::TableSetColumnIndex(0);
        const ImTextureID cover_tex = !state.now_playing_pack_id.empty()
            ? state.textures.get_or_load_b64(
                  "pack_" + state.now_playing_pack_id,
                  lookup_pack_cover_b64(controller, state.now_playing_pack_id))
            : 0;
        draw_cover_art_box(cover_tex, 50.0F, 50.0F, use_video, 5.0F);
        ImGui::SameLine(0.0F, 10.0F);
        ImGui::BeginGroup();
        const std::string title_txt = use_video
            ? v_st.current_file_name
            : (a_st.loaded ? a_st.current_file_name : std::string("Nothing playing"));
        ImGui::TextUnformatted(title_txt.c_str());
        {
            ScopedFont sf(state.fonts.caption);
            if (has_media) {
                const std::string sub = !state.now_playing_pack_title.empty()
                    ? state.now_playing_pack_title
                    : (use_video ? std::string("Video Playback") : std::string("Audio Playback"));
                ImGui::TextColored(kVecMuted, "%s", sub.c_str());
            } else {
                ImGui::TextColored(kVecMuted, "Select a track in My Library");
            }
        }
        ImGui::EndGroup();

        // Center: Shuffle / Prev / Play-Pause / Stop / Next / Repeat + Interactive Seek Scrubber
        ImGui::TableSetColumnIndex(1);
        {
            const bool is_playing = use_video ? v_st.playing : a_st.playing;
            const float center_w = ImGui::GetContentRegionAvail().x;
            const float transport_w = 242.0F;
            const float offset_x = std::max(0.0F, (center_w - transport_w) * 0.5F);
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + offset_x);

            const bool shuf_on = state.audio_queue.shuffle();
            if (icon_transport_button(
                    "np_shuffle",
                    icons::draw_shuffle_icon,
                    shuf_on ? kColBlue : kColMuted,
                    32.0F,
                    30.0F)) {
                state.audio_queue.set_shuffle(!shuf_on);
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Shuffle: %s", shuf_on ? "On" : "Off");
            }
            ImGui::SameLine(0.0F, 6.0F);

            if (icon_transport_button("np_prev", icons::draw_prev_icon, kColWhite, 34.0F, 30.0F)) {
                step_playback_track(controller, state, -1);
            }
            ImGui::SameLine(0.0F, 6.0F);
            if (icon_transport_button(
                    "np_play_pause",
                    is_playing ? icons::draw_pause_bars : icons::draw_play_triangle,
                    kColWhite,
                    40.0F,
                    30.0F,
                    true)) {
                if (use_video) {
                    if (v_st.playing) {
                        controller.video_player().pause();
                    } else {
                        (void)controller.video_player().play();
                    }
                } else if (a_st.loaded) {
                    if (a_st.playing) {
                        controller.audio_player().pause();
                        state.audio_auto_advance_armed = false;
                    } else {
                        (void)controller.audio_player().play();
                        state.audio_auto_advance_armed = true;
                    }
                } else {
                    step_playback_track(controller, state, 0);
                }
            }
            ImGui::SameLine(0.0F, 6.0F);
            if (icon_transport_button("np_stop", icons::draw_stop_square, kColWhite, 34.0F, 30.0F)) {
                if (use_video) {
                    controller.video_player().stop();
                } else {
                    controller.audio_player().stop();
                    state.audio_auto_advance_armed = false;
                }
            }
            ImGui::SameLine(0.0F, 6.0F);
            if (icon_transport_button("np_next", icons::draw_next_icon, kColWhite, 34.0F, 30.0F)) {
                step_playback_track(controller, state, 1);
            }
            ImGui::SameLine(0.0F, 6.0F);

            const RepeatMode rep = state.audio_queue.repeat_mode();
            const ImU32 rep_col = (rep == RepeatMode::Off) ? kColMuted : kColBlue;
            ImGui::PushID("np_repeat");
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.14F, 0.16F, 0.21F, 1.0F));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.20F, 0.23F, 0.29F, 1.0F));
            const ImVec2 rep_pos = ImGui::GetCursorScreenPos();
            if (ImGui::Button("##rep_btn", ImVec2(32.0F, 30.0F))) {
                (void)state.audio_queue.cycle_repeat_mode();
            }
            icons::draw_repeat_icon(
                ImGui::GetWindowDrawList(),
                ImVec2(rep_pos.x + 7.0F, rep_pos.y + 6.0F),
                18.0F,
                rep_col,
                rep == RepeatMode::One);
            ImGui::PopStyleColor(2);
            ImGui::PopID();
            if (ImGui::IsItemHovered()) {
                const char* rep_txt = (rep == RepeatMode::All) ? "All" : ((rep == RepeatMode::One) ? "One" : "Off");
                ImGui::SetTooltip("Repeat: %s", rep_txt);
            }

            // Seek scrubber row
            const float pos_sec = use_video ? static_cast<float>(v_st.position_seconds) : a_st.cursor_seconds;
            const float dur_sec = use_video ? static_cast<float>(v_st.duration_seconds) : a_st.length_seconds;
            const float safe_dur = std::max(0.1F, dur_sec);

            {
                ScopedFont sf(state.fonts.caption);
                ImGui::TextColored(kVecMuted, "%s", format_mm_ss(pos_sec).c_str());
            }
            ImGui::SameLine(0.0F, 8.0F);
            float seek_val = std::clamp(pos_sec, 0.0F, safe_dur);
            const float slider_w = std::max(80.0F, ImGui::GetContentRegionAvail().x - 54.0F);
            ImGui::SetNextItemWidth(slider_w);
            ImGui::BeginDisabled(!has_media);
            if (ImGui::SliderFloat("##np_seek", &seek_val, 0.0F, safe_dur, "")) {
                if (use_video) {
                    (void)controller.video_player().seek(static_cast<double>(seek_val));
                } else {
                    (void)controller.audio_player().seek(seek_val);
                }
            }
            ImGui::EndDisabled();
            ImGui::SameLine(0.0F, 8.0F);
            {
                ScopedFont sf(state.fonts.caption);
                ImGui::TextColored(kVecMuted, "%s", format_mm_ss(dur_sec).c_str());
            }
        }

        // Right: EQ, Queue, Mute, and Volume slider
        ImGui::TableSetColumnIndex(2);
        {
            ImGui::Dummy(ImVec2(0.0F, 12.0F));
            const bool eq_active = state.show_eq_drawer || state.eq_ui_settings.enabled;
            if (icon_transport_button(
                    "np_eq",
                    icons::draw_eq_icon,
                    state.show_eq_drawer ? kColWhite : (eq_active ? kColBlue : kColMuted),
                    34.0F,
                    28.0F,
                    state.show_eq_drawer)) {
                state.show_eq_drawer = !state.show_eq_drawer;
                if (state.show_eq_drawer) {
                    state.show_queue_drawer = false;
                }
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("5-Band Equalizer (%s)", state.eq_ui_settings.preset_name.c_str());
            }
            ImGui::SameLine(0.0F, 6.0F);

            char q_lbl[32]{};
            if (state.audio_queue.empty()) {
                std::snprintf(q_lbl, sizeof(q_lbl), "Queue");
            } else {
                std::snprintf(q_lbl, sizeof(q_lbl), "Queue (%zu)", state.audio_queue.size());
            }
            ImGui::PushStyleColor(
                ImGuiCol_Button,
                state.show_queue_drawer ? ImVec4(0.23F, 0.51F, 0.96F, 1.0F) : ImVec4(0.14F, 0.16F, 0.21F, 1.0F));
            if (ImGui::Button(q_lbl, ImVec2(82.0F, 28.0F))) {
                state.show_queue_drawer = !state.show_queue_drawer;
                if (state.show_queue_drawer) {
                    state.show_eq_drawer = false;
                }
            }
            ImGui::PopStyleColor();
            ImGui::SameLine(0.0F, 8.0F);

            const bool is_muted = use_video ? v_st.muted : a_st.muted;
            if (icon_transport_button(
                    "np_mute",
                    is_muted ? icons::draw_volume_muted_icon : icons::draw_volume_icon,
                    is_muted ? kColRed : kColMuted,
                    28.0F,
                    28.0F)) {
                const bool next_mute = !is_muted;
                controller.audio_player().set_muted(next_mute);
                controller.video_player().set_muted(next_mute);
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("%s (M)", is_muted ? "Unmute" : "Mute");
            }
            ImGui::SameLine(0.0F, 6.0F);

            float vol_pct = (use_video ? v_st.volume : a_st.volume) * 100.0F;
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::SliderFloat("##np_vol", &vol_pct, 0.0F, 100.0F, "%.0f%%")) {
                const float norm_vol = std::clamp(vol_pct / 100.0F, 0.0F, 1.0F);
                controller.audio_player().set_volume(norm_vol);
                controller.video_player().set_volume(norm_vol);
            }
        }

        ImGui::EndTable();
    }

    ImGui::EndChild();
    ImGui::PopStyleColor();
}

void render_toasts(DesktopController& controller) {
    const auto toasts = controller.active_toasts();
    if (toasts.empty()) {
        return;
    }

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const auto now = std::chrono::steady_clock::now();
    constexpr float kToastWidth = 350.0F;
    constexpr float kPad = 16.0F;
    float y_offset = vp->Pos.y + vp->Size.y - 96.0F;

    constexpr ImGuiWindowFlags kToastFlags =
        ImGuiWindowFlags_NoDecoration |
        ImGuiWindowFlags_AlwaysAutoResize |
        ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoFocusOnAppearing |
        ImGuiWindowFlags_NoNav |
        ImGuiWindowFlags_NoMove;

    for (auto it = toasts.rbegin(); it != toasts.rend(); ++it) {
        const auto& toast = *it;
        const float elapsed = std::chrono::duration<float>(now - toast.created_at).count();
        const float remaining = std::max(0.0F, toast.duration_seconds - elapsed);
        const float alpha = (remaining < 1.0F) ? std::clamp(remaining, 0.0F, 1.0F) : 0.96F;

        const bool is_error = (toast.event_type == "error");
        const bool is_admin_msg = (toast.event_type == "admin_message");
        const bool is_purchase = (toast.event_type == "purchase_confirmed" || toast.event_type == "wallet_credited");
        const ImVec4 accent = is_error
            ? ImVec4(0.937F, 0.267F, 0.267F, alpha)
            : (is_admin_msg
                ? ImVec4(0.961F, 0.620F, 0.043F, alpha)
                : (is_purchase ? ImVec4(0.133F, 0.773F, 0.369F, alpha) : ImVec4(0.231F, 0.510F, 0.965F, alpha)));

        ImGui::SetNextWindowPos(
            ImVec2(vp->Pos.x + vp->Size.x - kPad, y_offset),
            ImGuiCond_Always,
            ImVec2(1.0F, 1.0F));
        ImGui::SetNextWindowSizeConstraints(ImVec2(kToastWidth, 0.0F), ImVec2(kToastWidth, 170.0F));
        ImGui::SetNextWindowBgAlpha(alpha * 0.96F);

        ImGui::PushStyleColor(ImGuiCol_Border, accent);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 8.0F);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.5F);

        char win_name[48]{};
        std::snprintf(win_name, sizeof(win_name), "##toast_%llu", static_cast<unsigned long long>(toast.id));
        if (ImGui::Begin(win_name, nullptr, kToastFlags)) {
            if (ImGui::BeginTable("##t_hdr", 2, ImGuiTableFlags_SizingStretchProp)) {
                ImGui::TableSetupColumn("t", ImGuiTableColumnFlags_WidthStretch, 1.0F);
                ImGui::TableSetupColumn("x", ImGuiTableColumnFlags_WidthFixed, 24.0F);
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                ImGui::TextColored(accent, "%s", toast.title.c_str());
                ImGui::TableSetColumnIndex(1);
                if (ImGui::SmallButton("x")) {
                    controller.dismiss_toast(toast.id);
                }
                ImGui::EndTable();
            }
            ImGui::TextWrapped("%s", toast.message.c_str());
            y_offset -= (ImGui::GetWindowHeight() + 8.0F);
        }
        ImGui::End();

        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor();
    }
}

} // namespace

void apply_kaarbit_dark_theme(float dpi_scale) {
    ImGui::StyleColorsDark();
    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowRounding = 8.0F;
    style.ChildRounding = 8.0F;
    style.FrameRounding = 6.0F;
    style.PopupRounding = 8.0F;
    style.GrabRounding = 6.0F;
    style.ScrollbarRounding = 6.0F;
    style.TabRounding = 6.0F;

    style.WindowBorderSize = 1.0F;
    style.ChildBorderSize = 1.0F;
    style.PopupBorderSize = 1.0F;

    style.WindowPadding = ImVec2(14.0F, 12.0F);
    style.FramePadding = ImVec2(10.0F, 6.0F);
    style.ItemSpacing = ImVec2(10.0F, 8.0F);
    style.CellPadding = ImVec2(10.0F, 6.0F);
    style.ScrollbarSize = 12.0F;

    ImVec4* colors = style.Colors;
    colors[ImGuiCol_WindowBg] = ImVec4(0.071F, 0.078F, 0.094F, 1.0F);       // #121418
    colors[ImGuiCol_ChildBg] = ImVec4(0.102F, 0.114F, 0.141F, 1.0F);        // #1A1D24
    colors[ImGuiCol_PopupBg] = ImVec4(0.118F, 0.133F, 0.169F, 0.98F);       // #1E222B
    colors[ImGuiCol_Border] = ImVec4(0.165F, 0.184F, 0.239F, 0.90F);        // #2A2F3D
    colors[ImGuiCol_FrameBg] = ImVec4(0.141F, 0.161F, 0.208F, 1.0F);
    colors[ImGuiCol_FrameBgHovered] = ImVec4(0.184F, 0.212F, 0.275F, 1.0F);
    colors[ImGuiCol_FrameBgActive] = ImVec4(0.220F, 0.255F, 0.329F, 1.0F);
    colors[ImGuiCol_Button] = ImVec4(0.231F, 0.510F, 0.965F, 0.90F);
    colors[ImGuiCol_ButtonHovered] = ImVec4(0.290F, 0.569F, 0.990F, 1.0F);
    colors[ImGuiCol_ButtonActive] = ImVec4(0.176F, 0.420F, 0.850F, 1.0F);
    colors[ImGuiCol_Header] = ImVec4(0.165F, 0.260F, 0.440F, 0.70F);
    colors[ImGuiCol_HeaderHovered] = ImVec4(0.200F, 0.320F, 0.540F, 0.85F);
    colors[ImGuiCol_HeaderActive] = ImVec4(0.231F, 0.510F, 0.965F, 0.95F);
    colors[ImGuiCol_TableHeaderBg] = ImVec4(0.086F, 0.098F, 0.125F, 1.0F);
    colors[ImGuiCol_TableRowBg] = ImVec4(0.0F, 0.0F, 0.0F, 0.0F);
    colors[ImGuiCol_TableRowBgAlt] = ImVec4(1.0F, 1.0F, 1.0F, 0.025F);
    colors[ImGuiCol_SliderGrab] = ImVec4(0.231F, 0.510F, 0.965F, 1.0F);
    colors[ImGuiCol_SliderGrabActive] = ImVec4(0.350F, 0.620F, 0.990F, 1.0F);
    colors[ImGuiCol_CheckMark] = ImVec4(0.133F, 0.773F, 0.369F, 1.0F);
    colors[ImGuiCol_Separator] = ImVec4(0.165F, 0.184F, 0.239F, 0.90F);
    colors[ImGuiCol_Text] = ImVec4(0.945F, 0.961F, 0.976F, 1.0F);

    if (dpi_scale > 0.0F && std::abs(dpi_scale - 1.0F) > 0.01F) {
        style.ScaleAllSizes(dpi_scale);
    }
}

void load_kaarbit_fonts(float dpi_scale, UiFonts& out_fonts) {
    ImGuiIO& io = ImGui::GetIO();
    const float scale = (dpi_scale > 0.5F) ? dpi_scale : 1.0F;

    std::filesystem::path font_dir = "C:/Windows/Fonts";
    char* windir = nullptr;
    std::size_t windir_len = 0;
    if (_dupenv_s(&windir, &windir_len, "WINDIR") == 0 && windir != nullptr) {
        font_dir = std::filesystem::path(windir) / "Fonts";
        std::free(windir);
    }

    std::error_code ec;
    const auto regular_ttf = font_dir / "segoeui.ttf";
    const auto semibold_ttf = font_dir / "seguisb.ttf";
    const auto fallback_ttf = font_dir / "arial.ttf";

    std::filesystem::path body_path;
    if (std::filesystem::exists(regular_ttf, ec)) {
        body_path = regular_ttf;
    } else if (std::filesystem::exists(fallback_ttf, ec)) {
        body_path = fallback_ttf;
    }

    const std::filesystem::path bold_path = std::filesystem::exists(semibold_ttf, ec) ? semibold_ttf : body_path;

    if (!body_path.empty()) {
        const std::string body_str = body_path.string();
        const std::string bold_str = bold_path.string();
        out_fonts.body = io.Fonts->AddFontFromFileTTF(body_str.c_str(), 15.5F * scale);
        out_fonts.header = io.Fonts->AddFontFromFileTTF(bold_str.c_str(), 19.5F * scale);
        out_fonts.title = io.Fonts->AddFontFromFileTTF(bold_str.c_str(), 23.0F * scale);
        out_fonts.caption = io.Fonts->AddFontFromFileTTF(body_str.c_str(), 13.0F * scale);
        io.FontDefault = out_fonts.body;
    } else {
        out_fonts.body = io.Fonts->AddFontDefault();
        out_fonts.header = out_fonts.body;
        out_fonts.title = out_fonts.body;
        out_fonts.caption = out_fonts.body;
    }
}

void init_ui_state(
    UiState& state,
    const DesktopController& controller,
    ID3D11Device* device,
    ID3D11DeviceContext* context) {
    state.textures.init(device, context);
    if (const auto icon_path = find_brand_icon_path(); !icon_path.empty()) {
        state.brand_icon_tex = state.textures.get_or_load_file(icon_path);
    }
    sync_ui_buffers_from_controller(state, controller);
    state.video_hud_last_activity = std::chrono::steady_clock::now();
    copy_to_buf(state.pack_id_buf.data(), state.pack_id_buf.size(), DesktopController::generate_uuid_v4());
    copy_to_buf(state.title_buf.data(), state.title_buf.size(), "Midnight Synth Pack");
    copy_to_buf(state.artist_buf.data(), state.artist_buf.size(), controller.config().user_handle);
}

void shutdown_ui_state(UiState& state) {
    state.brand_icon_tex = 0;
    state.textures.shutdown();
}

void render_ui_frame(HWND hwnd, DesktopController& controller, UiState& state) {
    // Surface async video decode/load errors as visible UI toasts
    {
        std::string vid_err;
        if (controller.video_player().consume_last_error(vid_err)) {
            controller.push_toast("error", "Video Preview Error", vid_err, 8.0F);
            if (state.video_fullscreen) {
                set_video_fullscreen(hwnd, state, false);
            }
            state.video_pane_open = false;
            state.video_theater_mode = false;
            state.textures.clear_video_texture();
            state.video_frame_serial = 0;
            state.library_feedback_error = true;
            state.library_feedback = vid_err;
            state.buyer_feedback_error = true;
            state.buyer_feedback = vid_err;
        }
    }

    // Auto-stop active 30s music preview when it reaches 30.0s or ends
    if (!state.active_music_preview_pack_id.empty()) {
        const PlaybackStatus a_st = controller.audio_player().status();
        if (!a_st.loaded || (!a_st.playing && !a_st.paused) || a_st.at_end || a_st.cursor_seconds >= 30.0F) {
            stop_active_music_preview(controller, state);
        }
    }

    // Auto-audition pulled 30s Music / 60s Movie previews with secondary playback cap
    if (!state.pending_preview_pack_id.empty()) {
        const PullProgressState pull = controller.pull_progress();
        if (!pull.active && pull.pack_id == state.pending_preview_pack_id) {
            if (pull.succeeded) {
                std::filesystem::path preview_path = controller.find_local_preview_file(
                    state.pending_preview_parent_pack_id,
                    state.pending_preview_pack_id,
                    state.pending_preview_is_video);
                if (preview_path.empty() && !pull.final_path.empty()) {
                    preview_path = std::filesystem::path(pull.final_path);
                }
                if (!preview_path.empty()) {
                    std::string err;
                    if (state.pending_preview_is_video) {
                        LibraryTrack dummy_tr{};
                        dummy_tr.pack_id = state.pending_preview_pack_id;
                        dummy_tr.full_path = preview_path;
                        dummy_tr.pack_title = state.pending_preview_title.empty()
                            ? "Trailer Preview (60s cap)"
                            : (state.pending_preview_title + " (Trailer)");
                        dummy_tr.artist = state.pending_preview_artist;
                        dummy_tr.is_video = true;
                        if (load_video_with_sidecars(controller, state, dummy_tr, err, 60.0)) {
                            state.video_theater_mode = true;
                        } else {
                            controller.push_toast("error", "Video Preview Error", err, 8.0F);
                        }
                    } else {
                        const std::string target_pack_id = !state.pending_preview_parent_pack_id.empty()
                            ? state.pending_preview_parent_pack_id
                            : state.pending_preview_pack_id;
                        if (!start_music_preview_from_file(
                                controller,
                                state,
                                target_pack_id,
                                state.pending_preview_pack_id,
                                state.pending_preview_title,
                                state.pending_preview_artist,
                                preview_path,
                                err)) {
                            controller.push_toast("error", "Music Preview Error", err, 6.0F);
                        }
                    }
                } else {
                    controller.push_toast(
                        "error",
                        "Preview Unavailable",
                        "Preview file was pulled but no playable media file was found.",
                        6.0F);
                }
            } else if (pull.failed) {
                const std::string msg = pull.status_message.empty()
                    ? "Failed to pull preview from seeder."
                    : pull.status_message;
                state.buyer_feedback_error = true;
                state.buyer_feedback = msg;
                controller.push_toast("error", "Preview Failed", msg, 7.0F);
            }
            state.pending_preview_pack_id.clear();
            state.pending_preview_parent_pack_id.clear();
            state.pending_preview_title.clear();
            state.pending_preview_artist.clear();
        }
    }

    // Auto-advance audio queue when current track finishes naturally
    if (!state.now_playing_is_video && state.audio_auto_advance_armed) {
        const PlaybackStatus a_st = controller.audio_player().status();
        if (a_st.loaded && !a_st.playing && !a_st.paused && a_st.at_end) {
            const LibraryTrack* next_tr = state.audio_queue.next(false);
            if (next_tr != nullptr) {
                std::string err;
                if (!start_audio_track(controller, state, *next_tr, err)) {
                    state.audio_auto_advance_armed = false;
                    state.library_feedback_error = true;
                    state.library_feedback = err;
                }
            } else {
                state.audio_auto_advance_armed = false;
            }
        }
    }

    const VideoPlaybackStatus v_st = controller.video_player().status();
    if (state.video_fullscreen && !v_st.loaded) {
        set_video_fullscreen(hwnd, state, false);
    }

    const ImGuiViewport* vp = ImGui::GetMainViewport();

    // Dedicated Borderless Fullscreen Video mode
    if (state.video_fullscreen && v_st.loaded) {
        ImGui::SetNextWindowPos(vp->Pos);
        ImGui::SetNextWindowSize(vp->Size);

        constexpr ImGuiWindowFlags kFsFlags =
            ImGuiWindowFlags_NoTitleBar |
            ImGuiWindowFlags_NoResize |
            ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_NoCollapse |
            ImGuiWindowFlags_NoScrollbar |
            ImGuiWindowFlags_NoScrollWithMouse;

        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0F);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0F, 0.0F));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0F);
        ImGui::Begin("##kaarbit_video_fullscreen", nullptr, kFsFlags);
        ImGui::PopStyleVar(3);

        render_video_canvas_with_hud(hwnd, controller, state, vp->Size, true);

        ImGui::End();
        render_toasts(controller);
        return;
    }

    ImGui::SetNextWindowPos(vp->Pos);
    ImGui::SetNextWindowSize(vp->Size);

    constexpr ImGuiWindowFlags kRootFlags =
        ImGuiWindowFlags_NoTitleBar |
        ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoCollapse |
        ImGuiWindowFlags_NoBringToFrontOnFocus;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0F);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0F, 10.0F));
    ImGui::Begin("##kaarbit_root", nullptr, kRootFlags);
    ImGui::PopStyleVar(2);

    render_config_modal(hwnd, controller, state);
    render_duplicate_uid_modal(controller);
    render_rate_and_report_modals(controller, state);

    const float now_playing_h = 80.0F;
    const float spacing_y = ImGui::GetStyle().ItemSpacing.y;
    const float workspace_h = std::max(260.0F, ImGui::GetContentRegionAvail().y - now_playing_h - spacing_y);
    const float ui_scale = (state.dpi_scale > 0.5F) ? state.dpi_scale : 1.0F;
    const float sidebar_w = std::max(264.0F, 272.0F * ui_scale);

    if (ImGui::BeginTable("##app_shell_split", 2, ImGuiTableFlags_SizingStretchProp, ImVec2(0.0F, workspace_h))) {
        ImGui::TableSetupColumn("sidebar", ImGuiTableColumnFlags_WidthFixed, sidebar_w);
        ImGui::TableSetupColumn("main", ImGuiTableColumnFlags_WidthStretch, 1.0F);
        ImGui::TableNextRow();

        ImGui::TableSetColumnIndex(0);
        render_sidebar(controller, state, sidebar_w, workspace_h);

        ImGui::TableSetColumnIndex(1);
        ImGui::BeginChild("##main_content_area", ImVec2(0.0F, workspace_h), ImGuiChildFlags_None);
        render_admin_notice_banners(controller);
        render_pull_progress_banner(controller, state);

        if (state.video_theater_mode && state.video_pane_open && v_st.loaded) {
            const ImVec2 avail = ImGui::GetContentRegionAvail();
            render_video_canvas_with_hud(
                hwnd,
                controller,
                state,
                ImVec2(avail.x, std::max(240.0F, avail.y - 4.0F)),
                false);
        } else {
            switch (state.active_tab) {
                case ActiveTab::Storefront:
                    render_storefront_view(controller, state);
                    break;
                case ActiveTab::MyLibrary:
                    render_library_view(hwnd, controller, state);
                    break;
                case ActiveTab::CreatorStudio:
                    render_seller_view(hwnd, controller, state);
                    break;
                case ActiveTab::SalesInvoices:
                    render_sales_invoices_view(hwnd, controller, state);
                    break;
                case ActiveTab::Relay:
                    render_relay_view(controller, state);
                    break;
                case ActiveTab::Inspector:
                    render_inspector_view(hwnd, controller, state);
                    break;
            }
        }
        ImGui::EndChild();

        ImGui::EndTable();
    }

    render_now_playing_bar(controller, state, now_playing_h);

    ImGui::End();

    // Floating drawers & non-blocking toast notifications
    render_eq_drawer(controller, state);
    render_queue_drawer(controller, state);
    render_toasts(controller);
}

} // namespace desktop::ui
