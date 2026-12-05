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
    const int mins = total / 60;
    const int secs = total % 60;
    char buf[16]{};
    std::snprintf(buf, sizeof(buf), "%02d:%02d", mins, secs);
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
    state.relay_enabled = rs.enabled;
    state.relay_max_kbps = static_cast<int>(rs.max_upload_kbps > 0U ? rs.max_upload_kbps : 2000U);
    state.relay_max_cache_gb = static_cast<int>(rs.max_cache_gb > 0U ? rs.max_cache_gb : 5U);
}

bool play_library_track(
    DesktopController& controller,
    UiState& state,
    const LibraryTrack& tr,
    std::string& out_error) {
    if (tr.is_video) {
        controller.audio_player().stop();
        if (!controller.video_player().load_file(tr.full_path, out_error)) {
            return false;
        }
        state.video_frame_serial = 0;
        state.video_pane_open = true;
        (void)controller.video_player().play();
        state.now_playing_pack_id = tr.pack_id;
        state.now_playing_pack_title = tr.pack_title.empty() ? short_uuid(tr.pack_id) : tr.pack_title;
        state.now_playing_artist = tr.artist;
        state.now_playing_is_video = true;
        return true;
    }

    controller.video_player().pause();
    if (!controller.audio_player().load_file(tr.full_path, out_error)) {
        return false;
    }
    (void)controller.audio_player().play();
    state.now_playing_pack_id = tr.pack_id;
    state.now_playing_pack_title = tr.pack_title.empty() ? short_uuid(tr.pack_id) : tr.pack_title;
    state.now_playing_artist = tr.artist;
    state.now_playing_is_video = false;
    return true;
}

void step_playback_track(DesktopController& controller, UiState& state, int delta) {
    const auto tracks = controller.library_tracks();
    if (tracks.empty()) {
        return;
    }
    const auto a_st = controller.audio_player().status();
    const auto v_st = controller.video_player().status();
    const std::filesystem::path cur_path = state.now_playing_is_video ? v_st.current_path : a_st.current_path;

    int cur_idx = -1;
    for (int i = 0; i < static_cast<int>(tracks.size()); ++i) {
        if (tracks[static_cast<std::size_t>(i)].full_path == cur_path) {
            cur_idx = i;
            break;
        }
    }

    const int n = static_cast<int>(tracks.size());
    const int next_idx = (cur_idx < 0)
        ? 0
        : ((cur_idx + delta + n) % n);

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

    ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, ImVec2(0.0F, 0.5F));
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const float btn_h = 38.0F;
    const std::string padded = std::string("       ") + label;
    const bool clicked = ImGui::Button(padded.c_str(), ImVec2(-FLT_MIN, btn_h));
    const ImVec2 max_pt = ImGui::GetItemRectMax();

    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (active) {
        dl->AddRectFilled(
            ImVec2(pos.x, pos.y + 6.0F),
            ImVec2(pos.x + 3.5F, pos.y + btn_h - 6.0F),
            kColBlue,
            2.0F);
    }
    if (draw_icon != nullptr) {
        draw_icon(dl, ImVec2(pos.x + 12.0F, pos.y + (btn_h - 18.0F) * 0.5F), 18.0F, active ? kColWhite : kColMuted);
    }
    if (badge_dot_col != 0U) {
        icons::draw_status_dot(dl, ImVec2(max_pt.x - 14.0F, pos.y + btn_h * 0.5F), 4.5F, badge_dot_col);
    } else if (right_badge != nullptr && right_badge[0] != '\0') {
        const ImVec2 bsz = ImGui::CalcTextSize(right_badge);
        dl->AddText(
            ImVec2(max_pt.x - bsz.x - 12.0F, pos.y + (btn_h - bsz.y) * 0.5F),
            active ? kColWhite : kColMuted,
            right_badge);
    }

    ImGui::PopStyleVar();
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

    if (state.copy_id_feedback_timer > 0.0F) {
        state.copy_id_feedback_timer = std::max(0.0F, state.copy_id_feedback_timer - ImGui::GetIO().DeltaTime);
    }

    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.055F, 0.063F, 0.078F, 1.0F));
    ImGui::BeginChild("##left_sidebar", ImVec2(sidebar_w, avail_h), ImGuiChildFlags_Borders);

    // Brand Header
    {
        ScopedFont f(state.fonts.title);
        ImGui::TextColored(kVecText, "KAARBIT");
    }
    ImGui::SameLine();
    {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 p = ImGui::GetCursorScreenPos();
        icons::draw_status_dot(dl, ImVec2(p.x + 8.0F, p.y + 11.0F), 4.5F, connected ? kColGreen : kColRed);
        ImGui::Dummy(ImVec2(14.0F, 20.0F));
        ImGui::SameLine(0.0F, 4.0F);
        ScopedFont sf(state.fonts.caption);
        ImGui::TextColored(connected ? kVecGreen : kVecRed, "%s", connected ? "ONLINE" : "OFFLINE");
    }
    ImGui::TextColored(kVecMuted, "Profile: %s", cfg.profile_name.c_str());
    ImGui::Spacing();

    // Account & Wallet Card
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.094F, 0.106F, 0.137F, 1.0F));
    ImGui::BeginChild("##sidebar_wallet", ImVec2(0.0F, 0.0F), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
    ImGui::Text("%s", cfg.user_handle.c_str());
    {
        ScopedFont sf(state.fonts.caption);
        const char* role_tag = store_open ? "SELLER LIVE" : (rs.enabled ? "RELAY ACTIVE" : "BUYER");
        ImGui::TextColored(store_open ? kVecGreen : (rs.enabled ? kVecAmber : kVecBlue), "%s", role_tag);
    }
    ImGui::Spacing();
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

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    // Main Navigation
    if (sidebar_nav_button(
            "nav_store",
            "Storefront",
            state.active_tab == ActiveTab::Storefront && state.buyer_filter == BuyerMediaFilter::All,
            icons::draw_store_icon)) {
        state.active_tab = ActiveTab::Storefront;
        state.buyer_filter = BuyerMediaFilter::All;
        state.selected_detail_pack_id.clear();
    }
    if (sidebar_nav_button(
            "nav_music",
            "Music",
            state.active_tab == ActiveTab::Storefront && state.buyer_filter == BuyerMediaFilter::Music,
            icons::draw_music_icon)) {
        state.active_tab = ActiveTab::Storefront;
        state.buyer_filter = BuyerMediaFilter::Music;
        state.selected_detail_pack_id.clear();
    }
    if (sidebar_nav_button(
            "nav_movies",
            "Movies",
            state.active_tab == ActiveTab::Storefront && state.buyer_filter == BuyerMediaFilter::Movies,
            icons::draw_movie_icon)) {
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
            0U,
            lib_badge)) {
        state.active_tab = ActiveTab::MyLibrary;
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    if (sidebar_nav_button(
            "nav_creator",
            "Creator Studio",
            state.active_tab == ActiveTab::CreatorStudio,
            icons::draw_upload_icon,
            store_open ? kColGreen : 0U)) {
        state.active_tab = ActiveTab::CreatorStudio;
    }
    if (sidebar_nav_button(
            "nav_ledger",
            "Sales & Invoices",
            state.active_tab == ActiveTab::SalesInvoices,
            icons::draw_ledger_icon)) {
        state.active_tab = ActiveTab::SalesInvoices;
        std::string err;
        (void)controller.refresh_sales_and_invoices_now(err);
    }
    if (sidebar_nav_button(
            "nav_relay",
            "Relay Mode",
            state.active_tab == ActiveTab::Relay,
            icons::draw_relay_icon,
            rs.enabled ? kColAmber : 0U)) {
        state.active_tab = ActiveTab::Relay;
    }
    if (sidebar_nav_button(
            "nav_inspect",
            "Watermark Check",
            state.active_tab == ActiveTab::Inspector,
            icons::draw_shield_icon)) {
        state.active_tab = ActiveTab::Inspector;
    }

    // Bottom pinned Config & Reset
    const float footer_h = 84.0F;
    const float remaining_y = ImGui::GetContentRegionAvail().y - footer_h;
    if (remaining_y > 0.0F) {
        ImGui::Dummy(ImVec2(0.0F, remaining_y));
    }
    ImGui::Separator();
    ImGui::Spacing();

    if (sidebar_nav_button("nav_config", "Config", state.show_settings_popup, icons::draw_settings_icon)) {
        sync_ui_buffers_from_controller(state, controller);
        state.settings_feedback.clear();
        state.settings_feedback_error = false;
        state.show_settings_popup = true;
        state.open_config_modal = true;
    }
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.45F, 0.14F, 0.14F, 0.85F));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.62F, 0.19F, 0.19F, 1.0F));
    if (ImGui::Button("Reset Profile", ImVec2(-FLT_MIN, 30.0F))) {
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
    const auto lib_tracks = controller.library_tracks();
    std::vector<LibraryTrack> owned_tracks;
    for (const auto& lt : lib_tracks) {
        if (lt.pack_id == pk.pack_id) {
            owned_tracks.push_back(lt);
        }
    }

    if (ImGui::Button("<- Back to Storefront", ImVec2(170.0F, 32.0F))) {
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

        ImGui::Spacing();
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
        if (is_movie && !pk.trailer_pack_id.empty()) {
            ImGui::SameLine(0.0F, 10.0F);
            if (ImGui::Button("Watch Trailer", ImVec2(140.0F, 36.0F))) {
                std::string err;
                state.buyer_feedback_error = !controller.start_trailer_pull(
                    st.seller_id, pk.trailer_pack_id, pk.title + " (Trailer)", err);
                state.buyer_feedback = state.buyer_feedback_error ? err : std::string{};
            }
        }
        ImGui::EndDisabled();

        if (!owned_tracks.empty()) {
            ImGui::SameLine(0.0F, 12.0F);
            ImGui::TextColored(kVecGreen, "In Your Library (%zu file%s)", owned_tracks.size(), owned_tracks.size() == 1U ? "" : "s");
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
                    if (!play_library_track(controller, state, lt, err)) {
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
                    if (!play_library_track(controller, state, owned_tracks[i], err)) {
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

    // Filter pills + Search + Sort + Trusted Only
    {
        auto cat_pill = [&](const char* label, BuyerMediaFilter val) {
            const bool active = (state.buyer_filter == val);
            ImGui::PushStyleColor(
                ImGuiCol_Button,
                active ? ImVec4(0.23F, 0.51F, 0.96F, 1.0F) : ImVec4(0.14F, 0.16F, 0.21F, 1.0F));
            if (ImGui::Button(label, ImVec2(76.0F, 30.0F))) {
                state.buyer_filter = val;
            }
            ImGui::PopStyleColor();
        };
        cat_pill("All", BuyerMediaFilter::All);
        ImGui::SameLine(0.0F, 6.0F);
        cat_pill("Music", BuyerMediaFilter::Music);
        ImGui::SameLine(0.0F, 6.0F);
        cat_pill("Movies", BuyerMediaFilter::Movies);

        ImGui::SameLine(0.0F, 14.0F);
        ImGui::PushStyleColor(
            ImGuiCol_Button,
            state.trusted_only ? ImVec4(0.13F, 0.62F, 0.35F, 1.0F) : ImVec4(0.14F, 0.16F, 0.21F, 1.0F));
        if (ImGui::Button("Trusted Only", ImVec2(114.0F, 30.0F))) {
            state.trusted_only = !state.trusted_only;
        }
        ImGui::PopStyleColor();

        ImGui::SameLine(0.0F, 10.0F);
        static constexpr const char* kSortLabels[] = {"Top Rated", "Most Popular", "Newest"};
        int sort_idx = static_cast<int>(state.store_sort);
        ImGui::SetNextItemWidth(145.0F);
        if (ImGui::Combo("##sf_sort", &sort_idx, kSortLabels, 3)) {
            state.store_sort = static_cast<StoreSortMode>(std::clamp(sort_idx, 0, 2));
        }

        ImGui::SameLine(0.0F, 10.0F);
        const float clear_w = 58.0F;
        const float search_w = std::max(120.0F, ImGui::GetContentRegionAvail().x - clear_w - 8.0F);
        ImGui::SetNextItemWidth(search_w);
        ImGui::InputTextWithHint(
            "##buyer_search",
            "Search albums, movies, artists, or stores...",
            state.buyer_search_buf.data(),
            state.buyer_search_buf.size());
        ImGui::SameLine(0.0F, 6.0F);
        if (ImGui::Button("Clear", ImVec2(clear_w, 30.0F))) {
            state.buyer_search_buf[0] = '\0';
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
            if (!search_sv.empty()) {
                const bool hit =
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
        switch (state.store_sort) {
            case StoreSortMode::TopRated:
                if (a.store->avg_rating != b.store->avg_rating) {
                    return a.store->avg_rating > b.store->avg_rating;
                }
                if (a.store->rating_count != b.store->rating_count) {
                    return a.store->rating_count > b.store->rating_count;
                }
                return a.store->verified_sales_count > b.store->verified_sales_count;
            case StoreSortMode::MostPopular:
                if (a.store->verified_sales_count != b.store->verified_sales_count) {
                    return a.store->verified_sales_count > b.store->verified_sales_count;
                }
                if (a.store->rating_count != b.store->rating_count) {
                    return a.store->rating_count > b.store->rating_count;
                }
                return a.store->avg_rating > b.store->avg_rating;
            case StoreSortMode::Newest:
                if (a.pack->announced_at_unix != b.pack->announced_at_unix) {
                    return a.pack->announced_at_unix > b.pack->announced_at_unix;
                }
                return a.store->newest_pack_unix > b.store->newest_pack_unix;
        }
        return false;
    });

    ImGui::BeginChild("##sf_grid_scroll", ImVec2(0.0F, 0.0F), ImGuiChildFlags_None);
    if (stores.empty()) {
        ImGui::TextColored(kVecMuted, "No stores are currently online. Open Creator Studio on another node to publish.");
    } else if (cards.empty()) {
        ImGui::TextColored(kVecMuted, "No packs match the active filter, reputation toggle, or search query.");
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

                ImGui::PushID(pk.pack_id.c_str());
                ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.102F, 0.114F, 0.141F, 1.0F));
                ImGui::BeginChild("##pack_card", ImVec2(card_w - 2.0F, 336.0F), ImGuiChildFlags_Borders);

                const float inner_w = ImGui::GetContentRegionAvail().x;
                const float art_h = 132.0F;
                const ImTextureID cover_tex = state.textures.get_or_load_b64("pack_" + pk.pack_id, pk.cover_art_b64);
                draw_cover_art_box(cover_tex, inner_w, art_h, is_movie, 6.0F);
                if (ImGui::IsItemClicked()) {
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
                        state.selected_detail_store_id = st.store_id;
                        state.selected_detail_pack_id = pk.pack_id;
                    }
                }

                const std::string store_label = !st.store_name.empty() ? st.store_name : short_uuid(st.store_id);
                const std::string creator = pk.artist.empty() ? store_label : pk.artist;
                ImGui::TextColored(kVecMuted, "%s", creator.c_str());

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

                // Bottom action row pinned cleanly
                const float rem_h = ImGui::GetContentRegionAvail().y - 34.0F;
                if (rem_h > 0.0F) {
                    ImGui::Dummy(ImVec2(0.0F, rem_h));
                }

                ImGui::BeginDisabled(pull.active);
                if (is_movie && !pk.trailer_pack_id.empty()) {
                    if (ImGui::Button("Trailer", ImVec2(66.0F, 30.0F))) {
                        std::string err;
                        state.buyer_feedback_error = !controller.start_trailer_pull(
                            st.seller_id, pk.trailer_pack_id, pk.title + " (Trailer)", err);
                        state.buyer_feedback = state.buyer_feedback_error ? err : std::string{};
                    }
                    ImGui::SameLine(0.0F, 6.0F);
                } else {
                    if (ImGui::Button("Tracks", ImVec2(66.0F, 30.0F))) {
                        state.selected_detail_store_id = st.store_id;
                        state.selected_detail_pack_id = pk.pack_id;
                    }
                    ImGui::SameLine(0.0F, 6.0F);
                }

                const std::string buy_txt = "Buy " + format_usd_cents(pk.price_cents);
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.13F, 0.60F, 0.34F, 1.0F));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.16F, 0.72F, 0.42F, 1.0F));
                if (ImGui::Button(buy_txt.c_str(), ImVec2(-FLT_MIN, 30.0F))) {
                    std::string err;
                    state.buyer_feedback_error = !controller.start_buy_and_pull(
                        st.seller_id, pk.pack_id, pk.price_cents, err, pk.title);
                    state.buyer_feedback = state.buyer_feedback_error ? err : std::string{};
                }
                ImGui::PopStyleColor(2);
                ImGui::EndDisabled();

                ImGui::EndChild();
                ImGui::PopStyleColor();
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
    }
    ImGui::EndChild();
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
    if (state.video_pane_open && v_st.loaded) {
        if (controller.video_player().fetch_latest_frame_rgba(
                state.video_frame_serial,
                state.video_rgba_scratch,
                state.video_tex_w,
                state.video_tex_h)) {
            (void)state.textures.update_video_frame(
                state.video_rgba_scratch, state.video_tex_w, state.video_tex_h);
        }

        ImGui::BeginChild("##video_pane", ImVec2(0.0F, 248.0F), ImGuiChildFlags_Borders);
        if (ImGui::BeginTable("##vid_hdr", 2, ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn("title", ImGuiTableColumnFlags_WidthStretch, 1.0F);
            ImGui::TableSetupColumn("close", ImGuiTableColumnFlags_WidthFixed, 80.0F);
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::TextColored(
                kVecPurple,
                "NOW PLAYING VIDEO  |  %s (%dx%d)",
                v_st.current_file_name.c_str(),
                v_st.width,
                v_st.height);
            ImGui::TableSetColumnIndex(1);
            if (ImGui::Button("Close", ImVec2(-FLT_MIN, 24.0F))) {
                controller.video_player().unload();
                state.video_pane_open = false;
            }
            ImGui::EndTable();
        }
        const ImTextureID vid_tex = state.textures.current_video_texture();
        const float box_w = std::min(360.0F, ImGui::GetContentRegionAvail().x);
        const float box_h = 190.0F;
        if (vid_tex != 0 && v_st.width > 0 && v_st.height > 0) {
            const float aspect = static_cast<float>(v_st.width) / static_cast<float>(v_st.height);
            float draw_w = box_w;
            float draw_h = draw_w / aspect;
            if (draw_h > box_h) {
                draw_h = box_h;
                draw_w = draw_h * aspect;
            }
            ImGui::Image(vid_tex, ImVec2(draw_w, draw_h));
        } else {
            ImGui::Dummy(ImVec2(box_w, box_h));
        }
        ImGui::EndChild();
        ImGui::Spacing();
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
                    std::string err;
                    if (!play_library_track(controller, state, tr, err)) {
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
            ImGui::TextColored(kVecAmber, "Mandatory Trailer Video (.mp4/.mov/.mkv/.webm)");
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
        }

        ImGui::Spacing();
        if (ImGui::Button("Mount Pack", ImVec2(std::min(190.0F, ImGui::GetContentRegionAvail().x), 34.0F))) {
            const auto price_cents = static_cast<std::int64_t>(std::llround(static_cast<double>(state.price_usd) * 100.0));
            std::string err;
            const bool ok = controller.seller_mount_pack(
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
                },
                err);
            state.seller_feedback_error = !ok;
            if (ok) {
                state.seller_feedback = is_movie
                    ? "Movie + Trailer mounted & published."
                    : "Music pack mounted & multi-file manifest saved.";
                copy_to_buf(state.pack_id_buf.data(), state.pack_id_buf.size(), DesktopController::generate_uuid_v4());
                state.scanned_folder_preview.clear();
            } else {
                state.seller_feedback = err;
            }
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
        ImGui::TableSetupColumn("meta", ImGuiTableColumnFlags_WidthFixed, 290.0F);
        ImGui::TableSetupColumn("center", ImGuiTableColumnFlags_WidthStretch, 1.0F);
        ImGui::TableSetupColumn("vol", ImGuiTableColumnFlags_WidthFixed, 170.0F);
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

        // Center: Prev / Play-Pause / Stop / Next + Interactive Seek Scrubber
        ImGui::TableSetColumnIndex(1);
        {
            const bool is_playing = use_video ? v_st.playing : a_st.playing;
            const float center_w = ImGui::GetContentRegionAvail().x;
            const float transport_w = 166.0F;
            const float offset_x = std::max(0.0F, (center_w - transport_w) * 0.5F);
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + offset_x);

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
                    } else {
                        (void)controller.audio_player().play();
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
                }
            }
            ImGui::SameLine(0.0F, 6.0F);
            if (icon_transport_button("np_next", icons::draw_next_icon, kColWhite, 34.0F, 30.0F)) {
                step_playback_track(controller, state, 1);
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

        // Right: Volume icon + slider
        ImGui::TableSetColumnIndex(2);
        {
            ImGui::Dummy(ImVec2(0.0F, 12.0F));
            const ImVec2 p = ImGui::GetCursorScreenPos();
            icons::draw_volume_icon(ImGui::GetWindowDrawList(), ImVec2(p.x, p.y + 4.0F), 18.0F, kColMuted);
            ImGui::Dummy(ImVec2(22.0F, 24.0F));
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
        const bool is_purchase = (toast.event_type == "purchase_confirmed");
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
    sync_ui_buffers_from_controller(state, controller);
    copy_to_buf(state.pack_id_buf.data(), state.pack_id_buf.size(), DesktopController::generate_uuid_v4());
    copy_to_buf(state.title_buf.data(), state.title_buf.size(), "Midnight Synth Pack");
    copy_to_buf(state.artist_buf.data(), state.artist_buf.size(), controller.config().user_handle);
}

void shutdown_ui_state(UiState& state) {
    state.textures.shutdown();
}

void render_ui_frame(HWND hwnd, DesktopController& controller, UiState& state) {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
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
    const float sidebar_w = 232.0F;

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
        ImGui::EndChild();

        ImGui::EndTable();
    }

    render_now_playing_bar(controller, state, now_playing_h);

    ImGui::End();

    // Non-blocking floating toast notifications
    render_toasts(controller);
}

} // namespace desktop::ui
