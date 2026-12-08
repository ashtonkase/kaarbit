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
constexpr ImU32 kColAccent = IM_COL32(37, 99, 235, 255);       // #2563EB
constexpr ImU32 kColBlue = IM_COL32(37, 99, 235, 255);         // Primary Accent #2563EB
constexpr ImU32 kColAmber = IM_COL32(245, 158, 11, 255);
constexpr ImU32 kColPurple = IM_COL32(168, 85, 247, 255);
constexpr ImU32 kColMuted = IM_COL32(148, 163, 184, 255);      // #94A3B8
constexpr ImU32 kColWhite = IM_COL32(241, 245, 249, 255);      // #F1F5F9

constexpr ImVec4 kVecGreen(0.133F, 0.773F, 0.369F, 1.0F);
constexpr ImVec4 kVecRed(0.937F, 0.267F, 0.267F, 1.0F);
constexpr ImVec4 kVecAccent(0.145F, 0.388F, 0.922F, 1.0F);     // #2563EB
constexpr ImVec4 kVecAccentHover(0.231F, 0.510F, 0.965F, 1.0F);// #3B82F6
constexpr ImVec4 kVecAccentActive(0.114F, 0.306F, 0.847F, 1.0F);// #1D4ED8
constexpr ImVec4 kVecBlue(0.145F, 0.388F, 0.922F, 1.0F);
constexpr ImVec4 kVecAmber(0.961F, 0.620F, 0.043F, 1.0F);
constexpr ImVec4 kVecPurple(0.659F, 0.333F, 0.969F, 1.0F);
constexpr ImVec4 kVecMuted(0.580F, 0.639F, 0.722F, 1.0F);      // #94A3B8
constexpr ImVec4 kVecText(0.945F, 0.961F, 0.976F, 1.0F);       // #F1F5F9
constexpr ImVec4 kVecCanvasBg(0.043F, 0.055F, 0.078F, 1.0F);   // #0B0E14
constexpr ImVec4 kVecPanelBg(0.067F, 0.086F, 0.133F, 1.0F);    // #111622
constexpr ImVec4 kVecCardBg(0.090F, 0.118F, 0.180F, 1.0F);     // #171E2E
constexpr ImVec4 kVecCardHover(0.122F, 0.161F, 0.239F, 1.0F);  // #1F293D
constexpr ImVec4 kVecBorder(0.580F, 0.639F, 0.722F, 0.14F);    // rgba(148,163,184,0.14)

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

float resolve_btn_height(float desired_h = 0.0F) {
    const float frame_h = ImGui::GetFrameHeight();
    return (desired_h <= 0.0F) ? frame_h : std::max(desired_h, frame_h);
}

float compute_video_hud_height(float scale) {
    const ImGuiStyle& style = ImGui::GetStyle();
    const float seek_bar_h = ImGui::GetFrameHeight();
    const float ctrl_h = ImGui::GetFrameHeight();
    const float hud_pad_y = 8.0F * scale;
    const float hud_inner_h = seek_bar_h + style.ItemSpacing.y + ctrl_h + 4.0F * scale;
    return hud_inner_h + hud_pad_y * 2.0F;
}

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

std::string path_to_utf8(const std::filesystem::path& p) {
    const std::u8string u8 = p.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

std::string format_server_display_host(std::string_view url) {
    if (url.empty()) {
        return "Not connected";
    }
    if (url.starts_with("https://")) {
        url.remove_prefix(8);
    } else if (url.starts_with("http://")) {
        url.remove_prefix(7);
    }
    while (!url.empty() && url.back() == '/') {
        url.remove_suffix(1);
    }
    return url.empty() ? std::string("Not connected") : std::string(url);
}

std::string build_pack_share_url(const std::string& pack_id) {
    return "https://store.kaarbit.ng/?pack=" + pack_id;
}

std::string build_series_share_url(const std::string& series_id) {
    return "https://store.kaarbit.ng/?series=" + series_id;
}

void copy_share_url(
    DesktopController& controller,
    UiState& state,
    const std::string& item_id,
    const std::string& url) {
    ImGui::SetClipboardText(url.c_str());
    state.copy_share_url_timer = 2.0F;
    state.last_copied_share_id = item_id;
    controller.push_toast("info", "Copied!", "Share URL copied: " + url, 3.5F);
}

std::string truncate_utf8_ellipsis(std::string_view text, float max_width) {
    if (text.empty() || max_width <= 8.0F) {
        return std::string(text);
    }
    const ImVec2 full_sz = ImGui::CalcTextSize(text.data(), text.data() + text.size());
    if (full_sz.x <= max_width) {
        return std::string(text);
    }
    const float ellipsis_w = ImGui::CalcTextSize("...").x;
    const float target_w = std::max(4.0F, max_width - ellipsis_w);
    std::size_t best_len = 0;
    std::size_t i = 0;
    while (i < text.size()) {
        std::size_t next = i + 1;
        while (next < text.size() && (static_cast<unsigned char>(text[next]) & 0xC0U) == 0x80U) {
            ++next;
        }
        const ImVec2 sub_sz = ImGui::CalcTextSize(text.data(), text.data() + next);
        if (sub_sz.x > target_w) {
            break;
        }
        best_len = next;
        i = next;
    }
    if (best_len == 0 && !text.empty()) {
        std::size_t first_cp = 1;
        while (first_cp < text.size() && (static_cast<unsigned char>(text[first_cp]) & 0xC0U) == 0x80U) {
            ++first_cp;
        }
        best_len = first_cp;
    }
    return std::string(text.substr(0, best_len)) + "...";
}

void TextEllipsis(const char* text, float max_width, const ImVec4& color = kVecText) {
    const std::string_view sv = (text != nullptr) ? std::string_view(text) : std::string_view{};
    const std::string shown = truncate_utf8_ellipsis(sv, max_width);
    ImGui::TextColored(color, "%s", shown.c_str());
    if (shown.size() != sv.size() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::SetTooltip("%s", sv.data());
    }
}

bool SelectableEllipsis(const char* text, bool selected, float max_width, float height = 0.0F) {
    const std::string_view sv = (text != nullptr) ? std::string_view(text) : std::string_view{};
    const std::string shown = truncate_utf8_ellipsis(sv, max_width);
    const bool clicked = ImGui::Selectable(shown.c_str(), selected, ImGuiSelectableFlags_None, ImVec2(max_width, height));
    if (shown.size() != sv.size() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::SetTooltip("%s", sv.data());
    }
    return clicked;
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

void draw_ownership_badge(bool is_creator, bool is_archived, ImFont* small_font) {
    const char* label = is_archived ? "Archived" : (is_creator ? "Your Upload" : "Owned");
    const ImVec4 col = is_archived ? kVecAmber : (is_creator ? kVecPurple : kVecGreen);
    ScopedFont f(small_font);
    const ImVec2 txt_sz = ImGui::CalcTextSize(label);
    const float pad_x = 8.0F;
    const float pad_y = 2.5F;
    const ImVec2 pill_sz(txt_sz.x + pad_x * 2.0F, txt_sz.y + pad_y * 2.0F);
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImU32 bg_col = ImGui::GetColorU32(ImVec4(col.x, col.y, col.z, 0.18F));
    const ImU32 border_col = ImGui::GetColorU32(ImVec4(col.x, col.y, col.z, 0.70F));
    const ImU32 text_col = ImGui::GetColorU32(col);
    dl->AddRectFilled(pos, ImVec2(pos.x + pill_sz.x, pos.y + pill_sz.y), bg_col, pill_sz.y * 0.5F);
    dl->AddRect(pos, ImVec2(pos.x + pill_sz.x, pos.y + pill_sz.y), border_col, pill_sz.y * 0.5F, 0, 1.0F);
    dl->AddText(ImVec2(pos.x + pad_x, pos.y + pad_y), text_col, label);
    ImGui::Dummy(pill_sz);
}

void open_library_delete_modal(
    DesktopController& controller,
    UiState& state,
    const std::string& pack_id,
    const std::string& pack_title,
    bool is_creator) {
    state.show_library_delete_modal = true;
    state.delete_modal_pack_id = pack_id;
    state.delete_modal_pack_title = pack_title.empty() ? short_uuid(pack_id) : pack_title;
    state.delete_modal_is_creator = is_creator;
    state.delete_modal_has_local_cache = controller.has_local_downloaded_copy(pack_id);
    state.delete_modal_remove_local_files = false;
}

void render_library_delete_modal(DesktopController& controller, UiState& state) {
    if (state.show_library_delete_modal) {
        ImGui::OpenPopup("Remove from Library");
    }
    if (ImGui::BeginPopupModal("Remove from Library", &state.show_library_delete_modal, ImGuiWindowFlags_AlwaysAutoResize)) {
        const float scale = (state.dpi_scale > 0.5F) ? state.dpi_scale : 1.0F;
        ImGui::Text("Pack: %s", state.delete_modal_pack_title.c_str());
        ImGui::Separator();
        ImGui::TextWrapped(
            "This moves the release to Deleted / Trash. Cloud ownership is preserved so you can restore it anytime.");
        if (state.delete_modal_has_local_cache) {
            ImGui::Spacing();
            ImGui::Checkbox(
                "Also delete local cached files to free disk space",
                &state.delete_modal_remove_local_files);
        }
        if (state.delete_modal_is_creator) {
            ImGui::Spacing();
            ImGui::TextColored(
                kVecMuted,
                "Your original creator source folder will not be touched.");
        }
        ImGui::Spacing();
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.75F, 0.20F, 0.18F, 1.0F));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.88F, 0.26F, 0.22F, 1.0F));
        if (ImGui::Button("Move to Trash", ImVec2(145.0F * scale, resolve_btn_height(32.0F * scale)))) {
            std::string err;
            if (controller.delete_library_pack(
                    state.delete_modal_pack_id,
                    state.delete_modal_has_local_cache && state.delete_modal_remove_local_files,
                    err)) {
                if (state.selected_library_pack_id == state.delete_modal_pack_id) {
                    state.selected_library_pack_id.clear();
                }
                state.library_feedback_error = false;
                state.library_feedback = "Moved '" + state.delete_modal_pack_title + "' to Deleted / Trash.";
                state.show_library_delete_modal = false;
                ImGui::CloseCurrentPopup();
            } else {
                state.library_feedback_error = true;
                state.library_feedback = err;
                state.show_library_delete_modal = false;
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::PopStyleColor(2);
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(95.0F * scale, resolve_btn_height(32.0F * scale)))) {
            state.show_library_delete_modal = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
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

void DrawCoverImage(
    ImTextureID tex,
    ImVec2 box_size,
    float tex_w,
    float tex_h,
    bool is_movie = false,
    float rounding = 10.0F,
    bool stacked = false,
    ID3D11SamplerState* sampler = nullptr) {
    const float w = std::max(8.0F, box_size.x);
    const float h = std::max(8.0F, box_size.y);
    const ImVec2 raw_pos = ImGui::GetCursorScreenPos();
    const ImVec2 pos(std::floor(raw_pos.x), std::floor(raw_pos.y));
    const float sw = std::round(w);
    const float sh = std::round(h);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (stacked) {
        const float off2 = 6.0F;
        const float off1 = 3.0F;
        dl->AddRectFilled(
            ImVec2(pos.x + off2, pos.y - off2),
            ImVec2(pos.x + sw, pos.y + sh - off2),
            IM_COL32(23, 30, 46, 185),
            rounding);
        dl->AddRect(
            ImVec2(pos.x + off2, pos.y - off2),
            ImVec2(pos.x + sw, pos.y + sh - off2),
            IM_COL32(148, 163, 184, 36),
            rounding,
            0,
            1.0F);
        dl->AddRectFilled(
            ImVec2(pos.x + off1, pos.y - off1),
            ImVec2(pos.x + sw, pos.y + sh - off1),
            IM_COL32(17, 22, 34, 225),
            rounding);
        dl->AddRect(
            ImVec2(pos.x + off1, pos.y - off1),
            ImVec2(pos.x + sw, pos.y + sh - off1),
            IM_COL32(37, 99, 235, 90),
            rounding,
            0,
            1.0F);
    }
    if (tex != 0) {
        ImVec2 uv0(0.0F, 0.0F);
        ImVec2 uv1(1.0F, 1.0F);
        if (tex_w > 0.0F && tex_h > 0.0F) {
            const float box_ar = sw / sh;
            const float tex_ar = tex_w / tex_h;
            if (tex_ar > box_ar) {
                const float keep_w = box_ar / tex_ar;
                const float pad = (1.0F - keep_w) * 0.5F;
                uv0.x = pad;
                uv1.x = 1.0F - pad;
            } else if (tex_ar < box_ar) {
                const float keep_h = tex_ar / box_ar;
                const float pad = (1.0F - keep_h) * 0.5F;
                uv0.y = pad;
                uv1.y = 1.0F - pad;
            }
        }
        const ImVec2 p1(pos.x + sw, pos.y + sh);
        if (sampler != nullptr) {
            Dx11TextureManager::push_anisotropic_sampler(dl, sampler);
        }
        dl->AddImageRounded(tex, pos, p1, uv0, uv1, IM_COL32_WHITE, rounding);
        if (sampler != nullptr) {
            Dx11TextureManager::pop_anisotropic_sampler(dl);
        }
        dl->AddRect(pos, p1, IM_COL32(148, 163, 184, 36), rounding, 0, 1.0F);
        ImGui::Dummy(ImVec2(sw, sh));
        return;
    }
    const ImU32 bg = is_movie ? IM_COL32(30, 27, 54, 255) : IM_COL32(20, 30, 52, 255);
    const ImU32 border = is_movie ? IM_COL32(168, 85, 247, 110) : IM_COL32(37, 99, 235, 110);
    dl->AddRectFilled(pos, ImVec2(pos.x + sw, pos.y + sh), bg, rounding);
    dl->AddRect(pos, ImVec2(pos.x + sw, pos.y + sh), border, rounding, 0, 1.2F);
    const float icon_sz = std::min(sw, sh) * 0.42F;
    const ImVec2 icon_pos(pos.x + (sw - icon_sz) * 0.5F, pos.y + (sh - icon_sz) * 0.5F);
    if (is_movie) {
        icons::draw_movie_icon(dl, icon_pos, icon_sz, kColPurple);
    } else {
        icons::draw_music_icon(dl, icon_pos, icon_sz, kColAccent);
    }
    ImGui::Dummy(ImVec2(sw, sh));
}

void DrawCoverImageInfo(
    const TextureInfo& info,
    ImVec2 box_size,
    bool is_movie = false,
    float rounding = 10.0F,
    bool stacked = false) {
    DrawCoverImage(
        info.id,
        box_size,
        static_cast<float>(info.width),
        static_cast<float>(info.height),
        is_movie,
        rounding,
        stacked,
        info.sampler);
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
        out_error = "[open_input] Video file does not exist: " + path_to_utf8(tr.full_path);
        state.video_error_banner = out_error;
        return false;
    }

    state.video_error_banner.clear();
    state.audio_auto_advance_armed = false;
    state.active_music_preview_pack_id.clear();
    state.active_music_preview_trailer_id.clear();
    controller.audio_player().stop();

    state.video_frame_serial = 0;
    state.video_tex_w = 0;
    state.video_tex_h = 0;
    state.video_tex_pitch = 0;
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

void start_video_trailer_preview_for_pack(
    DesktopController& controller,
    UiState& state,
    const OnlineStoreEntry& st,
    const OnlinePackEntry& pk) {
    stop_active_music_preview(controller, state);
    state.buyer_feedback.clear();
    state.buyer_feedback_error = false;
    state.video_error_banner.clear();

    const std::string artist_lbl = !pk.artist.empty()
        ? pk.artist
        : (!st.store_name.empty() ? st.store_name : short_uuid(st.store_id));

    const std::filesystem::path cached =
        controller.find_local_preview_file(pk.pack_id, pk.trailer_pack_id, true);
    if (!cached.empty()) {
        LibraryTrack dummy_tr{};
        dummy_tr.pack_id = !pk.trailer_pack_id.empty() ? pk.trailer_pack_id : pk.pack_id;
        dummy_tr.full_path = cached;
        dummy_tr.pack_title = pk.title.empty() ? "Trailer Preview (60s cap)" : (pk.title + " (Trailer)");
        dummy_tr.artist = artist_lbl;
        dummy_tr.is_video = true;
        std::string err;
        if (load_video_with_sidecars(controller, state, dummy_tr, err, 60.0)) {
            state.video_theater_mode = true;
        } else {
            state.buyer_feedback_error = true;
            state.buyer_feedback = err;
            controller.push_toast("error", "Video Preview Error", err, 8.0F);
        }
        return;
    }

    if (pk.trailer_pack_id.empty()) {
        const std::string msg = "No 60s video trailer is available for this pack.";
        state.buyer_feedback_error = true;
        state.buyer_feedback = msg;
        controller.push_toast("error", "Trailer Unavailable", msg, 5.0F);
        return;
    }

    std::string err;
    const bool started = controller.start_trailer_pull(
        st.seller_id,
        pk.trailer_pack_id,
        pk.title + " (Trailer)",
        err);
    if (started) {
        state.pending_preview_pack_id = pk.trailer_pack_id;
        state.pending_preview_parent_pack_id = pk.pack_id;
        state.pending_preview_title = pk.title;
        state.pending_preview_artist = artist_lbl;
        state.pending_preview_is_video = true;
    } else {
        state.buyer_feedback_error = true;
        state.buyer_feedback = err;
        state.video_error_banner = err;
        controller.push_toast("error", "Trailer Pull Failed", err, 6.0F);
    }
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
    const char* right_badge = nullptr,
    bool compact = false) {
    ImGui::PushID(id);
    if (active) {
        ImGui::PushStyleColor(ImGuiCol_Button, kVecAccent);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kVecAccentHover);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, kVecAccentActive);
    } else {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.0F, 0.0F, 0.0F, 0.0F));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kVecCardBg);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, kVecCardHover);
    }

    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const float btn_h = resolve_btn_height(42.0F * scale);
    const bool clicked = ImGui::Button("##nav_btn", ImVec2(-FLT_MIN, btn_h));
    const ImVec2 max_pt = ImGui::GetItemRectMax();

    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->PushClipRect(pos, max_pt, true);
    if (compact) {
        if (draw_icon != nullptr) {
            const float icon_sz = 18.0F * scale;
            draw_icon(
                dl,
                ImVec2(pos.x + (max_pt.x - pos.x - icon_sz) * 0.5F, pos.y + (btn_h - icon_sz) * 0.5F),
                icon_sz,
                active ? IM_COL32(255, 255, 255, 255) : kColMuted);
        }
        if (badge_dot_col != 0U) {
            icons::draw_status_dot(
                dl,
                ImVec2(max_pt.x - 10.0F * scale, pos.y + 10.0F * scale),
                3.5F * scale,
                badge_dot_col);
        }
        dl->PopClipRect();
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%s", label);
        }
    } else {
        if (draw_icon != nullptr) {
            const float icon_sz = 18.0F * scale;
            draw_icon(
                dl,
                ImVec2(pos.x + 12.0F * scale, pos.y + (btn_h - icon_sz) * 0.5F),
                icon_sz,
                active ? IM_COL32(255, 255, 255, 255) : kColMuted);
        }

        float right_reserved = 12.0F * scale;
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
                ImVec2(max_pt.x - bsz.x - 10.0F * scale, pos.y + (btn_h - bsz.y) * 0.5F),
                active ? kColWhite : kColMuted,
                right_badge);
            right_reserved = bsz.x + 20.0F * scale;
        }

        const ImVec2 txt_sz = ImGui::CalcTextSize(label);
        const ImVec2 txt_pos(pos.x + 38.0F * scale, pos.y + (btn_h - txt_sz.y) * 0.5F);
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
        dl->PopClipRect();
    }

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
        ImGui::PushStyleColor(ImGuiCol_Button, kVecAccent);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kVecAccentHover);
    } else {
        ImGui::PushStyleColor(ImGuiCol_Button, kVecCardBg);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kVecCardHover);
    }
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const bool clicked = ImGui::Button("##transport", ImVec2(w, h));
    if (draw_icon != nullptr) {
        const float icon_sz = std::clamp(std::min(w, h) * 0.58F, 12.0F, 24.0F);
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

void render_admin_notice_banners(DesktopController& controller, float dpi_scale) {
    const auto notices = controller.active_admin_notices();
    if (notices.empty()) {
        return;
    }
    const float scale = (dpi_scale > 0.5F) ? dpi_scale : 1.0F;

    for (std::size_t i = 0; i < notices.size() && i < 2U; ++i) {
        const auto& n = notices[i];
        const std::string stable_key = !n.id.empty()
            ? n.id
            : ("content:" + std::to_string(n.title.size()) + ":" + n.title + ":" + n.body);
        ImGui::PushID(stable_key.c_str());
        ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.96F, 0.62F, 0.04F, 0.85F));
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.18F, 0.13F, 0.08F, 0.96F));
        ImGui::BeginChild(
            "##admin_notice_banner",
            ImVec2(0.0F, 0.0F),
            ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY,
            ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        if (ImGui::BeginTable("##an_tbl", 2, ImGuiTableFlags_SizingStretchProp)) {
            const float dismiss_w = std::max(
                94.0F * scale,
                ImGui::CalcTextSize("Dismiss").x + ImGui::GetStyle().FramePadding.x * 2.0F + 8.0F * scale);
            ImGui::TableSetupColumn("msg", ImGuiTableColumnFlags_WidthStretch, 1.0F);
            ImGui::TableSetupColumn("btn", ImGuiTableColumnFlags_WidthFixed, dismiss_w);
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::TextColored(
                kVecAmber,
                "%s  |  %s",
                n.is_broadcast ? "NETWORK NOTICE" : "ADMIN NOTICE",
                n.title.c_str());
            ImGui::TextWrapped("%s", n.body.c_str());
            ImGui::TableSetColumnIndex(1);
            if (ImGui::Button("Dismiss", ImVec2(-FLT_MIN, 0.0F))) {
                controller.dismiss_admin_notice(stable_key);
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
    const float scale = (state.dpi_scale > 0.5F) ? state.dpi_scale : 1.0F;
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

        if (ImGui::Button("Submit Rating", ImVec2(145.0F * scale, resolve_btn_height(32.0F * scale)))) {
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
        if (ImGui::Button("Cancel", ImVec2(95.0F * scale, resolve_btn_height(32.0F * scale)))) {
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

        if (ImGui::Button("Submit Report", ImVec2(145.0F * scale, resolve_btn_height(32.0F * scale)))) {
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
        if (ImGui::Button("Cancel", ImVec2(95.0F * scale, resolve_btn_height(32.0F * scale)))) {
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
        const float scale = (state.dpi_scale > 0.5F) ? state.dpi_scale : 1.0F;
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
        if (ImGui::Button("New UUID", ImVec2(92.0F * scale, 0.0F))) {
            copy_to_buf(state.user_id_buf.data(), state.user_id_buf.size(), DesktopController::generate_uuid_v4());
        }

        ImGui::TextUnformatted("Profile Storage Dir");
        ImGui::SetNextItemWidth(440.0F);
        ImGui::InputText("##cfg_storage", state.storage_dir_buf.data(), state.storage_dir_buf.size());

        ImGui::Spacing();
        ImGui::TextUnformatted("Downloads Directory");
        ImGui::SetNextItemWidth(440.0F);
        ImGui::InputText("##cfg_dl_dir", state.download_dir_buf.data(), state.download_dir_buf.size());
        if (ImGui::Button("Browse...", ImVec2(115.0F * scale, 0.0F))) {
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
        if (ImGui::Button("Open Folder", ImVec2(125.0F * scale, 0.0F))) {
            std::string open_err;
            const std::filesystem::path target_dir(state.download_dir_buf.data());
            if (!open_folder_in_explorer(hwnd, target_dir.empty() ? cfg.download_dir : target_dir, open_err)) {
                state.settings_feedback_error = true;
                state.settings_feedback = open_err;
                controller.push_toast("error", "Open Folder Failed", open_err, 6.0F);
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Reset Default", ImVec2(130.0F * scale, 0.0F))) {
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
            if (ImGui::Button("Pay with Paystack", ImVec2(180.0F * scale, 0.0F))) {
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
        if (ImGui::Button("Dev Top-Up +$20.00", ImVec2(170.0F * scale, 0.0F))) {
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
        if (ImGui::Button("Apply & Reconnect", ImVec2(170.0F * scale, resolve_btn_height(32.0F * scale)))) {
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
        if (ImGui::Button("Close", ImVec2(100.0F * scale, resolve_btn_height(32.0F * scale)))) {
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
        if (ImGui::Button("Acknowledge & Dismiss", ImVec2(0.0F, 0.0F))) {
            controller.clear_duplicate_warnings();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

void render_sidebar(
    DesktopController& controller,
    UiState& state,
    float sidebar_w,
    float avail_h,
    bool compact) {
    const DesktopConfig cfg = controller.config();
    const WalletBalanceInfo bal = controller.wallet_balance();
    const bool connected = controller.is_server_connected();
    const bool store_open = controller.is_store_open();
    const RelayStats rs = controller.relay_stats();
    const auto tracks = controller.library_tracks();
    const auto series_vec = controller.series_list();
    const float scale = (state.dpi_scale > 0.5F) ? state.dpi_scale : 1.0F;

    if (state.copy_id_feedback_timer > 0.0F) {
        state.copy_id_feedback_timer = std::max(0.0F, state.copy_id_feedback_timer - ImGui::GetIO().DeltaTime);
    }

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(compact ? 10.0F * scale : 14.0F * scale, 14.0F * scale));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8.0F * scale, 7.0F * scale));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, kVecPanelBg);
    ImGui::BeginChild(
        "##left_sidebar",
        ImVec2(sidebar_w, avail_h),
        ImGuiChildFlags_Borders,
        ImGuiWindowFlags_None);

    // Brand Header
    {
        if (compact) {
            const float icon_sz = 44.0F * scale;
            const float pad_x = std::max(0.0F, (ImGui::GetContentRegionAvail().x - icon_sz) * 0.5F);
            if (pad_x > 0.0F) {
                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + pad_x);
            }
            DrawCoverImageInfo(state.brand_icon_info, ImVec2(icon_sz, icon_sz), false, 9.0F * scale);
        } else {
            ImGui::Dummy(ImVec2(0.0F, 2.0F * scale));
            const float icon_sz = 52.0F * scale;
            const float header_top_y = ImGui::GetCursorPosY();
            DrawCoverImageInfo(state.brand_icon_info, ImVec2(icon_sz, icon_sz), false, 10.0F * scale);
            ImGui::SameLine(0.0F, 12.0F * scale);

            ImFont* brand_font = state.fonts.brand ? state.fonts.brand : state.fonts.header;
            float title_h = 24.0F * scale;
            {
                ScopedFont bf(brand_font);
                title_h = ImGui::GetTextLineHeight();
            }
            const float badge_h = 20.0F * scale;
            const float group_h = title_h + 4.0F * scale + badge_h;
            ImGui::SetCursorPosY(header_top_y + std::max(0.0F, (icon_sz - group_h) * 0.5F));

            ImGui::BeginGroup();
            {
                ScopedFont bf(brand_font);
                ImGui::TextColored(kVecText, "KAARBIT");
            }
            ImGui::Dummy(ImVec2(0.0F, 2.0F * scale));
            {
                ScopedFont sf(state.fonts.caption);
                const char* status_lbl = connected ? "ONLINE" : "OFFLINE";
                const ImVec2 lbl_sz = ImGui::CalcTextSize(status_lbl);
                const float badge_w = lbl_sz.x + 26.0F * scale;
                const ImVec2 bp = ImGui::GetCursorScreenPos();
                ImDrawList* dl = ImGui::GetWindowDrawList();
                const ImU32 pill_bg = connected
                    ? IM_COL32(34, 197, 94, 28)
                    : IM_COL32(239, 68, 68, 28);
                const ImU32 pill_border = connected
                    ? IM_COL32(34, 197, 94, 96)
                    : IM_COL32(239, 68, 68, 96);
                const ImU32 dot_col = connected ? kColGreen : kColRed;
                const ImU32 txt_col = connected
                    ? IM_COL32(74, 222, 128, 255)
                    : IM_COL32(248, 113, 113, 255);
                dl->AddRectFilled(
                    bp,
                    ImVec2(bp.x + badge_w, bp.y + badge_h),
                    pill_bg,
                    badge_h * 0.5F);
                dl->AddRect(
                    bp,
                    ImVec2(bp.x + badge_w, bp.y + badge_h),
                    pill_border,
                    badge_h * 0.5F,
                    0,
                    1.0F);
                icons::draw_status_dot(
                    dl,
                    ImVec2(bp.x + 10.0F * scale, bp.y + badge_h * 0.5F),
                    3.5F * scale,
                    dot_col);
                dl->AddText(
                    ImVec2(bp.x + 18.0F * scale, bp.y + (badge_h - lbl_sz.y) * 0.5F),
                    txt_col,
                    status_lbl);
                ImGui::Dummy(ImVec2(badge_w, badge_h));
            }
            ImGui::EndGroup();

            const float min_next_y = header_top_y + icon_sz;
            if (ImGui::GetCursorPosY() < min_next_y) {
                ImGui::SetCursorPosY(min_next_y);
            }
        }
    }

    ImGui::Dummy(ImVec2(0.0F, 6.0F * scale));
    ImGui::Separator();
    ImGui::Dummy(ImVec2(0.0F, 4.0F * scale));
    if (!compact) {
        ScopedFont sf(state.fonts.caption);
        ImGui::TextColored(kVecMuted, "MAIN");
    }

    if (sidebar_nav_button(
            "nav_discover",
            "Discover",
            state.active_tab == ActiveTab::Discover,
            icons::draw_store_icon,
            scale,
            0U,
            nullptr,
            compact)) {
        state.active_tab = ActiveTab::Discover;
        state.selected_detail_pack_id.clear();
    }

    char series_badge[16]{};
    if (!series_vec.empty()) {
        std::snprintf(series_badge, sizeof(series_badge), "%zu", series_vec.size());
    }
    if (sidebar_nav_button(
            "nav_series",
            "Series",
            state.active_tab == ActiveTab::Series,
            icons::draw_series_icon,
            scale,
            0U,
            series_badge,
            compact)) {
        stop_active_music_preview(controller, state);
        state.active_tab = ActiveTab::Series;
        std::string err;
        (void)controller.refresh_series_now(err);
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
            lib_badge,
            compact)) {
        stop_active_music_preview(controller, state);
        state.active_tab = ActiveTab::MyLibrary;
    }

    ImGui::Spacing();
    ImGui::Separator();
    if (!compact) {
        ScopedFont sf(state.fonts.caption);
        ImGui::TextColored(kVecMuted, "CREATOR");
    }

    if (sidebar_nav_button(
            "nav_publish",
            "Publish Pack",
            state.active_tab == ActiveTab::PublishPack,
            icons::draw_upload_icon,
            scale,
            store_open ? kColGreen : 0U,
            nullptr,
            compact)) {
        stop_active_music_preview(controller, state);
        state.active_tab = ActiveTab::PublishPack;
    }
    if (sidebar_nav_button(
            "nav_manage_series",
            "Manage Series",
            state.active_tab == ActiveTab::ManageSeries,
            icons::draw_series_icon,
            scale,
            0U,
            nullptr,
            compact)) {
        stop_active_music_preview(controller, state);
        state.active_tab = ActiveTab::ManageSeries;
        std::string err;
        (void)controller.refresh_series_now(err);
    }
    if (sidebar_nav_button(
            "nav_payouts",
            "Payouts",
            state.active_tab == ActiveTab::Payouts,
            icons::draw_ledger_icon,
            scale,
            0U,
            nullptr,
            compact)) {
        stop_active_music_preview(controller, state);
        state.active_tab = ActiveTab::Payouts;
        std::string err;
        (void)controller.refresh_sales_and_invoices_now(err);
    }

    ImGui::Spacing();
    ImGui::Separator();
    if (!compact) {
        ScopedFont sf(state.fonts.caption);
        ImGui::TextColored(kVecMuted, "NODE");
    }

    if (sidebar_nav_button(
            "nav_relay",
            "Relay Mode",
            state.active_tab == ActiveTab::Relay,
            icons::draw_relay_icon,
            scale,
            rs.enabled ? kColAmber : 0U,
            nullptr,
            compact)) {
        stop_active_music_preview(controller, state);
        state.active_tab = ActiveTab::Relay;
    }
    if (sidebar_nav_button(
            "nav_inspect",
            "Watermark Check",
            state.active_tab == ActiveTab::Inspector,
            icons::draw_shield_icon,
            scale,
            0U,
            nullptr,
            compact)) {
        stop_active_music_preview(controller, state);
        state.active_tab = ActiveTab::Inspector;
    }

    // Bottom pinned Wallet summary + Config
    const float footer_h = compact ? (52.0F * scale) : (126.0F * scale);
    const float remaining_y = ImGui::GetContentRegionAvail().y - footer_h;
    if (remaining_y > 0.0F) {
        ImGui::Dummy(ImVec2(0.0F, remaining_y));
    }

    if (!compact) {
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12.0F * scale, 10.0F * scale));
        ImGui::PushStyleColor(ImGuiCol_ChildBg, kVecCardBg);
        ImGui::BeginChild(
            "##sidebar_wallet_card",
            ImVec2(0.0F, 0.0F),
            ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY,
            ImGuiWindowFlags_NoScrollbar);
        {
            ScopedFont sf(state.fonts.caption);
            ImGui::TextColored(kVecMuted, "WALLET BALANCE");
        }
        {
            ScopedFont hf(state.fonts.header);
            ImGui::TextColored(kVecGreen, "%s", format_usd_cents(bal.wallet_balance_cents).c_str());
        }
        {
            ScopedFont sf(state.fonts.caption);
            const float copy_btn_w = 62.0F * scale;
            const float handle_w = std::max(40.0F, ImGui::GetContentRegionAvail().x - copy_btn_w - 8.0F * scale);
            TextEllipsis(cfg.user_handle.c_str(), handle_w, kVecMuted);
            ImGui::SameLine(0.0F, 6.0F * scale);
            if (ImGui::SmallButton(state.copy_id_feedback_timer > 0.0F ? "Copied" : "Copy ID")) {
                ImGui::SetClipboardText(cfg.user_id.c_str());
                state.copy_id_feedback_timer = 1.5F;
            }
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
    }

    if (sidebar_nav_button(
            "nav_config",
            "Settings & Wallet",
            state.show_settings_popup,
            icons::draw_settings_icon,
            scale,
            0U,
            nullptr,
            compact)) {
        sync_ui_buffers_from_controller(state, controller);
        state.settings_feedback.clear();
        state.settings_feedback_error = false;
        state.show_settings_popup = true;
        state.open_config_modal = true;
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

    const float scale = (state.dpi_scale > 0.5F) ? state.dpi_scale : 1.0F;
    ImGui::BeginChild("##pull_progress_bar", ImVec2(0.0F, 0.0F), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
    if (ImGui::BeginTable("##pull_tbl", 2, ImGuiTableFlags_SizingStretchProp)) {
        const float dismiss_w = std::max(
            92.0F * scale,
            ImGui::CalcTextSize("Dismiss").x + ImGui::GetStyle().FramePadding.x * 2.0F + 8.0F * scale);
        ImGui::TableSetupColumn("prog", ImGuiTableColumnFlags_WidthStretch, 1.0F);
        ImGui::TableSetupColumn("act", ImGuiTableColumnFlags_WidthFixed, dismiss_w);
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        const float frac = (pull.chunks_total > 0U)
            ? static_cast<float>(pull.chunks_done) / static_cast<float>(pull.chunks_total)
            : (pull.succeeded ? 1.0F : 0.0F);
        char overlay[64]{};
        std::snprintf(overlay, sizeof(overlay), "%u / %u chunks", pull.chunks_done, pull.chunks_total);
        ImGui::ProgressBar(frac, ImVec2(-FLT_MIN, 20.0F * scale), overlay);
        ImGui::TextColored(
            pull.failed ? kVecRed : (pull.succeeded ? kVecGreen : kVecMuted),
            "%s",
            pull.status_message.c_str());
        ImGui::TableSetColumnIndex(1);
        if (!pull.active && ImGui::Button("Dismiss", ImVec2(-FLT_MIN, 0.0F))) {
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
    if (pk.is_creator || st.seller_id == controller.config().user_id) {
        own.is_owned = true;
        own.is_creator = true;
    }
    if (pk.is_archived) {
        own.is_archived = true;
    }
    const float scale = (state.dpi_scale > 0.5F) ? state.dpi_scale : 1.0F;
    const auto& owned_tracks = own.local_tracks;

    if (ImGui::Button("<- Back to Storefront", ImVec2(0.0F, resolve_btn_height(32.0F * scale)))) {
        stop_active_music_preview(controller, state);
        state.selected_detail_pack_id.clear();
        state.selected_detail_store_id.clear();
        return;
    }
    ImGui::Spacing();

    // Hero Card
    ImGui::BeginChild("##detail_hero", ImVec2(0.0F, 0.0F), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
    if (ImGui::BeginTable("##hero_tbl", 2, ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("art", ImGuiTableColumnFlags_WidthFixed, 176.0F * scale);
        ImGui::TableSetupColumn("meta", ImGuiTableColumnFlags_WidthStretch, 1.0F);
        ImGui::TableNextRow();

        ImGui::TableSetColumnIndex(0);
        const TextureInfo cover_tex = state.textures.get_or_load_b64_info("pack_" + pk.pack_id, pk.cover_art_b64);
        DrawCoverImageInfo(cover_tex, ImVec2(160.0F * scale, 160.0F * scale), is_movie, 8.0F * scale);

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
        const float action_btn_h = resolve_btn_height(36.0F * scale);
        if (own.is_owned) {
            draw_ownership_badge(own.is_creator, own.is_archived, state.fonts.caption);
            ImGui::SameLine(0.0F, 10.0F);
            if (own.is_archived) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.76F, 0.50F, 0.08F, 1.0F));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.88F, 0.60F, 0.12F, 1.0F));
                if (ImGui::Button("Restore to Library", ImVec2(170.0F * scale, action_btn_h))) {
                    std::string err;
                    state.buyer_feedback_error = !controller.restore_library_pack(pk.pack_id, err);
                    state.buyer_feedback = state.buyer_feedback_error ? err : "Restored to active Library.";
                }
                ImGui::PopStyleColor(2);
            } else if (own.local_copy_present) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.13F, 0.60F, 0.34F, 1.0F));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.16F, 0.72F, 0.42F, 1.0F));
                if (ImGui::Button("Play", ImVec2(110.0F * scale, action_btn_h))) {
                    std::string err;
                    if (!play_album_or_list_from(controller, state, owned_tracks, 0U, err)) {
                        state.buyer_feedback_error = true;
                        state.buyer_feedback = err;
                    }
                }
                ImGui::PopStyleColor(2);
                ImGui::SameLine(0.0F, 8.0F);
                if (ImGui::Button("Open in Library", ImVec2(150.0F * scale, action_btn_h))) {
                    state.library_view_trash = false;
                    state.selected_library_pack_id = pk.pack_id;
                    state.active_tab = ActiveTab::MyLibrary;
                }
            } else {
                ImGui::BeginDisabled(pull.active || !own.seeder_online);
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.20F, 0.42F, 0.75F, 1.0F));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.26F, 0.50F, 0.86F, 1.0F));
                if (ImGui::Button("Re-download", ImVec2(140.0F * scale, action_btn_h))) {
                    std::string err;
                    state.buyer_feedback_error = !controller.start_redownload_and_pull(pk.pack_id, err);
                    state.buyer_feedback = state.buyer_feedback_error ? err : std::string{};
                }
                ImGui::PopStyleColor(2);
                ImGui::EndDisabled();
                set_redownload_tooltip(own);
                ImGui::SameLine(0.0F, 8.0F);
                if (ImGui::Button("Open in Library", ImVec2(140.0F * scale, action_btn_h))) {
                    state.library_view_trash = false;
                    state.selected_library_pack_id = pk.pack_id;
                    state.active_tab = ActiveTab::MyLibrary;
                }
                ImGui::SameLine(0.0F, 10.0F);
                draw_presence_badge(own.seeder_online, own.seeder_role, state.fonts.caption);
            }
        } else {
            ImGui::BeginDisabled(pull.active);
            const std::string buy_lbl = "Buy & Pull  " + format_usd_cents(pk.price_cents);
            const float buy_w = std::max(
                190.0F * scale,
                ImGui::CalcTextSize(buy_lbl.c_str()).x + ImGui::GetStyle().FramePadding.x * 2.0F);
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.13F, 0.60F, 0.34F, 1.0F));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.16F, 0.72F, 0.42F, 1.0F));
            if (ImGui::Button(buy_lbl.c_str(), ImVec2(buy_w, action_btn_h))) {
                std::string err;
                state.buyer_feedback_error = !controller.start_buy_and_pull(
                    st.seller_id, pk.pack_id, pk.price_cents, err, pk.title);
                state.buyer_feedback = state.buyer_feedback_error ? err : std::string{};
            }
            ImGui::PopStyleColor(2);
            if (!pk.trailer_pack_id.empty()) {
                ImGui::SameLine(0.0F, 10.0F);
                if (is_movie) {
                    if (ImGui::Button("Watch Trailer (60s)", ImVec2(165.0F * scale, action_btn_h))) {
                        start_video_trailer_preview_for_pack(controller, state, st, pk);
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
                    if (ImGui::Button(prev_lbl, ImVec2(165.0F * scale, action_btn_h))) {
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
                render_music_preview_progress_bar(controller, state, pk, 340.0F * scale, 14.0F * scale);
            }
        }
        ImGui::Spacing();
        {
            const bool copied_this =
                (state.copy_share_url_timer > 0.0F && state.last_copied_share_id == pk.pack_id);
            const float share_w = std::max(
                160.0F * scale,
                ImGui::CalcTextSize("Copy Share URL").x + ImGui::GetStyle().FramePadding.x * 2.0F);
            if (ImGui::Button(copied_this ? "Copied!" : "Copy Share URL", ImVec2(share_w, 0.0F))) {
                copy_share_url(controller, state, pk.pack_id, build_pack_share_url(pk.pack_id));
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("%s", build_pack_share_url(pk.pack_id).c_str());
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
            ImGui::TableNextRow(ImGuiTableRowFlags_None, std::max(36.0F * scale, ImGui::GetFrameHeight() + 6.0F * scale));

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
                if (ImGui::Button("Play", ImVec2(-FLT_MIN, 0.0F))) {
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

void select_pack_in_inspector(UiState& state, const std::string& store_id, const std::string& pack_id) {
    state.inspector_store_id = store_id;
    state.inspector_pack_id = pack_id;
    state.inspector_series_id.clear();
    state.inspector_preview_track_idx = -1;
    state.inspector_open = true;
}

void select_series_in_inspector(UiState& state, const std::string& series_id) {
    state.inspector_series_id = series_id;
    state.inspector_pack_id.clear();
    state.inspector_store_id.clear();
    state.inspector_preview_track_idx = -1;
    state.inspector_open = true;
}

void render_top_header_bar(DesktopController& controller, UiState& state) {
    const DesktopConfig cfg = controller.config();
    const bool connected = controller.is_server_connected();
    const bool store_open = controller.is_store_open();
    const auto notif_data = controller.drop_notifications();
    const float scale = (state.dpi_scale > 0.5F) ? state.dpi_scale : 1.0F;
    const float dt = ImGui::GetIO().DeltaTime;

    if (state.copy_server_url_timer > 0.0F) {
        state.copy_server_url_timer = std::max(0.0F, state.copy_server_url_timer - dt);
    }
    if (state.copy_share_url_timer > 0.0F) {
        state.copy_share_url_timer = std::max(0.0F, state.copy_share_url_timer - dt);
    }

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12.0F * scale, 8.0F * scale));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, kVecPanelBg);
    ImGui::BeginChild(
        "##top_header_bar",
        ImVec2(0.0F, 0.0F),
        ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY,
        ImGuiWindowFlags_NoScrollbar);

    const float avail_w = ImGui::GetContentRegionAvail().x;
    const bool compact_bar = (avail_w < 780.0F * scale);
    const std::string host_disp = format_server_display_host(cfg.server_http_url);
    const char* copy_lbl = (state.copy_server_url_timer > 0.0F) ? "Copied!" : "Copy";
    const float copy_btn_w = std::max(54.0F * scale, ImGui::CalcTextSize("Copied!").x + 16.0F * scale);
    const float edit_btn_w = std::max(44.0F * scale, ImGui::CalcTextSize("Edit").x + 16.0F * scale);
    const float host_text_w = ImGui::CalcTextSize(host_disp.c_str()).x;
    const float clamped_host_w = std::clamp(host_text_w + 4.0F * scale, 76.0F * scale, 185.0F * scale);
    const float ideal_pill_w =
        (10.0F + 12.0F + 6.0F + 8.0F + 6.0F + 10.0F) * scale + clamped_host_w + copy_btn_w + edit_btn_w;
    const float server_pill_w = compact_bar
        ? std::min(avail_w, ideal_pill_w)
        : std::min(ideal_pill_w, std::max(210.0F * scale, avail_w * 0.36F));
    const float right_actions_w = 185.0F * scale;
    const float search_w = compact_bar
        ? std::max(140.0F * scale, avail_w - right_actions_w - 10.0F * scale)
        : std::max(160.0F * scale, avail_w - server_pill_w - right_actions_w - 20.0F * scale);

    ImGui::SetNextItemWidth(search_w);
    ImGui::InputTextWithHint(
        "##topbar_search",
        "Search packs, series, creators, or tags...",
        state.buyer_search_buf.data(),
        state.buyer_search_buf.size());

    if (!compact_bar) {
        ImGui::SameLine(0.0F, 10.0F * scale);
    }

    // Always-visible Server URL / Connection Pill (Copy + Edit)
    {
        const float btn_h = std::max(24.0F * scale, ImGui::GetTextLineHeight() + 8.0F * scale);
        const float pill_h = std::max(34.0F * scale, btn_h + 10.0F * scale);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0F * scale, 4.0F * scale));
        ImGui::PushStyleColor(ImGuiCol_ChildBg, kVecCardBg);
        ImGui::BeginChild(
            "##server_url_pill",
            ImVec2(server_pill_w, pill_h),
            ImGuiChildFlags_Borders,
            ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

        const float inner_h = ImGui::GetContentRegionAvail().y;
        const float base_y = ImGui::GetCursorPosY();
        const float line_h = ImGui::GetTextLineHeight();
        const float text_off_y = std::max(0.0F, (inner_h - line_h) * 0.5F);
        const float btn_off_y = std::max(0.0F, (inner_h - btn_h) * 0.5F);

        ImGui::SetCursorPosY(base_y + text_off_y);
        const ImVec2 dot_pos = ImGui::GetCursorScreenPos();
        icons::draw_status_dot(
            ImGui::GetWindowDrawList(),
            ImVec2(dot_pos.x + 5.0F * scale, dot_pos.y + line_h * 0.5F),
            3.8F * scale,
            connected ? kColGreen : kColRed);
        ImGui::Dummy(ImVec2(12.0F * scale, line_h));
        ImGui::SameLine(0.0F, 6.0F * scale);

        const float btns_total_w = copy_btn_w + edit_btn_w + 14.0F * scale;
        const float host_w = std::max(60.0F * scale, ImGui::GetContentRegionAvail().x - btns_total_w);
        ImGui::SetCursorPosY(base_y + text_off_y);
        TextEllipsis(host_disp.c_str(), host_w, kVecText);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Server API URL: %s\nStatus: %s", cfg.server_http_url.c_str(), connected ? "Connected" : "Offline");
        }

        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0F);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 6.0F * scale);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(8.0F * scale, 4.0F * scale));
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.125F, 0.165F, 0.245F, 1.0F));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.180F, 0.235F, 0.345F, 1.0F));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.145F, 0.388F, 0.922F, 0.85F));
        ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.580F, 0.639F, 0.722F, 0.32F));

        ImGui::SameLine(0.0F, 8.0F * scale);
        ImGui::SetCursorPosY(base_y + btn_off_y);
        if (ImGui::Button(copy_lbl, ImVec2(copy_btn_w, 0.0F))) {
            ImGui::SetClipboardText(cfg.server_http_url.c_str());
            state.copy_server_url_timer = 1.8F;
            controller.push_toast("info", "Copied!", "Server URL copied: " + cfg.server_http_url, 3.0F);
        }
        ImGui::SameLine(0.0F, 6.0F * scale);
        ImGui::SetCursorPosY(base_y + btn_off_y);
        if (ImGui::Button("Edit", ImVec2(edit_btn_w, 0.0F))) {
            copy_to_buf(state.quick_server_url_buf.data(), state.quick_server_url_buf.size(), cfg.server_http_url);
            ImGui::OpenPopup("##server_url_popover");
        }
        ImGui::PopStyleColor(4);
        ImGui::PopStyleVar(3);
        if (ImGui::BeginPopup("##server_url_popover")) {
            ImGui::TextUnformatted("Server / Control Plane API URL");
            ImGui::SetNextItemWidth(320.0F * scale);
            ImGui::InputText("##quick_srv_url", state.quick_server_url_buf.data(), state.quick_server_url_buf.size());
            if (ImGui::SmallButton("127.0.0.1:8080")) {
                copy_to_buf(state.quick_server_url_buf.data(), state.quick_server_url_buf.size(), "http://127.0.0.1:8080");
            }
            ImGui::SameLine(0.0F, 6.0F);
            if (ImGui::SmallButton("api.kaarbit.ng")) {
                copy_to_buf(state.quick_server_url_buf.data(), state.quick_server_url_buf.size(), "https://api.kaarbit.ng");
            }
            ImGui::Spacing();
            ImGui::PushStyleColor(ImGuiCol_Button, kVecAccent);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kVecAccentHover);
            const float apply_w = std::max(
                160.0F * scale,
                ImGui::CalcTextSize("Apply & Reconnect").x + ImGui::GetStyle().FramePadding.x * 2.0F);
            if (ImGui::Button("Apply & Reconnect", ImVec2(apply_w, 0.0F))) {
                DesktopConfig next_cfg = cfg;
                next_cfg.server_http_url = state.quick_server_url_buf.data();
                std::string err;
                if (controller.connect(next_cfg, err)) {
                    sync_ui_buffers_from_controller(state, controller);
                    controller.push_toast("info", "Server Updated", "Connected to " + next_cfg.server_http_url, 4.0F);
                    ImGui::CloseCurrentPopup();
                } else {
                    controller.push_toast("error", "Connection Failed", err.empty() ? "Failed to connect." : err, 6.0F);
                }
            }
            ImGui::PopStyleColor(2);
            ImGui::SameLine();
            if (ImGui::Button("Cancel", ImVec2(80.0F * scale, 0.0F))) {
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
    }

    ImGui::SameLine(0.0F, 8.0F * scale);

    // Notification Bell with unread badge
    {
        const ImVec2 bell_pos = ImGui::GetCursorScreenPos();
        if (icon_transport_button(
                "hdr_notif_bell",
                icons::draw_bell_icon,
                notif_data.unread_count > 0 ? kColWhite : kColMuted,
                36.0F * scale,
                resolve_btn_height(34.0F * scale),
                false)) {
            state.open_notifications_popup = true;
            std::string err;
            (void)controller.refresh_notifications_now(err);
        }
        if (notif_data.unread_count > 0) {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImVec2 badge_c(bell_pos.x + 28.0F * scale, bell_pos.y + 8.0F * scale);
            dl->AddCircleFilled(badge_c, 8.5F * scale, kColAccent, 16);
            char cnt_buf[12]{};
            std::snprintf(cnt_buf, sizeof(cnt_buf), "%d", std::min(99, notif_data.unread_count));
            ScopedFont sf(state.fonts.caption);
            const ImVec2 tsz = ImGui::CalcTextSize(cnt_buf);
            dl->AddText(
                ImVec2(badge_c.x - tsz.x * 0.5F, badge_c.y - tsz.y * 0.5F),
                IM_COL32(255, 255, 255, 255),
                cnt_buf);
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Drop Notifications (%d unread)", notif_data.unread_count);
        }
    }

    if (state.open_notifications_popup) {
        ImGui::OpenPopup("##notifications_dropdown");
        state.open_notifications_popup = false;
    }
    ImGui::SetNextWindowSizeConstraints(ImVec2(340.0F * scale, 120.0F), ImVec2(400.0F * scale, 380.0F * scale));
    if (ImGui::BeginPopup("##notifications_dropdown")) {
        {
            ScopedFont hf(state.fonts.header);
            ImGui::Text("Drop Notifications");
        }
        ImGui::SameLine();
        if (notif_data.unread_count > 0 && ImGui::SmallButton("Mark all read")) {
            std::string err;
            (void)controller.mark_notifications_read({}, err);
        }
        ImGui::Separator();

        if (notif_data.notifications.empty()) {
            ImGui::TextColored(kVecMuted, "No author drop notifications yet.\nFollow a Series to get notified on new drops.");
        } else {
            for (const auto& n : notif_data.notifications) {
                ImGui::PushID(n.id.c_str());
                ImGui::PushStyleColor(
                    ImGuiCol_ChildBg,
                    n.is_read ? kVecPanelBg : kVecCardBg);
                ImGui::BeginChild("##notif_row", ImVec2(-FLT_MIN, 0.0F), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
                if (!n.is_read) {
                    ImGui::TextColored(kVecAccent, "NEW DROP");
                    ImGui::SameLine(0.0F, 8.0F);
                }
                {
                    ScopedFont sf(state.fonts.caption);
                    ImGui::TextColored(kVecMuted, "%s", n.created_at_utc.c_str());
                }
                ImGui::TextWrapped("%s", n.message.c_str());
                if (!n.pack_id.empty() && ImGui::SmallButton("Inspect Drop")) {
                    std::string err;
                    (void)controller.mark_notifications_read(n.id, err);
                    select_pack_in_inspector(state, {}, n.pack_id);
                    state.active_tab = ActiveTab::Discover;
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndChild();
                ImGui::PopStyleColor();
                ImGui::PopID();
            }
        }
        ImGui::EndPopup();
    }

    ImGui::SameLine(0.0F, 8.0F * scale);

    // User Account Pill
    {
        const std::string pill_lbl = truncate_utf8_ellipsis(
            cfg.user_handle + (store_open ? " [LIVE]" : ""),
            std::max(80.0F, ImGui::GetContentRegionAvail().x - 4.0F));
        ImGui::PushStyleColor(ImGuiCol_Button, kVecCardBg);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kVecCardHover);
        if (ImGui::Button(pill_lbl.c_str(), ImVec2(-FLT_MIN, resolve_btn_height(34.0F * scale)))) {
            sync_ui_buffers_from_controller(state, controller);
            state.settings_feedback.clear();
            state.settings_feedback_error = false;
            state.show_settings_popup = true;
            state.open_config_modal = true;
        }
        ImGui::PopStyleColor(2);
    }

    ImGui::EndChild();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
}

void render_series_cards_grid(
    DesktopController& controller,
    UiState& state,
    const std::vector<SeriesEntry>& series_items,
    const char* table_id) {
    if (series_items.empty()) {
        ImGui::TextColored(kVecMuted, "No series match the current filter. Create one in Manage Series!");
        return;
    }

    const float scale = (state.dpi_scale > 0.5F) ? state.dpi_scale : 1.0F;
    const float avail_w = ImGui::GetContentRegionAvail().x;
    const float spacing_x = 14.0F * scale;
    const int cols = std::clamp(static_cast<int>(avail_w / (230.0F * scale)), 1, 5);
    const float raw_w = (avail_w - spacing_x * static_cast<float>(cols - 1)) / static_cast<float>(cols);
    const float card_w = std::min(std::clamp(raw_w, 200.0F * scale, 280.0F * scale), std::max(150.0F * scale, avail_w - 4.0F * scale));
    const float grid_w = card_w * static_cast<float>(cols) + spacing_x * static_cast<float>(cols - 1);

    if (ImGui::BeginTable(table_id, cols, ImGuiTableFlags_SizingFixedSame | ImGuiTableFlags_NoHostExtendX, ImVec2(grid_w, 0.0F))) {
        for (int c = 0; c < cols; ++c) {
            ImGui::TableSetupColumn("##scol", ImGuiTableColumnFlags_WidthFixed, card_w);
        }
        for (std::size_t i = 0; i < series_items.size(); ++i) {
            if (static_cast<int>(i % static_cast<std::size_t>(cols)) == 0) {
                ImGui::TableNextRow();
            }
            ImGui::TableSetColumnIndex(static_cast<int>(i % static_cast<std::size_t>(cols)));
            const auto& s = series_items[i];
            const bool is_movie = (s.media_type == "MOVIE");
            const bool is_selected = (state.inspector_open && state.inspector_series_id == s.id);

            ImGui::PushID(s.id.c_str());
            ImGui::PushStyleColor(ImGuiCol_ChildBg, is_selected ? kVecCardHover : kVecCardBg);
            if (is_selected) {
                ImGui::PushStyleColor(ImGuiCol_Border, kVecAccent);
            }
            ImGui::BeginChild(
                "##series_card",
                ImVec2(card_w - 2.0F * scale, 336.0F * scale),
                ImGuiChildFlags_Borders,
                ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

            const ImVec2 card_min = ImGui::GetWindowPos();
            const ImVec2 card_max(card_min.x + ImGui::GetWindowWidth(), card_min.y + ImGui::GetWindowHeight());
            ImGui::PushClipRect(card_min, card_max, true);

            const float inner_w = ImGui::GetContentRegionAvail().x;
            const TextureInfo cover_tex = state.textures.get_or_load_b64_info("series_" + s.id, s.cover_url);
            DrawCoverImageInfo(cover_tex, ImVec2(inner_w, 126.0F * scale), is_movie, 10.0F * scale, true);
            if (ImGui::IsItemClicked()) {
                select_series_in_inspector(state, s.id);
            }

            {
                ScopedFont sf(state.fonts.caption);
                ImGui::TextColored(kVecAccent, "SERIES  |  %s", s.media_type.c_str());
            }
            {
                ScopedFont hf(state.fonts.header);
                if (SelectableEllipsis(s.title.c_str(), is_selected, inner_w, 26.0F * scale)) {
                    select_series_in_inspector(state, s.id);
                }
            }
            if (!s.description.empty()) {
                ScopedFont sf(state.fonts.caption);
                TextEllipsis(s.description.c_str(), inner_w, kVecMuted);
            }
            {
                ScopedFont sf(state.fonts.caption);
                ImGui::TextColored(
                    kVecMuted,
                    "%d episode%s  •  %d follower%s",
                    s.episode_count,
                    s.episode_count == 1 ? "" : "s",
                    s.follower_count,
                    s.follower_count == 1 ? "" : "s");
            }

            const float follow_btn_h = resolve_btn_height(30.0F * scale);
            const float rem_h = ImGui::GetContentRegionAvail().y - (follow_btn_h + 4.0F * scale);
            if (rem_h > 0.0F) {
                ImGui::Dummy(ImVec2(0.0F, rem_h));
            }

            if (s.is_following) {
                ImGui::PushStyleColor(ImGuiCol_Button, kVecPanelBg);
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kVecCardHover);
                if (ImGui::Button("Following", ImVec2(-FLT_MIN, follow_btn_h))) {
                    std::string err;
                    if (!controller.set_series_follow(s.id, false, err)) {
                        state.series_feedback_error = true;
                        state.series_feedback = err;
                    }
                }
                ImGui::PopStyleColor(2);
            } else {
                ImGui::PushStyleColor(ImGuiCol_Button, kVecAccent);
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kVecAccentHover);
                if (ImGui::Button("Follow Series", ImVec2(-FLT_MIN, follow_btn_h))) {
                    std::string err;
                    if (!controller.set_series_follow(s.id, true, err)) {
                        state.series_feedback_error = true;
                        state.series_feedback = err;
                    }
                }
                ImGui::PopStyleColor(2);
            }

            ImGui::PopClipRect();
            ImGui::EndChild();
            if (is_selected) {
                ImGui::PopStyleColor();
            }
            ImGui::PopStyleColor();
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
}

void render_series_view(DesktopController& controller, UiState& state) {
    const auto all_series = controller.series_list();
    const std::string_view search_sv(state.buyer_search_buf.data());

    ImGui::BeginChild("##series_toolbar", ImVec2(0.0F, 0.0F), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
    {
        ScopedFont hf(state.fonts.header);
        ImGui::TextUnformatted("Creator Series & Episodic Drops");
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Refresh")) {
        std::string err;
        (void)controller.refresh_series_now(err);
    }

    ImGui::Spacing();
    const float scale = (state.dpi_scale > 0.5F) ? state.dpi_scale : 1.0F;
    static constexpr const char* kFilterLabels[] = {"All Series", "Following", "Music", "Movies"};
    for (int i = 0; i < 4; ++i) {
        if (i > 0) {
            ImGui::SameLine(0.0F, 8.0F * scale);
        }
        const bool active = (state.series_filter_idx == i);
        const float w = std::max(
            104.0F * scale,
            ImGui::CalcTextSize(kFilterLabels[i]).x + ImGui::GetStyle().FramePadding.x * 2.0F);
        ImGui::PushStyleColor(ImGuiCol_Button, active ? kVecAccent : kVecCardBg);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, active ? kVecAccentHover : kVecCardHover);
        if (ImGui::Button(kFilterLabels[i], ImVec2(w, resolve_btn_height(30.0F * scale)))) {
            state.series_filter_idx = i;
        }
        ImGui::PopStyleColor(2);
    }
    ImGui::EndChild();
    ImGui::Spacing();

    std::vector<SeriesEntry> filtered;
    for (const auto& s : all_series) {
        if (state.series_filter_idx == 1 && !s.is_following) {
            continue;
        }
        if (state.series_filter_idx == 2 && s.media_type != "MUSIC") {
            continue;
        }
        if (state.series_filter_idx == 3 && s.media_type != "MOVIE") {
            continue;
        }
        if (!search_sv.empty() &&
            !icontains(s.title, search_sv) &&
            !icontains(s.description, search_sv)) {
            continue;
        }
        filtered.push_back(s);
    }

    ImGui::BeginChild("##series_grid_scroll", ImVec2(0.0F, 0.0F), ImGuiChildFlags_None);
    render_series_cards_grid(controller, state, filtered, "##series_page_grid");
    ImGui::EndChild();
}

void render_manage_series_view(HWND hwnd, DesktopController& controller, UiState& state) {
    const DesktopConfig cfg = controller.config();
    const auto all_series = controller.series_list();
    std::vector<SeriesEntry> my_series;
    for (const auto& s : all_series) {
        if (s.creator_id == cfg.user_id) {
            my_series.push_back(s);
        }
    }

    const float body_h = std::max(220.0F, ImGui::GetContentRegionAvail().y);
    if (ImGui::BeginTable("##manage_series_split", 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_SizingStretchProp, ImVec2(0.0F, body_h))) {
        ImGui::TableSetupColumn("create", ImGuiTableColumnFlags_WidthStretch, 0.44F);
        ImGui::TableSetupColumn("list", ImGuiTableColumnFlags_WidthStretch, 0.56F);
        ImGui::TableNextRow();

        ImGui::TableSetColumnIndex(0);
        ImGui::BeginChild("##create_series_panel", ImVec2(0.0F, body_h - 4.0F), ImGuiChildFlags_Borders);
        {
            ScopedFont hf(state.fonts.header);
            ImGui::TextUnformatted("Create New Series");
        }
        ImGui::TextColored(kVecMuted, "Followers receive automatic drop notifications whenever you publish an episode.");
        ImGui::Separator();

        ImGui::TextUnformatted("Series Title");
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::InputTextWithHint("##ser_title", "e.g. Midnight Sessions", state.series_title_buf.data(), state.series_title_buf.size());

        ImGui::TextUnformatted("Description");
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::InputTextMultiline("##ser_desc", state.series_desc_buf.data(), state.series_desc_buf.size(), ImVec2(-FLT_MIN, 82.0F));

        ImGui::TextUnformatted("Media Format");
        ImGui::RadioButton("Music##ser_mt_music", &state.series_media_type_idx, 0);
        ImGui::SameLine();
        ImGui::RadioButton("Movie##ser_mt_movie", &state.series_media_type_idx, 1);
        ImGui::SameLine();
        ImGui::RadioButton("Mixed##ser_mt_mixed", &state.series_media_type_idx, 2);

        const float scale = (state.dpi_scale > 0.5F) ? state.dpi_scale : 1.0F;
        ImGui::TextUnformatted("Series Cover Art (Optional)");
        const float browse_w = 96.0F * scale;
        ImGui::SetNextItemWidth(std::max(100.0F * scale, ImGui::GetContentRegionAvail().x - browse_w - 10.0F * scale));
        ImGui::InputText("##ser_cover", state.series_cover_path_buf.data(), state.series_cover_path_buf.size());
        ImGui::SameLine();
        if (ImGui::Button("Browse...", ImVec2(browse_w, 0.0F))) {
            std::filesystem::path img;
            if (pick_image_file_dialog(hwnd, img)) {
                copy_to_buf(state.series_cover_path_buf.data(), state.series_cover_path_buf.size(), img.string());
            }
        }

        ImGui::Spacing();
        ImGui::PushStyleColor(ImGuiCol_Button, kVecAccent);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kVecAccentHover);
        if (ImGui::Button("Create Series", ImVec2(170.0F * scale, resolve_btn_height(36.0F * scale)))) {
            static constexpr const char* kSerTypes[] = {"MUSIC", "MOVIE", "MIXED"};
            const int mt_idx = std::clamp(state.series_media_type_idx, 0, 2);
            SeriesEntry created{};
            std::string err;
            if (controller.create_series(
                    state.series_title_buf.data(),
                    state.series_desc_buf.data(),
                    std::filesystem::path(state.series_cover_path_buf.data()),
                    kSerTypes[mt_idx],
                    created,
                    err)) {
                state.series_feedback_error = false;
                state.series_feedback = "Created series: " + created.title;
                state.creator_selected_series_id = created.id;
                state.series_title_buf[0] = '\0';
                state.series_desc_buf[0] = '\0';
                state.series_cover_path_buf[0] = '\0';
            } else {
                state.series_feedback_error = true;
                state.series_feedback = err;
            }
        }
        ImGui::PopStyleColor(2);

        if (!state.series_feedback.empty()) {
            ImGui::Spacing();
            ImGui::PushStyleColor(ImGuiCol_Text, state.series_feedback_error ? kVecRed : kVecGreen);
            ImGui::TextWrapped("%s", state.series_feedback.c_str());
            ImGui::PopStyleColor();
        }
        ImGui::EndChild();

        ImGui::TableSetColumnIndex(1);
        ImGui::BeginChild("##my_series_list", ImVec2(0.0F, body_h - 4.0F), ImGuiChildFlags_Borders);
        {
            ScopedFont hf(state.fonts.header);
            ImGui::Text("Your Series (%zu)", my_series.size());
        }
        ImGui::Separator();

        if (my_series.empty()) {
            ImGui::TextColored(kVecMuted, "You have not created any series yet.");
        } else {
            for (const auto& s : my_series) {
                ImGui::PushID(s.id.c_str());
                ImGui::PushStyleColor(ImGuiCol_ChildBg, kVecCardBg);
                ImGui::BeginChild("##my_ser_row", ImVec2(0.0F, 0.0F), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
                const float m_scale = (state.dpi_scale > 0.5F) ? state.dpi_scale : 1.0F;
                const TextureInfo tex = state.textures.get_or_load_b64_info("series_" + s.id, s.cover_url);
                DrawCoverImageInfo(tex, ImVec2(54.0F * m_scale, 54.0F * m_scale), s.media_type == "MOVIE", 8.0F * m_scale, true);
                ImGui::SameLine(0.0F, 12.0F * m_scale);
                ImGui::BeginGroup();
                {
                    ScopedFont hf(state.fonts.header);
                    ImGui::TextUnformatted(s.title.c_str());
                }
                {
                    ScopedFont sf(state.fonts.caption);
                    ImGui::TextColored(
                        kVecMuted,
                        "%s  •  %d episodes  •  %d followers",
                        s.media_type.c_str(),
                        s.episode_count,
                        s.follower_count);
                }
                if (ImGui::SmallButton("Publish Episode")) {
                    state.creator_selected_series_id = s.id;
                    state.creator_episode_number = s.episode_count + 1;
                    state.active_tab = ActiveTab::PublishPack;
                }
                ImGui::SameLine(0.0F, 8.0F);
                if (ImGui::SmallButton("Inspect")) {
                    select_series_in_inspector(state, s.id);
                }
                ImGui::EndGroup();
                ImGui::EndChild();
                ImGui::PopStyleColor();
                ImGui::PopID();
            }
        }
        ImGui::EndChild();

        ImGui::EndTable();
    }
}

void render_detail_drawer(DesktopController& controller, UiState& state, float workspace_h) {
    if (!state.inspector_open) {
        return;
    }

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float scale = (state.dpi_scale > 0.5F) ? state.dpi_scale : 1.0F;
    const PullProgressState pull = controller.pull_progress();
    const auto stores = controller.online_stores();
    const auto all_series = controller.series_list();

    // Resolve selected pack or series
    const OnlineStoreEntry* sel_store = nullptr;
    const OnlinePackEntry* sel_pack = nullptr;
    if (!state.inspector_pack_id.empty()) {
        for (const auto& st : stores) {
            if (!state.inspector_store_id.empty() && st.store_id != state.inspector_store_id) {
                continue;
            }
            for (const auto& pk : st.packs) {
                if (pk.pack_id == state.inspector_pack_id) {
                    sel_store = &st;
                    sel_pack = &pk;
                    break;
                }
            }
            if (sel_pack != nullptr) {
                break;
            }
        }
    }

    const SeriesEntry* sel_series = nullptr;
    if (!state.inspector_series_id.empty()) {
        for (const auto& s : all_series) {
            if (s.id == state.inspector_series_id) {
                sel_series = &s;
                break;
            }
        }
    }

    if (sel_pack == nullptr && sel_series == nullptr) {
        state.inspector_open = false;
        return;
    }

    const float drawer_w = std::min(
        std::clamp(vp->WorkSize.x * 0.38F, 340.0F * scale, 480.0F * scale),
        std::max(280.0F, vp->WorkSize.x - 32.0F));
    const ImVec2 drawer_pos(vp->WorkPos.x + vp->WorkSize.x - drawer_w, vp->WorkPos.y);
    const ImVec2 drawer_sz(drawer_w, std::max(260.0F, workspace_h + 16.0F));

    // Dim scrim behind the slide-over drawer
    ImDrawList* bg_dl = ImGui::GetBackgroundDrawList();
    (void)bg_dl;
    ImGui::SetNextWindowPos(vp->WorkPos);
    ImGui::SetNextWindowSize(ImVec2(std::max(1.0F, vp->WorkSize.x - drawer_w), drawer_sz.y));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.02F, 0.03F, 0.05F, 0.55F));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0F);
    ImGui::Begin(
        "##detail_drawer_scrim",
        nullptr,
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings);
    if (ImGui::IsWindowHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        state.inspector_open = false;
    }
    ImGui::End();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();

    if (!ImGui::GetIO().WantTextInput && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        state.inspector_open = false;
        return;
    }

    ImGui::SetNextWindowPos(drawer_pos);
    ImGui::SetNextWindowSize(drawer_sz);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(18.0F * scale, 16.0F * scale));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(10.0F * scale, 10.0F * scale));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0F);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, kVecPanelBg);
    ImGui::Begin(
        "##detail_slideover_drawer",
        nullptr,
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings);

    // Drawer Header
    {
        ScopedFont hf(state.fonts.header);
        ImGui::TextUnformatted(sel_series != nullptr ? "Series Details" : "Pack Details");
    }
    const float close_w = std::max(
        68.0F * scale,
        ImGui::CalcTextSize("Close").x + ImGui::GetStyle().FramePadding.x * 2.0F);
    ImGui::SameLine(std::max(140.0F * scale, ImGui::GetWindowContentRegionMax().x - close_w));
    if (ImGui::Button("Close", ImVec2(close_w, 0.0F))) {
        state.inspector_open = false;
    }
    ImGui::Separator();

    if (sel_series != nullptr) {
        const bool is_movie = (sel_series->media_type == "MOVIE");
        const float art_sz = ImGui::GetContentRegionAvail().x;
        const TextureInfo cover_tex = state.textures.get_or_load_b64_info("series_" + sel_series->id, sel_series->cover_url);
        DrawCoverImageInfo(cover_tex, ImVec2(art_sz, art_sz * 0.62F), is_movie, 12.0F, true);

        {
            ScopedFont sf(state.fonts.caption);
            ImGui::TextColored(kVecAccent, "SERIES  |  %s", sel_series->media_type.c_str());
        }
        {
            ScopedFont hf(state.fonts.header);
            ImGui::TextWrapped("%s", sel_series->title.c_str());
        }
        if (!sel_series->description.empty()) {
            ImGui::TextWrapped("%s", sel_series->description.c_str());
        }
        {
            ScopedFont sf(state.fonts.caption);
            ImGui::TextColored(
                kVecMuted,
                "%d episode%s  •  %d follower%s",
                sel_series->episode_count,
                sel_series->episode_count == 1 ? "" : "s",
                sel_series->follower_count,
                sel_series->follower_count == 1 ? "" : "s");
        }

        if (sel_series->is_following) {
            ImGui::PushStyleColor(ImGuiCol_Button, kVecCardBg);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kVecCardHover);
            if (ImGui::Button("Following Series", ImVec2(-FLT_MIN, resolve_btn_height(38.0F * scale)))) {
                std::string err;
                (void)controller.set_series_follow(sel_series->id, false, err);
            }
            ImGui::PopStyleColor(2);
        } else {
            ImGui::PushStyleColor(ImGuiCol_Button, kVecAccent);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kVecAccentHover);
            if (ImGui::Button("Follow Series", ImVec2(-FLT_MIN, resolve_btn_height(38.0F * scale)))) {
                std::string err;
                (void)controller.set_series_follow(sel_series->id, true, err);
            }
            ImGui::PopStyleColor(2);
        }

        {
            const bool copied_this =
                (state.copy_share_url_timer > 0.0F && state.last_copied_share_id == sel_series->id);
            if (ImGui::Button(copied_this ? "Copied!" : "Copy Share URL", ImVec2(-FLT_MIN, resolve_btn_height(32.0F * scale)))) {
                copy_share_url(controller, state, sel_series->id, build_series_share_url(sel_series->id));
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("%s", build_series_share_url(sel_series->id).c_str());
            }
        }

        ImGui::Separator();
        {
            ScopedFont sf(state.fonts.caption);
            ImGui::TextColored(kVecMuted, "EPISODES IN THIS SERIES");
        }
        int ep_shown = 0;
        for (const auto& st : stores) {
            for (const auto& pk : st.packs) {
                if (!pk.is_trailer && pk.series_id == sel_series->id) {
                    ++ep_shown;
                    ImGui::PushID(pk.pack_id.c_str());
                    char ep_lbl[192]{};
                    if (pk.episode_number > 0) {
                        std::snprintf(ep_lbl, sizeof(ep_lbl), "Ep %d: %s", pk.episode_number, pk.title.c_str());
                    } else {
                        std::snprintf(ep_lbl, sizeof(ep_lbl), "%s", pk.title.c_str());
                    }
                    if (SelectableEllipsis(ep_lbl, false, ImGui::GetContentRegionAvail().x)) {
                        select_pack_in_inspector(state, st.store_id, pk.pack_id);
                    }
                    ImGui::PopID();
                }
            }
        }
        if (ep_shown == 0) {
            ImGui::TextColored(kVecMuted, "No online episodes right now.");
        }
    } else if (sel_pack != nullptr && sel_store != nullptr) {
        const auto& st = *sel_store;
        const auto& pk = *sel_pack;
        const bool is_movie = (pk.media_type == "MOVIE");
        const bool is_stacked = (!pk.series_id.empty() || pk.file_count > 1U);
        OwnedPackStatus own = controller.get_pack_ownership_status(pk.pack_id);
        if (pk.is_owned) {
            own.is_owned = true;
        }
        if (pk.is_creator || st.seller_id == controller.config().user_id) {
            own.is_owned = true;
            own.is_creator = true;
        }
        if (pk.is_archived) {
            own.is_archived = true;
        }

        const float art_w = ImGui::GetContentRegionAvail().x;
        const TextureInfo cover_tex = state.textures.get_or_load_b64_info("pack_" + pk.pack_id, pk.cover_art_b64);
        DrawCoverImageInfo(cover_tex, ImVec2(art_w, art_w * 0.62F), is_movie, 12.0F, is_stacked);

        {
            ScopedFont sf(state.fonts.caption);
            if (!pk.series_title.empty()) {
                ImGui::TextColored(kVecAccent, "%s  •  Ep %d", pk.series_title.c_str(), std::max(1, pk.episode_number));
            } else {
                ImGui::TextColored(kVecAccent, "%s  •  %u %s", pk.media_type.c_str(), pk.file_count, pk.file_count == 1U ? "FILE" : "TRACKS");
            }
        }
        {
            ScopedFont hf(state.fonts.header);
            ImGui::TextWrapped("%s", pk.title.c_str());
        }
        const std::string creator = !pk.artist.empty() ? pk.artist : (!st.store_name.empty() ? st.store_name : short_uuid(st.store_id));
        TextEllipsis(creator.c_str(), ImGui::GetContentRegionAvail().x, kVecMuted);

        draw_reputation_pill(st.reputation_tag, state.fonts.caption);
        ImGui::SameLine(0.0F, 8.0F);
        draw_star_rating_badge(
            pk.pack_rating_count > 0 ? pk.pack_avg_rating : st.avg_rating,
            pk.pack_rating_count > 0 ? pk.pack_rating_count : st.rating_count,
            state.fonts.caption);

        // Series follow toggle if pack belongs to a series
        if (!pk.series_id.empty()) {
            const SeriesEntry* parent_ser = nullptr;
            for (const auto& s : all_series) {
                if (s.id == pk.series_id) {
                    parent_ser = &s;
                    break;
                }
            }
            if (parent_ser != nullptr) {
                const bool following = parent_ser->is_following;
                ImGui::PushStyleColor(ImGuiCol_Button, following ? kVecCardBg : kVecCardHover);
                if (ImGui::Button(following ? "Following Series" : "+ Follow Series", ImVec2(-FLT_MIN, resolve_btn_height(30.0F * scale)))) {
                    std::string err;
                    (void)controller.set_series_follow(parent_ser->id, !following, err);
                }
                ImGui::PopStyleColor();
            }
        }

        // Primary CTA: Buy Full Pack / Download / Play / Restore
        if (own.is_owned) {
            draw_ownership_badge(own.is_creator, own.is_archived, state.fonts.caption);
            if (own.is_archived) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.76F, 0.50F, 0.08F, 1.0F));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.88F, 0.60F, 0.12F, 1.0F));
                if (ImGui::Button("Restore to Library", ImVec2(-FLT_MIN, resolve_btn_height(40.0F * scale)))) {
                    std::string err;
                    state.buyer_feedback_error = !controller.restore_library_pack(pk.pack_id, err);
                    state.buyer_feedback = state.buyer_feedback_error ? err : "Restored to active Library.";
                }
                ImGui::PopStyleColor(2);
            } else if (own.local_copy_present) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.13F, 0.60F, 0.34F, 1.0F));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.16F, 0.72F, 0.42F, 1.0F));
                if (ImGui::Button("Play Full Pack", ImVec2(-FLT_MIN, resolve_btn_height(38.0F * scale)))) {
                    std::string err;
                    if (!play_album_or_list_from(controller, state, own.local_tracks, 0U, err)) {
                        state.buyer_feedback_error = true;
                        state.buyer_feedback = err;
                    }
                }
                ImGui::PopStyleColor(2);
                if (ImGui::Button("Open in Library", ImVec2(-FLT_MIN, resolve_btn_height(32.0F * scale)))) {
                    state.library_view_trash = false;
                    state.selected_library_pack_id = pk.pack_id;
                    state.active_tab = ActiveTab::MyLibrary;
                    state.inspector_open = false;
                }
            } else {
                ImGui::BeginDisabled(pull.active || !own.seeder_online);
                ImGui::PushStyleColor(ImGuiCol_Button, kVecAccent);
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kVecAccentHover);
                if (ImGui::Button("Download Pack", ImVec2(-FLT_MIN, resolve_btn_height(38.0F * scale)))) {
                    std::string err;
                    state.buyer_feedback_error = !controller.start_redownload_and_pull(pk.pack_id, err);
                    state.buyer_feedback = state.buyer_feedback_error ? err : std::string{};
                }
                ImGui::PopStyleColor(2);
                ImGui::EndDisabled();
                set_redownload_tooltip(own);
                if (ImGui::Button("Open in Library", ImVec2(-FLT_MIN, resolve_btn_height(32.0F * scale)))) {
                    state.library_view_trash = false;
                    state.selected_library_pack_id = pk.pack_id;
                    state.active_tab = ActiveTab::MyLibrary;
                    state.inspector_open = false;
                }
            }
        } else {
            ImGui::BeginDisabled(pull.active);
            const std::string buy_lbl = "Buy Full Pack  " + format_usd_cents(pk.price_cents);
            ImGui::PushStyleColor(ImGuiCol_Button, kVecAccent);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kVecAccentHover);
            if (ImGui::Button(buy_lbl.c_str(), ImVec2(-FLT_MIN, resolve_btn_height(40.0F * scale)))) {
                stop_active_music_preview(controller, state);
                std::string err;
                state.buyer_feedback_error = !controller.start_buy_and_pull(
                    st.seller_id, pk.pack_id, pk.price_cents, err, pk.title);
                state.buyer_feedback = state.buyer_feedback_error ? err : std::string{};
            }
            ImGui::PopStyleColor(2);
            ImGui::EndDisabled();
        }

        if (!is_movie && !pk.trailer_pack_id.empty() && !own.is_owned) {
            render_music_preview_progress_bar(controller, state, pk, -FLT_MIN, 12.0F);
        }

        {
            const bool copied_this =
                (state.copy_share_url_timer > 0.0F && state.last_copied_share_id == pk.pack_id);
            if (ImGui::Button(copied_this ? "Copied!" : "Copy Share URL", ImVec2(-FLT_MIN, resolve_btn_height(32.0F * scale)))) {
                copy_share_url(controller, state, pk.pack_id, build_pack_share_url(pk.pack_id));
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("%s", build_pack_share_url(pk.pack_id).c_str());
            }
        }

        ImGui::Separator();
        {
            ScopedFont sf(state.fonts.caption);
            ImGui::TextColored(kVecMuted, "TRACKLIST");
        }

        const std::size_t row_count = !own.local_tracks.empty()
            ? own.local_tracks.size()
            : (!pk.track_names.empty() ? pk.track_names.size() : static_cast<std::size_t>(std::max(1U, pk.file_count)));

        ImGui::BeginChild("##inspector_tracks_scroll", ImVec2(0.0F, 0.0F), ImGuiChildFlags_None);
        for (std::size_t i = 0; i < row_count; ++i) {
            ImGui::PushID(static_cast<int>(i));
            std::string tr_name;
            if (i < own.local_tracks.size()) {
                tr_name = own.local_tracks[i].relative_path.empty()
                    ? own.local_tracks[i].file_name
                    : own.local_tracks[i].relative_path;
            } else if (i < pk.track_names.size()) {
                tr_name = pk.track_names[i];
            } else if (i == 0U && !pk.file_name.empty()) {
                tr_name = pk.file_name;
            } else {
                tr_name = "Track " + std::to_string(i + 1U);
            }

            const float btn_w = 72.0F * scale;
            const float num_w = 28.0F * scale;
            const float lbl_w = std::max(60.0F, ImGui::GetContentRegionAvail().x - btn_w - num_w - 14.0F);
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(kVecMuted, "%02zu", i + 1U);
            ImGui::SameLine(0.0F, 6.0F);
            TextEllipsis(tr_name.c_str(), lbl_w, kVecText);
            ImGui::SameLine(std::max(num_w + 68.0F, ImGui::GetWindowContentRegionMax().x - btn_w));

            if (i < own.local_tracks.size()) {
                if (ImGui::SmallButton("Play")) {
                    std::string err;
                    (void)play_album_or_list_from(controller, state, own.local_tracks, i, err);
                }
            } else if (!pk.trailer_pack_id.empty()) {
                const bool is_prev = (state.active_music_preview_pack_id == pk.pack_id &&
                                      state.inspector_preview_track_idx == static_cast<int>(i));
                if (ImGui::SmallButton(is_prev ? "Stop" : (is_movie ? "60s" : "30s"))) {
                    state.inspector_preview_track_idx = static_cast<int>(i);
                    if (is_movie) {
                        start_video_trailer_preview_for_pack(controller, state, st, pk);
                    } else {
                        toggle_music_preview_for_pack(controller, state, st, pk);
                    }
                }
            } else {
                ImGui::TextColored(kVecMuted, "Locked");
            }
            ImGui::PopID();
        }
        ImGui::EndChild();
    }

    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(3);
}

void render_storefront_view(DesktopController& controller, UiState& state) {
    const float scale = (state.dpi_scale > 0.5F) ? state.dpi_scale : 1.0F;
    const PullProgressState pull = controller.pull_progress();
    const auto stores = controller.online_stores();
    const auto all_series = controller.series_list();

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

    // Featured Hero Banner (full-width rounded card with warm gradient backdrop)
    {
        const SeriesEntry* feat_series = all_series.empty() ? nullptr : &all_series.front();
        const OnlineStoreEntry* feat_store = nullptr;
        const OnlinePackEntry* feat_pack = nullptr;
        for (const auto& st : stores) {
            for (const auto& pk : st.packs) {
                if (!pk.is_trailer) {
                    feat_store = &st;
                    feat_pack = &pk;
                    break;
                }
            }
            if (feat_pack != nullptr) {
                break;
            }
        }

        const ImVec2 hero_pos = ImGui::GetCursorScreenPos();
        const float hero_w = ImGui::GetContentRegionAvail().x;
        const float hero_h = 152.0F * scale;
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilledMultiColor(
            hero_pos,
            ImVec2(hero_pos.x + hero_w, hero_pos.y + hero_h),
            IM_COL32(20, 44, 92, 255),
            IM_COL32(17, 22, 34, 255),
            IM_COL32(11, 14, 20, 255),
            IM_COL32(16, 30, 62, 255));
        dl->AddRect(
            hero_pos,
            ImVec2(hero_pos.x + hero_w, hero_pos.y + hero_h),
            IM_COL32(148, 163, 184, 36),
            14.0F,
            0,
            1.0F);

        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.0F, 0.0F, 0.0F, 0.0F));
        ImGui::BeginChild(
            "##discover_hero_banner",
            ImVec2(hero_w, hero_h),
            ImGuiChildFlags_None,
            ImGuiWindowFlags_NoScrollbar);
        ImGui::SetCursorPos(ImVec2(20.0F * scale, 16.0F * scale));
        ImGui::BeginGroup();
        {
            ScopedFont sf(state.fonts.caption);
            ImGui::TextColored(
                kVecAccentHover,
                feat_series != nullptr ? "FEATURED SERIES" : (feat_pack != nullptr ? "FEATURED RELEASE" : "KAARBIT STOREFRONT"));
        }
        {
            ScopedFont tf(state.fonts.title);
            const char* hero_title = feat_series != nullptr
                ? feat_series->title.c_str()
                : (feat_pack != nullptr ? feat_pack->title.c_str() : "Direct-to-Creator Media");
            TextEllipsis(hero_title, std::max(140.0F, hero_w - 40.0F), kVecText);
        }
        if (feat_store != nullptr) {
            draw_reputation_pill(feat_store->reputation_tag, state.fonts.caption);
            ImGui::SameLine(0.0F, 10.0F);
        }
        if (feat_series != nullptr) {
            ImGui::TextColored(
                kVecMuted,
                "%d episodes  •  %d followers",
                feat_series->episode_count,
                feat_series->follower_count);
            ImGui::SameLine(0.0F, 14.0F * scale);
            const char* follow_lbl = feat_series->is_following ? "Following" : "Follow Series";
            const float follow_w = std::max(
                128.0F * scale,
                ImGui::CalcTextSize(follow_lbl).x + ImGui::GetStyle().FramePadding.x * 2.0F);
            ImGui::PushStyleColor(ImGuiCol_Button, feat_series->is_following ? kVecCardBg : kVecAccent);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, feat_series->is_following ? kVecCardHover : kVecAccentHover);
            if (ImGui::Button(follow_lbl, ImVec2(follow_w, 0.0F))) {
                std::string err;
                (void)controller.set_series_follow(feat_series->id, !feat_series->is_following, err);
            }
            ImGui::PopStyleColor(2);
            if (!feat_series->latest_pack_id.empty()) {
                ImGui::SameLine(0.0F, 8.0F * scale);
                const float prev_w = std::max(
                    132.0F * scale,
                    ImGui::CalcTextSize("Preview Latest").x + ImGui::GetStyle().FramePadding.x * 2.0F);
                if (ImGui::Button("Preview Latest", ImVec2(prev_w, 0.0F))) {
                    select_pack_in_inspector(state, {}, feat_series->latest_pack_id);
                }
            }
        } else if (feat_pack != nullptr && feat_store != nullptr) {
            ImGui::TextColored(kVecMuted, "%s", feat_pack->artist.empty() ? feat_store->store_name.c_str() : feat_pack->artist.c_str());
            ImGui::SameLine(0.0F, 14.0F * scale);
            const float insp_w = std::max(
                150.0F * scale,
                ImGui::CalcTextSize("Preview & Inspect").x + ImGui::GetStyle().FramePadding.x * 2.0F);
            ImGui::PushStyleColor(ImGuiCol_Button, kVecAccent);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kVecAccentHover);
            if (ImGui::Button("Preview & Inspect", ImVec2(insp_w, 0.0F))) {
                select_pack_in_inspector(state, feat_store->store_id, feat_pack->pack_id);
            }
            ImGui::PopStyleColor(2);
        } else {
            ImGui::TextColored(kVecMuted, "Publish a pack or follow a creator series to populate live creator drops.");
        }
        ImGui::EndGroup();
        ImGui::EndChild();
        ImGui::PopStyleColor();
    }

    ImGui::Spacing();

    // Discovery Shelves + Media Category + Tag Chips
    ImGui::BeginChild("##sf_toolbar", ImVec2(0.0F, 0.0F), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
    {
        const float toolbar_max_x = ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x;
        const float pill_h = resolve_btn_height(30.0F * scale);
        const float pill_pad_x = ImGui::GetStyle().FramePadding.x * 2.0F;
        const float pill_gap = 6.0F * scale;
        bool first_in_row = true;
        auto place_pill = [&](float w) -> bool {
            bool same_line = false;
            if (!first_in_row) {
                const float last_x = ImGui::GetItemRectMax().x;
                if (last_x + w + pill_gap + 2.0F <= toolbar_max_x) {
                    ImGui::SameLine(0.0F, pill_gap);
                    same_line = true;
                }
            }
            first_in_row = false;
            return same_line;
        };
        auto draw_vertical_divider = [&]() {
            const float div_pad = 8.0F * scale;
            const float last_x = ImGui::GetItemRectMax().x;
            if (last_x + div_pad * 2.0F + 80.0F * scale < toolbar_max_x) {
                ImGui::SameLine(0.0F, div_pad);
                const ImVec2 p = ImGui::GetCursorScreenPos();
                const float div_h = 18.0F * scale;
                const float y0 = p.y + (pill_h - div_h) * 0.5F;
                ImGui::GetWindowDrawList()->AddLine(
                    ImVec2(p.x, y0),
                    ImVec2(p.x, y0 + div_h),
                    IM_COL32(148, 163, 184, 72),
                    1.0F);
                ImGui::Dummy(ImVec2(1.0F, pill_h));
            }
        };

        ImGui::PushID("sort_tabs");
        auto shelf_tab = [&](const char* label, DiscoveryShelf val) {
            const float w = std::max(56.0F * scale, ImGui::CalcTextSize(label).x + pill_pad_x);
            (void)place_pill(w);
            const bool active = (state.discovery_shelf == val);
            ImGui::PushStyleColor(ImGuiCol_Button, active ? kVecAccent : kVecCardBg);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, active ? kVecAccentHover : kVecCardHover);
            if (ImGui::Button(label, ImVec2(w, pill_h))) {
                state.discovery_shelf = val;
            }
            ImGui::PopStyleColor(2);
        };
        shelf_tab("Trending", DiscoveryShelf::Trending);
        shelf_tab("Top Rated", DiscoveryShelf::TopRated);
        shelf_tab("New Drops", DiscoveryShelf::NewDrops);
        shelf_tab("Series", DiscoveryShelf::Series);
        shelf_tab("All", DiscoveryShelf::All);
        ImGui::PopID();

        draw_vertical_divider();

        ImGui::PushID("media_filters");
        auto cat_pill = [&](const char* label, BuyerMediaFilter val) {
            const float w = std::max(64.0F * scale, ImGui::CalcTextSize(label).x + pill_pad_x);
            (void)place_pill(w);
            const bool active = (state.buyer_filter == val);
            ImGui::PushStyleColor(ImGuiCol_Button, active ? kVecAccent : kVecPanelBg);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, active ? kVecAccentHover : kVecCardHover);
            if (ImGui::Button(label, ImVec2(w, pill_h))) {
                state.buyer_filter = val;
            }
            ImGui::PopStyleColor(2);
        };
        cat_pill("All Media", BuyerMediaFilter::All);
        cat_pill("Music", BuyerMediaFilter::Music);
        cat_pill("Movies", BuyerMediaFilter::Movies);
        ImGui::PopID();

        draw_vertical_divider();

        const float trusted_w = std::max(78.0F * scale, ImGui::CalcTextSize("Trusted").x + pill_pad_x);
        (void)place_pill(trusted_w);
        ImGui::PushStyleColor(
            ImGuiCol_Button,
            state.trusted_only ? ImVec4(0.13F, 0.62F, 0.35F, 1.0F) : kVecPanelBg);
        ImGui::PushStyleColor(
            ImGuiCol_ButtonHovered,
            state.trusted_only ? ImVec4(0.16F, 0.72F, 0.42F, 1.0F) : kVecCardHover);
        if (ImGui::Button("Trusted", ImVec2(trusted_w, pill_h))) {
            state.trusted_only = !state.trusted_only;
        }
        ImGui::PopStyleColor(2);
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

        ImGui::Dummy(ImVec2(0.0F, 4.0F * scale));
        ImGui::Separator();
        ImGui::Dummy(ImVec2(0.0F, 4.0F * scale));

        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8.0F * scale, 8.0F * scale));
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(10.0F * scale, 5.0F * scale));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 12.0F * scale);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0F);

        const float pad_x = ImGui::GetStyle().FramePadding.x * 2.0F;
        const bool all_tags_active = state.active_tag_filters.empty();
        ImGui::PushStyleColor(ImGuiCol_Button, all_tags_active ? kVecAccent : kVecPanelBg);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, all_tags_active ? kVecAccentHover : kVecCardHover);
        ImGui::PushStyleColor(
            ImGuiCol_Border,
            all_tags_active ? kVecAccentHover : ImVec4(0.580F, 0.639F, 0.722F, 0.24F));
        if (ImGui::Button("All Tags")) {
            state.active_tag_filters.clear();
        }
        ImGui::PopStyleColor(3);

        const float max_x = ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x;
        const float chip_gap_x = 8.0F * scale;
        for (const auto& tg : chip_tags) {
            const float btn_est_w = ImGui::CalcTextSize(tg.c_str()).x + pad_x;
            const float last_x = ImGui::GetItemRectMax().x;
            if (last_x + chip_gap_x + btn_est_w <= max_x) {
                ImGui::SameLine(0.0F, chip_gap_x);
            }
            const bool active = contains_tag_ci(state.active_tag_filters, tg);
            ImGui::PushStyleColor(ImGuiCol_Button, active ? kVecAccent : kVecPanelBg);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, active ? kVecAccentHover : kVecCardHover);
            ImGui::PushStyleColor(
                ImGuiCol_Border,
                active ? kVecAccentHover : ImVec4(0.580F, 0.639F, 0.722F, 0.24F));
            if (ImGui::Button(tg.c_str())) {
                toggle_tag_filter(state.active_tag_filters, tg);
            }
            ImGui::PopStyleColor(3);
        }

        ImGui::PopStyleVar(4);
    }
    ImGui::EndChild();

    ImGui::Spacing();

    if (!state.buyer_feedback.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, state.buyer_feedback_error ? kVecRed : kVecGreen);
        ImGui::TextWrapped("%s", state.buyer_feedback.c_str());
        ImGui::PopStyleColor();
        ImGui::Spacing();
    }

    if (state.discovery_shelf == DiscoveryShelf::Series) {
        ImGui::BeginChild("##sf_series_scroll", ImVec2(0.0F, 0.0F), ImGuiChildFlags_None);
        render_series_cards_grid(controller, state, all_series, "##sf_series_grid");
        ImGui::EndChild();
        return;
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
                    icontains(pk.series_title, search_sv) ||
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
            case DiscoveryShelf::NewDrops:
                if (a.pack->created_at_us != b.pack->created_at_us) {
                    return a.pack->created_at_us > b.pack->created_at_us;
                }
                return a.pack->announced_at_unix > b.pack->announced_at_unix;
            case DiscoveryShelf::Series:
            case DiscoveryShelf::All:
                return a.pack->title < b.pack->title;
        }
        return false;
    });

    ImGui::BeginChild("##sf_grid_scroll", ImVec2(0.0F, 0.0F), ImGuiChildFlags_None);
    if (stores.empty()) {
        ImGui::TextColored(kVecMuted, "No stores are currently online. Open Publish Pack on another node to publish.");
    } else if (cards.empty()) {
        ImGui::TextColored(kVecMuted, "No packs match the active discovery shelf, tag filters, or search query.");
    } else {
        const float avail_w = ImGui::GetContentRegionAvail().x;
        const float spacing_x = 14.0F * scale;
        const int cols = std::clamp(static_cast<int>(avail_w / (230.0F * scale)), 1, 5);
        const float raw_w = (avail_w - spacing_x * static_cast<float>(cols - 1)) / static_cast<float>(cols);
        const float card_w = std::min(std::clamp(raw_w, 200.0F * scale, 280.0F * scale), std::max(150.0F * scale, avail_w - 4.0F * scale));
        const float grid_w = card_w * static_cast<float>(cols) + spacing_x * static_cast<float>(cols - 1);

        if (ImGui::BeginTable("##sf_card_grid", cols, ImGuiTableFlags_SizingFixedSame | ImGuiTableFlags_NoHostExtendX, ImVec2(grid_w, 0.0F))) {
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
                const bool is_stacked = (!pk.series_id.empty() || pk.file_count > 1U);
                const bool is_inspected = (state.inspector_open && state.inspector_pack_id == pk.pack_id);
                OwnedPackStatus own = controller.get_pack_ownership_status(pk.pack_id);
                if (pk.is_owned) {
                    own.is_owned = true;
                }
                if (pk.is_creator || st.seller_id == controller.config().user_id) {
                    own.is_owned = true;
                    own.is_creator = true;
                }
                if (pk.is_archived) {
                    own.is_archived = true;
                }

                ImGui::PushID(pk.pack_id.c_str());
                ImGui::PushStyleColor(ImGuiCol_ChildBg, is_inspected ? kVecCardHover : kVecCardBg);
                if (is_inspected) {
                    ImGui::PushStyleColor(ImGuiCol_Border, kVecAccent);
                }
                ImGui::BeginChild(
                    "##pack_card",
                    ImVec2(card_w - 2.0F * scale, 396.0F * scale),
                    ImGuiChildFlags_Borders,
                    ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

                const ImVec2 card_min = ImGui::GetWindowPos();
                const ImVec2 card_max(card_min.x + ImGui::GetWindowWidth(), card_min.y + ImGui::GetWindowHeight());
                ImGui::PushClipRect(card_min, card_max, true);

                const float inner_w = ImGui::GetContentRegionAvail().x;
                const float art_h = 128.0F * scale;
                const TextureInfo cover_tex = state.textures.get_or_load_b64_info("pack_" + pk.pack_id, pk.cover_art_b64);
                DrawCoverImageInfo(cover_tex, ImVec2(inner_w, art_h), is_movie, 10.0F * scale, is_stacked);
                if (ImGui::IsItemClicked()) {
                    select_pack_in_inspector(state, st.store_id, pk.pack_id);
                }

                {
                    ScopedFont sf(state.fonts.caption);
                    char meta_buf[160]{};
                    if (!pk.series_title.empty()) {
                        std::snprintf(
                            meta_buf,
                            sizeof(meta_buf),
                            "%s • %u %s • %s",
                            pk.media_type.c_str(),
                            pk.file_count,
                            pk.file_count == 1U ? "file" : "tracks",
                            pk.series_title.c_str());
                    } else {
                        std::snprintf(
                            meta_buf,
                            sizeof(meta_buf),
                            "%s • %u %s",
                            pk.media_type.c_str(),
                            pk.file_count,
                            pk.file_count == 1U ? "file" : "tracks");
                    }
                    TextEllipsis(meta_buf, inner_w, is_movie ? kVecPurple : kVecAccentHover);
                }

                {
                    ScopedFont hf(state.fonts.header);
                    if (SelectableEllipsis(pk.title.c_str(), is_inspected, inner_w, 24.0F * scale)) {
                        select_pack_in_inspector(state, st.store_id, pk.pack_id);
                    }
                }

                const std::string store_label = !st.store_name.empty() ? st.store_name : short_uuid(st.store_id);
                const std::string creator = pk.artist.empty() ? store_label : pk.artist;
                TextEllipsis(creator.c_str(), inner_w, kVecMuted);

                if (!pk.tags.empty()) {
                    ScopedFont sf(state.fonts.caption);
                    const std::size_t max_pills = std::min<std::size_t>(pk.tags.size(), 3U);
                    const float row_max_x = ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x;
                    for (std::size_t ti = 0; ti < max_pills; ++ti) {
                        const float est_w = ImGui::CalcTextSize(pk.tags[ti].c_str()).x + 14.0F;
                        if (ti > 0U) {
                            if (ImGui::GetItemRectMax().x + est_w + 6.0F > row_max_x) {
                                break;
                            }
                            ImGui::SameLine(0.0F, 4.0F);
                        }
                        ImGui::PushStyleColor(ImGuiCol_Button, kVecPanelBg);
                        if (ImGui::SmallButton(pk.tags[ti].c_str())) {
                            toggle_tag_filter(state.active_tag_filters, pk.tags[ti]);
                        }
                        ImGui::PopStyleColor();
                    }
                }

                draw_reputation_pill(st.reputation_tag, state.fonts.caption);
                ImGui::SameLine(0.0F, 8.0F);
                draw_star_rating_badge(st.avg_rating, st.rating_count, state.fonts.caption);
                if (own.is_owned) {
                    draw_ownership_badge(own.is_creator, own.is_archived, state.fonts.caption);
                }

                const bool show_music_prev_bar = !own.is_owned && !is_movie && !pk.trailer_pack_id.empty();
                const float card_btn_h = resolve_btn_height(30.0F * scale);
                const float bottom_block_h = card_btn_h + (show_music_prev_bar ? 18.0F * scale : 4.0F * scale);
                const float rem_h = ImGui::GetContentRegionAvail().y - bottom_block_h;
                if (rem_h > 0.0F) {
                    ImGui::Dummy(ImVec2(0.0F, rem_h));
                }

                if (show_music_prev_bar) {
                    render_music_preview_progress_bar(controller, state, pk, -FLT_MIN, 12.0F * scale);
                }

                if (own.is_owned) {
                    if (own.is_archived) {
                        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.76F, 0.50F, 0.08F, 1.0F));
                        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.88F, 0.60F, 0.12F, 1.0F));
                        if (ImGui::Button("Restore", ImVec2(-FLT_MIN, card_btn_h))) {
                            std::string err;
                            state.buyer_feedback_error = !controller.restore_library_pack(pk.pack_id, err);
                            state.buyer_feedback = state.buyer_feedback_error ? err : "Restored to active Library.";
                        }
                        ImGui::PopStyleColor(2);
                    } else if (own.local_copy_present) {
                        const float lib_btn_w = 122.0F * scale;
                        const float play_w = std::max(72.0F * scale, ImGui::GetContentRegionAvail().x - lib_btn_w - 6.0F * scale);
                        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.13F, 0.60F, 0.34F, 1.0F));
                        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.16F, 0.72F, 0.42F, 1.0F));
                        if (ImGui::Button("Play", ImVec2(play_w, card_btn_h))) {
                            std::string err;
                            if (!play_album_or_list_from(controller, state, own.local_tracks, 0U, err)) {
                                state.buyer_feedback_error = true;
                                state.buyer_feedback = err;
                            }
                        }
                        ImGui::PopStyleColor(2);
                        ImGui::SameLine(0.0F, 6.0F * scale);
                        if (ImGui::Button("Open in Library", ImVec2(-FLT_MIN, card_btn_h))) {
                            state.library_view_trash = false;
                            state.selected_library_pack_id = pk.pack_id;
                            state.active_tab = ActiveTab::MyLibrary;
                        }
                    } else {
                        const float lib_btn_w = 112.0F * scale;
                        const float dl_w = std::max(80.0F * scale, ImGui::GetContentRegionAvail().x - lib_btn_w - 6.0F * scale);
                        ImGui::BeginDisabled(pull.active || !own.seeder_online);
                        ImGui::PushStyleColor(ImGuiCol_Button, kVecAccent);
                        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kVecAccentHover);
                        if (ImGui::Button("Re-download", ImVec2(dl_w, card_btn_h))) {
                            std::string err;
                            state.buyer_feedback_error = !controller.start_redownload_and_pull(pk.pack_id, err);
                            state.buyer_feedback = state.buyer_feedback_error ? err : std::string{};
                        }
                        ImGui::PopStyleColor(2);
                        ImGui::EndDisabled();
                        set_redownload_tooltip(own);
                        ImGui::SameLine(0.0F, 6.0F * scale);
                        if (ImGui::Button("Open Library", ImVec2(-FLT_MIN, card_btn_h))) {
                            state.library_view_trash = false;
                            state.selected_library_pack_id = pk.pack_id;
                            state.active_tab = ActiveTab::MyLibrary;
                        }
                    }
                } else {
                    if (!pk.trailer_pack_id.empty()) {
                        if (is_movie) {
                            ImGui::BeginDisabled(pull.active);
                            if (ImGui::Button("Trailer (60s)", ImVec2(98.0F * scale, card_btn_h))) {
                                start_video_trailer_preview_for_pack(controller, state, st, pk);
                            }
                            ImGui::EndDisabled();
                        } else {
                            const bool is_playing_prev = (state.active_music_preview_pack_id == pk.pack_id);
                            const bool is_loading_prev =
                                pull.active && state.pending_preview_parent_pack_id == pk.pack_id;
                            ImGui::BeginDisabled(is_loading_prev || (pull.active && !is_playing_prev));
                            const char* prev_lbl = is_loading_prev
                                ? "Loading..."
                                : (is_playing_prev ? "Stop" : "Preview");
                            if (ImGui::Button(prev_lbl, ImVec2(92.0F * scale, card_btn_h))) {
                                toggle_music_preview_for_pack(controller, state, st, pk);
                            }
                            ImGui::EndDisabled();
                        }
                        ImGui::SameLine(0.0F, 6.0F * scale);
                    }

                    ImGui::BeginDisabled(pull.active);
                    const std::string buy_txt = "Buy " + format_usd_cents(pk.price_cents);
                    ImGui::PushStyleColor(ImGuiCol_Button, kVecAccent);
                    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kVecAccentHover);
                    if (ImGui::Button(buy_txt.c_str(), ImVec2(-FLT_MIN, card_btn_h))) {
                        stop_active_music_preview(controller, state);
                        std::string err;
                        state.buyer_feedback_error = !controller.start_buy_and_pull(
                            st.seller_id, pk.pack_id, pk.price_cents, err, pk.title);
                        state.buyer_feedback = state.buyer_feedback_error ? err : std::string{};
                    }
                    ImGui::PopStyleColor(2);
                    ImGui::EndDisabled();
                }

                ImGui::PopClipRect();
                ImGui::EndChild();
                if (is_inspected) {
                    ImGui::PopStyleColor();
                }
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
    bool is_fullscreen,
    float hud_h = 84.0F,
    float dpi_scale = 1.0F) {
    if (dl == nullptr || text.empty()) {
        return;
    }
    const float scale = (dpi_scale > 0.5F) ? dpi_scale : 1.0F;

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

    const float bottom_clearance = (hud_alpha > 0.05F)
        ? (hud_h * hud_alpha + 18.0F * scale)
        : (26.0F * scale);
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
    const bool is_loading_vid = controller.video_player().is_loading();
    if (!v_st.loaded && !is_loading_vid) {
        return;
    }

    if (v_st.loaded && controller.video_player().fetch_latest_frame_rgba(
            state.video_frame_serial,
            state.video_rgba_scratch,
            state.video_tex_w,
            state.video_tex_h,
            state.video_tex_pitch)) {
        std::string dx_err;
        (void)state.textures.update_video_frame(
            state.video_rgba_scratch,
            state.video_tex_w,
            state.video_tex_h,
            state.video_tex_pitch,
            &dx_err);
        if (!dx_err.empty()) {
            state.video_error_banner = dx_err;
            controller.push_toast("error", "Video Preview Error", dx_err, 8.0F);
        }
    }

    const float scale = (state.dpi_scale > 0.5F) ? state.dpi_scale : 1.0F;
    const ImGuiStyle& style = ImGui::GetStyle();
    const float seek_bar_h = ImGui::GetFrameHeight();
    const float ctrl_h = ImGui::GetFrameHeight();
    const float hud_pad_x = 12.0F * scale;
    const float hud_pad_y = 8.0F * scale;
    const float hud_inner_h = seek_bar_h + style.ItemSpacing.y + ctrl_h + 4.0F * scale;
    const float hud_h = hud_inner_h + hud_pad_y * 2.0F;
    const bool auto_hide_enabled = is_fullscreen || state.video_theater_mode;

    const float w = std::max(120.0F * scale, canvas_size.x);
    const float h = std::max(hud_h + 80.0F * scale, canvas_size.y);
    const float video_area_h = auto_hide_enabled ? h : std::max(80.0F * scale, h - hud_h);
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
        if (draw_h > video_area_h) {
            draw_h = video_area_h;
            draw_w = draw_h * aspect;
        }
        const ImVec2 img_min(origin.x + (w - draw_w) * 0.5F, origin.y + (video_area_h - draw_h) * 0.5F);
        const ImVec2 img_max(img_min.x + draw_w, img_min.y + draw_h);
        dl->AddImage(vid_tex, img_min, img_max);
    } else if (is_loading_vid) {
        const char* loading_msg = "Loading video preview...";
        const ImVec2 lsz = ImGui::CalcTextSize(loading_msg);
        dl->AddText(
            ImVec2(origin.x + (w - lsz.x) * 0.5F, origin.y + (video_area_h - lsz.y) * 0.5F),
            kColMuted,
            loading_msg);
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
    const float hit_h = std::max(24.0F * scale, h - hud_h);
    ImGui::SetCursorScreenPos(origin);
    ImGui::InvisibleButton("##vid_canvas_hit", ImVec2(w, hit_h));
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        set_video_fullscreen(hwnd, state, !state.video_fullscreen);
        state.video_hud_last_activity = now;
    }

    // Auto-hide HUD after 2.5s of inactivity in Fullscreen or Theater Mode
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
                is_fullscreen,
                hud_h,
                scale);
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
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0F, 0.0F));
        ImGui::SetCursorScreenPos(ImVec2(origin.x + hud_pad_x, hud_top + hud_pad_y));
        ImGui::BeginChild(
            "##vid_hud_bar",
            ImVec2(std::max(100.0F * scale, w - hud_pad_x * 2.0F), hud_inner_h),
            ImGuiChildFlags_None,
            ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBackground);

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
        const float btn_gap = 6.0F * scale;
        if (icon_transport_button(
                "vhud_pp",
                v_st.playing ? icons::draw_pause_bars : icons::draw_play_triangle,
                kColWhite,
                std::max(34.0F * scale, ctrl_h),
                ctrl_h,
                true)) {
            if (v_st.playing) {
                controller.video_player().pause();
            } else {
                (void)controller.video_player().play();
            }
            state.video_hud_last_activity = now;
        }
        ImGui::SameLine(0.0F, btn_gap);
        if (icon_transport_button(
                "vhud_mute",
                v_st.muted ? icons::draw_volume_muted_icon : icons::draw_volume_icon,
                v_st.muted ? kColRed : kColWhite,
                std::max(30.0F * scale, ctrl_h),
                ctrl_h)) {
            const bool next_mute = !v_st.muted;
            controller.video_player().set_muted(next_mute);
            controller.audio_player().set_muted(next_mute);
            state.video_hud_last_activity = now;
        }
        ImGui::SameLine(0.0F, 4.0F * scale);
        float vol_pct = v_st.volume * 100.0F;
        ImGui::SetNextItemWidth(76.0F * scale);
        if (ImGui::SliderFloat("##vhud_vol", &vol_pct, 0.0F, 100.0F, "%.0f%%")) {
            const float norm_vol = std::clamp(vol_pct / 100.0F, 0.0F, 1.0F);
            controller.video_player().set_volume(norm_vol);
            controller.audio_player().set_volume(norm_vol);
            state.video_hud_last_activity = now;
        }
        ImGui::SameLine(0.0F, 10.0F * scale);
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(
            kVecText,
            "%s / %s",
            format_mm_ss(static_cast<float>(v_st.position_seconds)).c_str(),
            format_mm_ss(static_cast<float>(v_st.duration_seconds)).c_str());

        // Right-aligned controls: Speed, CC, Theater, Fullscreen, Close
        char speed_lbl[24]{};
        std::snprintf(speed_lbl, sizeof(speed_lbl), "%.2gx", static_cast<double>(v_st.playback_speed));
        const float pad_x = style.FramePadding.x * 2.0F;
        const float speed_w = std::max(52.0F * scale, ImGui::CalcTextSize(speed_lbl).x + pad_x);
        const float cc_w = std::max(40.0F * scale, ImGui::CalcTextSize("CC").x + pad_x);
        const char* theater_lbl = state.video_theater_mode ? "Exit Theater" : "Theater";
        const float theater_w = is_fullscreen
            ? 0.0F
            : std::max(88.0F * scale, ImGui::CalcTextSize(theater_lbl).x + pad_x);
        const float fs_w = std::max(32.0F * scale, ctrl_h);
        const float close_w = is_fullscreen
            ? 0.0F
            : std::max(56.0F * scale, ImGui::CalcTextSize("Close").x + pad_x);
        const float right_group_w = speed_w + btn_gap + cc_w +
            (is_fullscreen ? 0.0F : (btn_gap + theater_w)) +
            btn_gap + fs_w +
            (is_fullscreen ? 0.0F : (btn_gap + close_w));

        ImGui::SameLine(0.0F, 8.0F * scale);
        const float cur_x = ImGui::GetCursorPosX();
        const float target_x = std::max(cur_x, ImGui::GetWindowContentRegionMax().x - right_group_w);
        ImGui::SetCursorPosX(target_x);

        if (ImGui::Button(speed_lbl, ImVec2(speed_w, ctrl_h))) {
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

        ImGui::SameLine(0.0F, btn_gap);
        const bool cc_active = state.subtitles_enabled && !state.active_subtitles.empty();
        ImGui::PushStyleColor(
            ImGuiCol_Button,
            cc_active ? ImVec4(0.23F, 0.51F, 0.96F, 1.0F) : ImVec4(0.14F, 0.16F, 0.21F, 1.0F));
        if (ImGui::Button("CC", ImVec2(cc_w, ctrl_h))) {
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
            if (ImGui::Button("Load .srt / .vtt...", ImVec2(170.0F * scale, 0.0F))) {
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
                if (ImGui::Button("Clear", ImVec2(64.0F * scale, 0.0F))) {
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
            ImGui::SameLine(0.0F, btn_gap);
            ImGui::PushStyleColor(
                ImGuiCol_Button,
                state.video_theater_mode ? ImVec4(0.23F, 0.51F, 0.96F, 1.0F) : ImVec4(0.14F, 0.16F, 0.21F, 1.0F));
            if (ImGui::Button(theater_lbl, ImVec2(theater_w, ctrl_h))) {
                state.video_theater_mode = !state.video_theater_mode;
                state.video_hud_last_activity = now;
            }
            ImGui::PopStyleColor();
        }

        ImGui::SameLine(0.0F, btn_gap);
        if (icon_transport_button(
                "vhud_fs",
                is_fullscreen ? icons::draw_fullscreen_exit_icon : icons::draw_fullscreen_enter_icon,
                kColWhite,
                fs_w,
                ctrl_h)) {
            set_video_fullscreen(hwnd, state, !state.video_fullscreen);
            state.video_hud_last_activity = now;
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%s (F)", is_fullscreen ? "Exit Fullscreen" : "Fullscreen");
        }

        if (!is_fullscreen) {
            ImGui::SameLine(0.0F, btn_gap);
            if (ImGui::Button("Close", ImVec2(close_w, ctrl_h))) {
                set_video_fullscreen(hwnd, state, false);
                state.video_theater_mode = false;
                controller.video_player().unload();
                state.textures.clear_video_texture();
                state.video_frame_serial = 0;
                state.video_pane_open = false;
            }
        }

        ImGui::EndChild();
        ImGui::PopStyleVar(2);
    }

    ImGui::SetCursorScreenPos(ImVec2(origin.x, max_pt.y));
    ImGui::Dummy(ImVec2(w, 0.0F));
}

void render_eq_drawer(DesktopController& controller, UiState& state) {
    if (!state.show_eq_drawer) {
        return;
    }

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float scale = (state.dpi_scale > 0.5F) ? state.dpi_scale : 1.0F;
    const float kW = 410.0F * scale;
    const float kH = 330.0F * scale;
    ImGui::SetNextWindowPos(
        ImVec2(vp->WorkPos.x + vp->WorkSize.x - 16.0F * scale, vp->WorkPos.y + vp->WorkSize.y - 96.0F * scale),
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
    const float scale = (state.dpi_scale > 0.5F) ? state.dpi_scale : 1.0F;
    const float kW = 390.0F * scale;
    const float kH = 360.0F * scale;
    ImGui::SetNextWindowPos(
        ImVec2(vp->WorkPos.x + vp->WorkSize.x - 16.0F * scale, vp->WorkPos.y + vp->WorkSize.y - 96.0F * scale),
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
    const float lib_scale = (state.dpi_scale > 0.5F) ? state.dpi_scale : 1.0F;
    const DesktopConfig cfg = controller.config();
    const auto tracks = controller.library_tracks();
    const auto archived_items = controller.archived_library_packs();
    const auto buyer_inv = controller.buyer_invoices();
    const VideoPlaybackStatus v_st = controller.video_player().status();
    const PlaybackStatus a_st = controller.audio_player().status();

    // Header Bar
    ImGui::BeginChild("##lib_toolbar", ImVec2(0.0F, 0.0F), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
    if (ImGui::BeginTable("##lib_hdr_tbl", 4, ImGuiTableFlags_SizingStretchProp)) {
        const float pad_x = ImGui::GetStyle().FramePadding.x * 2.0F;
        const float open_dl_w = std::max(156.0F * lib_scale, ImGui::CalcTextSize("Open Downloads").x + pad_x + 8.0F * lib_scale);
        const float scan_w = std::max(86.0F * lib_scale, ImGui::CalcTextSize("Scan").x + pad_x + 8.0F * lib_scale);
        ImGui::TableSetupColumn("title", ImGuiTableColumnFlags_WidthFixed, 170.0F * lib_scale);
        ImGui::TableSetupColumn("search", ImGuiTableColumnFlags_WidthStretch, 1.0F);
        ImGui::TableSetupColumn("open", ImGuiTableColumnFlags_WidthFixed, open_dl_w);
        ImGui::TableSetupColumn("scan", ImGuiTableColumnFlags_WidthFixed, scan_w);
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
        if (ImGui::Button("Open Downloads", ImVec2(-FLT_MIN, 0.0F))) {
            std::string open_err;
            if (!open_folder_in_explorer(hwnd, cfg.download_dir, open_err)) {
                state.library_feedback_error = true;
                state.library_feedback = open_err;
            }
        }

        ImGui::TableSetColumnIndex(3);
        if (ImGui::Button("Scan", ImVec2(-FLT_MIN, 0.0F))) {
            controller.rescan_library();
            std::string own_err;
            (void)controller.refresh_owned_packs_now(own_err);
            state.library_feedback.clear();
        }
        ImGui::EndTable();
    }
    ImGui::Spacing();
    {
        const float pad_x = ImGui::GetStyle().FramePadding.x * 2.0F;
        const bool active_selected = !state.library_view_trash;
        const float active_w = std::max(104.0F * lib_scale, ImGui::CalcTextSize("Active").x + pad_x);
        ImGui::PushStyleColor(ImGuiCol_Button, active_selected ? kVecAccent : kVecCardBg);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, active_selected ? kVecAccentHover : kVecCardHover);
        if (ImGui::Button("Active", ImVec2(active_w, 0.0F))) {
            state.library_view_trash = false;
        }
        ImGui::PopStyleColor(2);
        ImGui::SameLine(0.0F, 8.0F * lib_scale);
        char trash_lbl[48]{};
        std::snprintf(trash_lbl, sizeof(trash_lbl), "Deleted / Trash (%zu)", archived_items.size());
        const float trash_w = std::max(178.0F * lib_scale, ImGui::CalcTextSize(trash_lbl).x + pad_x);
        ImGui::PushStyleColor(ImGuiCol_Button, !active_selected ? kVecAccent : kVecCardBg);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, !active_selected ? kVecAccentHover : kVecCardHover);
        if (ImGui::Button(trash_lbl, ImVec2(trash_w, 0.0F))) {
            state.library_view_trash = true;
            std::string own_err;
            (void)controller.refresh_owned_packs_now(own_err);
        }
        ImGui::PopStyleColor(2);
    }
    if (!state.library_feedback.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, state.library_feedback_error ? kVecRed : kVecGreen);
        ImGui::TextWrapped("%s", state.library_feedback.c_str());
        ImGui::PopStyleColor();
    }
    ImGui::EndChild();

    ImGui::Spacing();

    if (state.library_view_trash) {
        const std::string_view lib_search(state.library_search_buf.data());
        ImGui::BeginChild("##lib_trash_panel", ImVec2(0.0F, 0.0F), ImGuiChildFlags_Borders);
        {
            ScopedFont hf(state.fonts.header);
            ImGui::Text("Deleted / Trash (%zu)", archived_items.size());
        }
        ImGui::TextColored(kVecMuted, "Soft-deleted packs remain in your cloud account and can be restored anytime.");
        ImGui::Separator();
        ImGui::Spacing();

        std::size_t shown = 0;
        for (const auto& op : archived_items) {
            const std::string title_lbl = op.pack_title.empty() ? short_uuid(op.pack_id) : op.pack_title;
            if (!lib_search.empty() &&
                !icontains(title_lbl, lib_search) &&
                !icontains(op.artist, lib_search) &&
                !icontains(op.pack_id, lib_search)) {
                continue;
            }
            ++shown;
            ImGui::PushID(("trash_" + op.pack_id).c_str());
            ImGui::PushStyleColor(ImGuiCol_ChildBg, kVecCardBg);
            ImGui::BeginChild("##trash_row", ImVec2(0.0F, 74.0F * lib_scale), ImGuiChildFlags_Borders);
            const TextureInfo cover_tex = state.textures.get_or_load_b64_info(
                "pack_" + op.pack_id, lookup_pack_cover_b64(controller, op.pack_id));
            DrawCoverImageInfo(cover_tex, ImVec2(50.0F * lib_scale, 50.0F * lib_scale), op.media_type == "MOVIE", 6.0F * lib_scale);
            ImGui::SameLine(0.0F, 12.0F);
            ImGui::BeginGroup();
            {
                ScopedFont hf(state.fonts.header);
                ImGui::TextUnformatted(title_lbl.c_str());
            }
            draw_ownership_badge(op.is_creator || op.source == "creator", true, state.fonts.caption);
            ImGui::SameLine(0.0F, 10.0F);
            {
                ScopedFont sf(state.fonts.caption);
                ImGui::TextColored(
                    kVecMuted,
                    "%s%s%s",
                    op.artist.empty() ? "" : op.artist.c_str(),
                    op.artist.empty() || op.archived_at_utc.empty() ? "" : "  •  ",
                    op.archived_at_utc.empty() ? "" : ("Archived " + op.archived_at_utc).c_str());
            }
            ImGui::EndGroup();
            ImGui::SameLine(std::max(240.0F * lib_scale, ImGui::GetWindowContentRegionMax().x - 118.0F * lib_scale));
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.13F, 0.60F, 0.34F, 1.0F));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.16F, 0.72F, 0.42F, 1.0F));
            if (ImGui::Button("Restore", ImVec2(106.0F * lib_scale, resolve_btn_height(34.0F * lib_scale)))) {
                std::string err;
                state.library_feedback_error = !controller.restore_library_pack(op.pack_id, err);
                state.library_feedback = state.library_feedback_error
                    ? err
                    : ("Restored '" + title_lbl + "' to Active Library.");
            }
            ImGui::PopStyleColor(2);
            ImGui::EndChild();
            ImGui::PopStyleColor();
            ImGui::PopID();
            ImGui::Spacing();
        }
        if (shown == 0) {
            ImGui::TextColored(kVecMuted, "Trash is empty.");
        }
        ImGui::EndChild();
        return;
    }

    // Optional Video Player Pane
    if (state.video_pane_open && v_st.loaded && !state.video_theater_mode && !state.video_fullscreen) {
        const ImGuiStyle& style = ImGui::GetStyle();
        const float avail_outer_y = ImGui::GetContentRegionAvail().y;
        const float header_h = ImGui::GetTextLineHeight();
        const float seek_bar_h = ImGui::GetFrameHeight();
        const float hud_h = compute_video_hud_height(lib_scale);
        const float video_h = std::clamp(avail_outer_y * 0.36F, 180.0F * lib_scale, 260.0F * lib_scale);
        const float canvas_h = video_h + hud_h;
        const float total_h =
            header_h +
            video_h +
            seek_bar_h +
            ImGui::GetFrameHeight() +
            (style.ItemSpacing.y * 4.0F) +
            (style.WindowPadding.y * 2.0F) +
            (8.0F * lib_scale);
        const float pane_h = std::max(
            total_h,
            header_h + canvas_h + style.ItemSpacing.y + (style.WindowPadding.y * 2.0F) + (8.0F * lib_scale));
        ImGui::BeginChild(
            "##video_pane",
            ImVec2(0.0F, pane_h),
            ImGuiChildFlags_Borders,
            ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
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
            ImVec2(avail.x, std::max(canvas_h, avail.y - 4.0F * lib_scale)),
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
                ImGui::SameLine(0.0F, 8.0F);
                if (ImGui::SmallButton("Delete")) {
                    open_library_delete_modal(
                        controller,
                        state,
                        op.pack_id,
                        title_lbl,
                        own.is_creator || op.is_creator || op.source == "creator");
                }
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
            ImGui::BeginChild("##album_row", ImVec2(0.0F, 76.0F * lib_scale), ImGuiChildFlags_Borders);
            const TextureInfo cover_tex = state.textures.get_or_load_b64_info(
                "pack_" + pid, lookup_pack_cover_b64(controller, pid));
            DrawCoverImageInfo(cover_tex, ImVec2(48.0F * lib_scale, 48.0F * lib_scale), grp.has_video, 5.0F * lib_scale);
            ImGui::SameLine(0.0F, 10.0F * lib_scale);
            ImGui::BeginGroup();
            const float row_text_w = std::max(80.0F * lib_scale, ImGui::GetContentRegionAvail().x - 66.0F * lib_scale);
            if (SelectableEllipsis(grp.title.c_str(), selected, row_text_w, 22.0F * lib_scale)) {
                state.selected_library_pack_id = pid;
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Delete")) {
                const OwnedPackStatus p_own = controller.get_pack_ownership_status(pid);
                open_library_delete_modal(controller, state, pid, grp.title, p_own.is_creator);
            }
            {
                ScopedFont sf(state.fonts.caption);
                char sub_buf[160]{};
                std::snprintf(
                    sub_buf,
                    sizeof(sub_buf),
                    "%zu %s%s%s",
                    grp.tracks.size(),
                    grp.tracks.size() == 1U ? "file" : "tracks",
                    grp.artist.empty() ? "" : " • ",
                    grp.artist.c_str());
                TextEllipsis(sub_buf, std::max(80.0F, ImGui::GetContentRegionAvail().x), kVecMuted);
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
            {
                const OwnedPackStatus sel_own = controller.get_pack_ownership_status(state.selected_library_pack_id);
                const std::string sel_title = (git != groups.end()) ? git->second.title : short_uuid(state.selected_library_pack_id);
                ImGui::SameLine(0.0F, 10.0F);
                draw_ownership_badge(sel_own.is_creator, sel_own.is_archived, state.fonts.caption);
                ImGui::SameLine(0.0F, 10.0F);
                if (ImGui::SmallButton("Delete")) {
                    open_library_delete_modal(
                        controller, state, state.selected_library_pack_id, sel_title, sel_own.is_creator);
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

    const float seller_scale = (state.dpi_scale > 0.5F) ? state.dpi_scale : 1.0F;
    // Storefront Toggle Banner
    ImGui::BeginChild("##seller_banner", ImVec2(0.0F, 0.0F), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
    if (ImGui::BeginTable("##seller_banner_tbl", 3, ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("info", ImGuiTableColumnFlags_WidthStretch, 1.0F);
        ImGui::TableSetupColumn("icon_btn", ImGuiTableColumnFlags_WidthFixed, 130.0F * seller_scale);
        ImGui::TableSetupColumn("action", ImGuiTableColumnFlags_WidthFixed, 180.0F * seller_scale);
        ImGui::TableNextRow();

        ImGui::TableSetColumnIndex(0);
        {
            const TextureInfo store_tex = state.textures.get_or_load_b64_info("self_store_icon", store_icon_b64);
            if (store_tex.id != 0) {
                ImDrawList* dl = ImGui::GetWindowDrawList();
                if (store_tex.sampler != nullptr) {
                    Dx11TextureManager::push_anisotropic_sampler(dl, store_tex.sampler);
                }
                ImGui::Image(store_tex.id, ImVec2(42.0F * seller_scale, 42.0F * seller_scale));
                if (store_tex.sampler != nullptr) {
                    Dx11TextureManager::pop_anisotropic_sampler(dl);
                }
            } else {
                ImDrawList* dl = ImGui::GetWindowDrawList();
                const ImVec2 p = ImGui::GetCursorScreenPos();
                icons::draw_status_dot(
                    dl,
                    ImVec2(p.x + 14.0F * seller_scale, p.y + 21.0F * seller_scale),
                    7.5F * seller_scale,
                    is_open ? kColGreen : kColRed);
                ImGui::Dummy(ImVec2(28.0F * seller_scale, 42.0F * seller_scale));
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
        const float banner_btn_h = resolve_btn_height(40.0F * seller_scale);
        if (ImGui::Button("Store Icon...", ImVec2(-FLT_MIN, banner_btn_h))) {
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
            if (ImGui::Button("CLOSE STORE", ImVec2(-FLT_MIN, banner_btn_h))) {
                std::string err;
                state.seller_feedback_error = !controller.seller_set_store_open(false, err);
                state.seller_feedback = state.seller_feedback_error ? err : "Store closed.";
            }
            ImGui::PopStyleColor(2);
        } else {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.14F, 0.62F, 0.34F, 1.0F));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.18F, 0.75F, 0.42F, 1.0F));
            if (ImGui::Button("OPEN STORE", ImVec2(-FLT_MIN, banner_btn_h))) {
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

        const float browse_btn_w = 96.0F * seller_scale;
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
            const TextureInfo preview_tex = state.textures.get_or_load_file_info(
                std::filesystem::path(state.cover_art_path_buf.data()));
            if (preview_tex.id != 0) {
                DrawCoverImageInfo(preview_tex, ImVec2(48.0F * seller_scale, 48.0F * seller_scale), false, 6.0F * seller_scale);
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

        // Optional Series & Episode Link
        {
            const DesktopConfig cfg = controller.config();
            const auto all_series = controller.series_list();
            std::vector<SeriesEntry> my_series;
            for (const auto& s : all_series) {
                if (s.creator_id == cfg.user_id) {
                    my_series.push_back(s);
                }
            }
            std::string selected_series_label = "None (Standalone Release)";
            for (const auto& s : my_series) {
                if (s.id == state.creator_selected_series_id) {
                    selected_series_label = s.title;
                    break;
                }
            }
            ImGui::TextUnformatted("Series (Optional — notifies followers on drop)");
            const float ep_label_w = ImGui::CalcTextSize("Episode").x + 8.0F * seller_scale;
            const float ep_input_w = 112.0F * seller_scale;
            const float ep_group_w = ep_label_w + ep_input_w;
            const float gap_w = 12.0F * seller_scale;
            const float min_combo_w = 190.0F * seller_scale;
            const float avail_row_w = ImGui::GetContentRegionAvail().x;
            const bool ep_inline = (avail_row_w >= min_combo_w + gap_w + ep_group_w);

            ImGui::SetNextItemWidth(ep_inline ? (avail_row_w - gap_w - ep_group_w) : -FLT_MIN);
            if (ImGui::BeginCombo("##creator_series_combo", selected_series_label.c_str())) {
                if (ImGui::Selectable("None (Standalone Release)", state.creator_selected_series_id.empty())) {
                    state.creator_selected_series_id.clear();
                }
                for (const auto& s : my_series) {
                    const bool is_sel = (s.id == state.creator_selected_series_id);
                    if (ImGui::Selectable(s.title.c_str(), is_sel)) {
                        state.creator_selected_series_id = s.id;
                        if (state.creator_episode_number <= 0) {
                            state.creator_episode_number = s.episode_count + 1;
                        }
                    }
                    if (is_sel) {
                        ImGui::SetItemDefaultFocus();
                    }
                }
                ImGui::EndCombo();
            }
            if (ep_inline) {
                ImGui::SameLine(0.0F, gap_w);
            }
            ImGui::BeginDisabled(state.creator_selected_series_id.empty());
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted("Episode");
            ImGui::SameLine(0.0F, 8.0F * seller_scale);
            ImGui::SetNextItemWidth(ep_input_w);
            ImGui::InputInt("##creator_episode_num", &state.creator_episode_number);
            if (state.creator_episode_number < 1) {
                state.creator_episode_number = 1;
            }
            ImGui::EndDisabled();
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
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8.0F * seller_scale, 8.0F * seller_scale));
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(10.0F * seller_scale, 5.0F * seller_scale));
            ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 12.0F * seller_scale);
            ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0F);

            const float pad_x = ImGui::GetStyle().FramePadding.x * 2.0F;
            const float max_x = ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x;
            const float chip_gap_x = 8.0F * seller_scale;
            for (int pi = 0; pi < 6; ++pi) {
                const float btn_w = ImGui::CalcTextSize(presets[pi]).x + pad_x;
                if (pi > 0) {
                    const float last_x = ImGui::GetItemRectMax().x;
                    if (last_x + chip_gap_x + btn_w <= max_x) {
                        ImGui::SameLine(0.0F, chip_gap_x);
                    }
                }
                const bool selected = contains_tag_ci(state.creator_tags, presets[pi]);
                ImGui::PushStyleColor(
                    ImGuiCol_Button,
                    selected ? ImVec4(0.56F, 0.30F, 0.85F, 1.0F) : ImVec4(0.14F, 0.16F, 0.21F, 1.0F));
                ImGui::PushStyleColor(
                    ImGuiCol_ButtonHovered,
                    selected ? ImVec4(0.65F, 0.38F, 0.94F, 1.0F) : kVecCardHover);
                ImGui::PushStyleColor(
                    ImGuiCol_Border,
                    selected ? ImVec4(0.75F, 0.52F, 0.98F, 0.90F) : ImVec4(0.580F, 0.639F, 0.722F, 0.24F));
                if (ImGui::Button(presets[pi])) {
                    if (selected) {
                        toggle_tag_filter(state.creator_tags, presets[pi]);
                    } else if (state.creator_tags.size() < 5U) {
                        state.creator_tags.emplace_back(presets[pi]);
                    }
                }
                ImGui::PopStyleColor(3);
            }
            ImGui::PopStyleVar(4);
        }

        ImGui::Spacing();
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
            ImGui::Spacing();
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8.0F * seller_scale, 8.0F * seller_scale));
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(10.0F * seller_scale, 5.0F * seller_scale));
            ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 12.0F * seller_scale);
            ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0F);

            const float pad_x = ImGui::GetStyle().FramePadding.x * 2.0F;
            const float max_x = ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x;
            const float chip_gap_x = 8.0F * seller_scale;
            for (std::size_t ti = 0; ti < state.creator_tags.size(); ++ti) {
                const std::string chip = state.creator_tags[ti] + " x";
                const float chip_w = ImGui::CalcTextSize(chip.c_str()).x + pad_x;
                if (ti > 0U) {
                    const float last_x = ImGui::GetItemRectMax().x;
                    if (last_x + chip_gap_x + chip_w <= max_x) {
                        ImGui::SameLine(0.0F, chip_gap_x);
                    }
                }
                ImGui::PushID(static_cast<int>(ti));
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18F, 0.38F, 0.68F, 1.0F));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.24F, 0.46F, 0.78F, 1.0F));
                ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.38F, 0.62F, 0.96F, 0.75F));
                if (ImGui::Button(chip.c_str())) {
                    state.creator_tags.erase(state.creator_tags.begin() + static_cast<std::ptrdiff_t>(ti));
                    ImGui::PopStyleColor(3);
                    ImGui::PopID();
                    break;
                }
                ImGui::PopStyleColor(3);
                ImGui::PopID();
            }
            ImGui::PopStyleVar(4);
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
                state.last_published_pack_id = mount.pack_id;
                state.last_published_pack_title = state.title_buf.data();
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
        ImGui::PushStyleColor(ImGuiCol_Button, kVecAccent);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kVecAccentHover);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, kVecAccentActive);
        ImGui::PushStyleColor(ImGuiCol_Text, kVecText);
        if (ImGui::Button(
                mount.active ? "Processing..." : "Mount Pack",
                ImVec2(std::min(200.0F * seller_scale, ImGui::GetContentRegionAvail().x), resolve_btn_height(36.0F * seller_scale)))) {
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
                    .series_id = state.creator_selected_series_id,
                    .episode_number = state.creator_selected_series_id.empty() ? 0 : state.creator_episode_number,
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
        ImGui::PopStyleColor(4);
        ImGui::EndDisabled();

        if (mount.active) {
            ImGui::SameLine(0.0F, 10.0F);
            ImGui::BeginDisabled(mount.cancelling);
            if (ImGui::Button("Cancel", ImVec2(90.0F * seller_scale, resolve_btn_height(36.0F * seller_scale)))) {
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
        if (!state.last_published_pack_id.empty()) {
            ImGui::Spacing();
            const std::string share_url = build_pack_share_url(state.last_published_pack_id);
            ImGui::PushStyleColor(ImGuiCol_ChildBg, kVecCardBg);
            ImGui::BeginChild("##post_publish_share", ImVec2(0.0F, 0.0F), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
            {
                ScopedFont sf(state.fonts.caption);
                ImGui::TextColored(kVecAccentHover, "SHAREABLE STOREFRONT URL");
            }
            const float share_btn_w = std::max(
                136.0F * seller_scale,
                ImGui::CalcTextSize("Copy Share URL").x + ImGui::GetStyle().FramePadding.x * 2.0F);
            TextEllipsis(share_url.c_str(), std::max(100.0F * seller_scale, ImGui::GetContentRegionAvail().x - share_btn_w - 10.0F * seller_scale), kVecText);
            ImGui::SameLine();
            const bool copied_this =
                (state.copy_share_url_timer > 0.0F && state.last_copied_share_id == state.last_published_pack_id);
            if (ImGui::Button(copied_this ? "Copied!" : "Copy Share URL", ImVec2(share_btn_w, 0.0F))) {
                copy_share_url(controller, state, state.last_published_pack_id, share_url);
            }
            ImGui::EndChild();
            ImGui::PopStyleColor();
        }
        ImGui::Dummy(ImVec2(0.0F, 18.0F * seller_scale));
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
                       5,
                       ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY)) {
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableSetupColumn("Title", ImGuiTableColumnFlags_WidthStretch, 0.42F);
            ImGui::TableSetupColumn("Price", ImGuiTableColumnFlags_WidthFixed, 78.0F);
            ImGui::TableSetupColumn("Files", ImGuiTableColumnFlags_WidthFixed, 54.0F);
            ImGui::TableSetupColumn("Folder / UID", ImGuiTableColumnFlags_WidthStretch, 0.34F);
            ImGui::TableSetupColumn("Share", ImGuiTableColumnFlags_WidthFixed, 74.0F);
            ImGui::TableHeadersRow();

            for (const auto& p_item : packs) {
                ImGui::PushID(p_item.pack_id.c_str());
                ImGui::TableNextRow(ImGuiTableRowFlags_None, 44.0F * seller_scale);
                ImGui::TableSetColumnIndex(0);
                const bool item_is_movie = (p_item.media_type == "MOVIE");
                const TextureInfo thumb = state.textures.get_or_load_b64_info("mounted_" + p_item.pack_id, p_item.cover_art_b64);
                DrawCoverImageInfo(thumb, ImVec2(32.0F * seller_scale, 32.0F * seller_scale), item_is_movie, 4.0F * seller_scale);
                ImGui::SameLine(0.0F, 8.0F * seller_scale);
                ImGui::BeginGroup();
                TextEllipsis(p_item.title.c_str(), std::max(60.0F, ImGui::GetContentRegionAvail().x), kVecText);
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
                TextEllipsis(path_to_utf8(p_item.folder_path.filename()).c_str(), std::max(60.0F, ImGui::GetContentRegionAvail().x), kVecMuted);
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("UID: %s\nFolder: %s", p_item.pack_id.c_str(), path_to_utf8(p_item.folder_path).c_str());
                }

                ImGui::TableSetColumnIndex(4);
                const bool copied_this =
                    (state.copy_share_url_timer > 0.0F && state.last_copied_share_id == p_item.pack_id);
                if (ImGui::SmallButton(copied_this ? "Copied!" : "Share")) {
                    copy_share_url(controller, state, p_item.pack_id, build_pack_share_url(p_item.pack_id));
                }
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("%s", build_pack_share_url(p_item.pack_id).c_str());
                }
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
        ImGui::EndChild();

        ImGui::EndTable();
    }
}

void render_sales_invoices_view(HWND hwnd, DesktopController& controller, UiState& state) {
    const float scale = (state.dpi_scale > 0.5F) ? state.dpi_scale : 1.0F;
    const SellerSalesApiResponse sales = controller.seller_sales();
    const BuyerInvoicesApiResponse invoices = controller.buyer_invoices();
    const PullProgressState pull = controller.pull_progress();

    ImGui::BeginChild("##ledger_header", ImVec2(0.0F, 0.0F), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
    if (ImGui::BeginTable("##ledger_hdr_tbl", 2, ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("summary", ImGuiTableColumnFlags_WidthStretch, 1.0F);
        ImGui::TableSetupColumn("actions", ImGuiTableColumnFlags_WidthFixed, 236.0F * scale);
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
        const float hdr_btn_h = resolve_btn_height(32.0F * scale);
        if (ImGui::Button("Refresh", ImVec2(100.0F * scale, hdr_btn_h))) {
            std::string err;
            state.ledger_feedback_error = !controller.refresh_sales_and_invoices_now(err);
            state.ledger_feedback = state.ledger_feedback_error ? err : "Sales & invoices refreshed.";
        }
        ImGui::SameLine();
        if (ImGui::Button("Export CSV", ImVec2(124.0F * scale, hdr_btn_h))) {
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

    const float scale = (state.dpi_scale > 0.5F) ? state.dpi_scale : 1.0F;
    const float apply_w = std::max(
        195.0F * scale,
        ImGui::CalcTextSize("Apply Relay Settings").x + ImGui::GetStyle().FramePadding.x * 2.0F);
    if (ImGui::Button("Apply Relay Settings", ImVec2(apply_w, resolve_btn_height(34.0F * scale))) || changed) {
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

    const float scale = (state.dpi_scale > 0.5F) ? state.dpi_scale : 1.0F;
    const float browse_w = 135.0F * scale;
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    ImGui::TextUnformatted("WAV File");
    ImGui::SetNextItemWidth(std::max(140.0F * scale, ImGui::GetContentRegionAvail().x - browse_w - spacing));
    ImGui::InputText("##inspect_wav", state.inspect_wav_buf.data(), state.inspect_wav_buf.size());
    ImGui::SameLine();
    if (ImGui::Button("Browse WAV...", ImVec2(browse_w, 0.0F))) {
        std::filesystem::path picked;
        if (pick_wav_file_dialog(hwnd, picked)) {
            copy_to_buf(state.inspect_wav_buf.data(), state.inspect_wav_buf.size(), picked.string());
            state.last_watermark = controller.verify_watermark(picked);
        }
    }

    const float verify_w = std::max(
        175.0F * scale,
        ImGui::CalcTextSize("Verify Watermark").x + ImGui::GetStyle().FramePadding.x * 2.0F);
    if (ImGui::Button("Verify Watermark", ImVec2(verify_w, resolve_btn_height(34.0F * scale)))) {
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

void render_now_playing_bar(HWND hwnd, DesktopController& controller, UiState& state, float bar_h) {
    const PlaybackStatus a_st = controller.audio_player().status();
    const VideoPlaybackStatus v_st = controller.video_player().status();
    const bool use_video = state.now_playing_is_video && v_st.loaded;
    const bool has_media = use_video || a_st.loaded;

    const float scale = (state.dpi_scale > 0.5F) ? state.dpi_scale : 1.0F;
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 14.0F * scale);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14.0F * scale, 6.0F * scale));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8.0F * scale, 4.0F * scale));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, kVecPanelBg);
    ImGui::BeginChild(
        "##now_playing_bar",
        ImVec2(0.0F, bar_h),
        ImGuiChildFlags_Borders,
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

    const float inner_h = ImGui::GetContentRegionAvail().y;
    const float bar_w = ImGui::GetContentRegionAvail().x;
    const float meta_w = std::clamp(bar_w * 0.24F, 150.0F * scale, 260.0F * scale);
    const float vol_w = std::clamp(bar_w * 0.30F, 276.0F * scale, 360.0F * scale);

    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(8.0F * scale, 0.0F));
    if (ImGui::BeginTable(
            "##np_tbl",
            3,
            ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoPadOuterX)) {
        ImGui::TableSetupColumn("meta", ImGuiTableColumnFlags_WidthFixed, meta_w);
        ImGui::TableSetupColumn("center", ImGuiTableColumnFlags_WidthStretch, 1.0F);
        ImGui::TableSetupColumn("vol", ImGuiTableColumnFlags_WidthFixed, vol_w);
        ImGui::TableNextRow();

        // Left: Cover thumbnail + Active track/movie title
        ImGui::TableSetColumnIndex(0);
        {
            const float col_base_y = ImGui::GetCursorPosY();
            const float thumb_sz = std::min(48.0F * scale, std::max(32.0F * scale, inner_h - 4.0F * scale));
            const float thumb_off_y = std::max(0.0F, (inner_h - thumb_sz) * 0.5F);
            ImGui::SetCursorPosY(col_base_y + thumb_off_y);

            const TextureInfo cover_tex = !state.now_playing_pack_id.empty()
                ? state.textures.get_or_load_b64_info(
                      "pack_" + state.now_playing_pack_id,
                      lookup_pack_cover_b64(controller, state.now_playing_pack_id))
                : TextureInfo{};
            DrawCoverImageInfo(cover_tex, ImVec2(thumb_sz, thumb_sz), use_video, 6.0F * scale);

            ImGui::SameLine(0.0F, 10.0F * scale);
            const float body_line_h = ImGui::GetTextLineHeight();
            float cap_line_h = body_line_h;
            {
                ScopedFont sf(state.fonts.caption);
                cap_line_h = ImGui::GetTextLineHeight();
            }
            const float txt_block_h = body_line_h + cap_line_h + 4.0F * scale;
            ImGui::SetCursorPosY(col_base_y + std::max(0.0F, (inner_h - txt_block_h) * 0.5F));
            ImGui::BeginGroup();
            const float np_txt_w = std::max(60.0F * scale, meta_w - thumb_sz - 18.0F * scale);
            const std::string title_txt = use_video
                ? v_st.current_file_name
                : (a_st.loaded ? a_st.current_file_name : std::string("Nothing playing"));
            TextEllipsis(title_txt.c_str(), np_txt_w, kVecText);
            {
                ScopedFont sf(state.fonts.caption);
                if (has_media) {
                    const std::string sub = !state.now_playing_pack_title.empty()
                        ? state.now_playing_pack_title
                        : (use_video ? std::string("Video Playback") : std::string("Audio Playback"));
                    TextEllipsis(sub.c_str(), np_txt_w, kVecMuted);
                } else {
                    TextEllipsis("Select a track in My Library", np_txt_w, kVecMuted);
                }
            }
            ImGui::EndGroup();
        }

        // Center: Shuffle / Prev / Play-Pause / Stop / Next / Repeat + Interactive Seek Scrubber
        ImGui::TableSetColumnIndex(1);
        {
            const bool is_playing = use_video ? v_st.playing : a_st.playing;
            const float transport_btn_h = resolve_btn_height(28.0F * scale);
            const float scrubber_h = 18.0F * scale;
            const float row_gap = 4.0F * scale;
            const float center_block_h = transport_btn_h + row_gap + scrubber_h;
            const float col_base_y = ImGui::GetCursorPosY();
            ImGui::SetCursorPosY(col_base_y + std::max(0.0F, (inner_h - center_block_h) * 0.5F));

            const float center_w = ImGui::GetContentRegionAvail().x;
            const float transport_w = 236.0F * scale;
            const float offset_x = std::max(0.0F, (center_w - transport_w) * 0.5F);
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + offset_x);

            const bool shuf_on = state.audio_queue.shuffle();
            if (icon_transport_button(
                    "np_shuffle",
                    icons::draw_shuffle_icon,
                    shuf_on ? kColBlue : kColMuted,
                    32.0F * scale,
                    transport_btn_h)) {
                state.audio_queue.set_shuffle(!shuf_on);
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Shuffle: %s", shuf_on ? "On" : "Off");
            }
            ImGui::SameLine(0.0F, 6.0F * scale);

            if (icon_transport_button("np_prev", icons::draw_prev_icon, kColWhite, 34.0F * scale, transport_btn_h)) {
                step_playback_track(controller, state, -1);
            }
            ImGui::SameLine(0.0F, 6.0F * scale);
            if (icon_transport_button(
                    "np_play_pause",
                    is_playing ? icons::draw_pause_bars : icons::draw_play_triangle,
                    kColWhite,
                    40.0F * scale,
                    transport_btn_h,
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
            ImGui::SameLine(0.0F, 6.0F * scale);
            if (icon_transport_button("np_stop", icons::draw_stop_square, kColWhite, 34.0F * scale, transport_btn_h)) {
                if (use_video) {
                    controller.video_player().stop();
                } else {
                    controller.audio_player().stop();
                    state.audio_auto_advance_armed = false;
                }
            }
            ImGui::SameLine(0.0F, 6.0F * scale);
            if (icon_transport_button("np_next", icons::draw_next_icon, kColWhite, 34.0F * scale, transport_btn_h)) {
                step_playback_track(controller, state, 1);
            }
            ImGui::SameLine(0.0F, 6.0F * scale);

            const RepeatMode rep = state.audio_queue.repeat_mode();
            const ImU32 rep_col = (rep == RepeatMode::Off) ? kColMuted : kColBlue;
            ImGui::PushID("np_repeat");
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.14F, 0.16F, 0.21F, 1.0F));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.20F, 0.23F, 0.29F, 1.0F));
            const ImVec2 rep_pos = ImGui::GetCursorScreenPos();
            if (ImGui::Button("##rep_btn", ImVec2(32.0F * scale, transport_btn_h))) {
                (void)state.audio_queue.cycle_repeat_mode();
            }
            icons::draw_repeat_icon(
                ImGui::GetWindowDrawList(),
                ImVec2(rep_pos.x + 7.0F * scale, rep_pos.y + 5.0F * scale),
                18.0F * scale,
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

            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(6.0F * scale, 2.0F * scale));
            {
                ScopedFont sf(state.fonts.caption);
                ImGui::AlignTextToFramePadding();
                ImGui::TextColored(kVecMuted, "%s", format_mm_ss(pos_sec).c_str());
            }
            ImGui::SameLine(0.0F, 8.0F * scale);
            float seek_val = std::clamp(pos_sec, 0.0F, safe_dur);
            const float slider_w = std::max(80.0F * scale, ImGui::GetContentRegionAvail().x - 54.0F * scale);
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
            ImGui::SameLine(0.0F, 8.0F * scale);
            {
                ScopedFont sf(state.fonts.caption);
                ImGui::AlignTextToFramePadding();
                ImGui::TextColored(kVecMuted, "%s", format_mm_ss(dur_sec).c_str());
            }
            ImGui::PopStyleVar();
        }

        // Right: EQ, Queue, Mute, Volume slider, and Fullscreen
        ImGui::TableSetColumnIndex(2);
        {
            const float ctrl_h = resolve_btn_height(28.0F * scale);
            const float col_base_y = ImGui::GetCursorPosY();
            ImGui::SetCursorPosY(col_base_y + std::max(0.0F, (inner_h - ctrl_h) * 0.5F));

            const bool eq_active = state.show_eq_drawer || state.eq_ui_settings.enabled;
            if (icon_transport_button(
                    "np_eq",
                    icons::draw_eq_icon,
                    state.show_eq_drawer ? kColWhite : (eq_active ? kColBlue : kColMuted),
                    34.0F * scale,
                    ctrl_h,
                    state.show_eq_drawer)) {
                state.show_eq_drawer = !state.show_eq_drawer;
                if (state.show_eq_drawer) {
                    state.show_queue_drawer = false;
                }
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("5-Band Equalizer (%s)", state.eq_ui_settings.preset_name.c_str());
            }
            ImGui::SameLine(0.0F, 6.0F * scale);

            char q_lbl[32]{};
            if (state.audio_queue.empty()) {
                std::snprintf(q_lbl, sizeof(q_lbl), "Queue");
            } else {
                std::snprintf(q_lbl, sizeof(q_lbl), "Queue (%zu)", state.audio_queue.size());
            }
            const float q_btn_w = std::max(
                82.0F * scale,
                ImGui::CalcTextSize(q_lbl).x + ImGui::GetStyle().FramePadding.x * 2.0F);
            ImGui::PushStyleColor(
                ImGuiCol_Button,
                state.show_queue_drawer ? ImVec4(0.23F, 0.51F, 0.96F, 1.0F) : ImVec4(0.14F, 0.16F, 0.21F, 1.0F));
            if (ImGui::Button(q_lbl, ImVec2(q_btn_w, ctrl_h))) {
                state.show_queue_drawer = !state.show_queue_drawer;
                if (state.show_queue_drawer) {
                    state.show_eq_drawer = false;
                }
            }
            ImGui::PopStyleColor();
            ImGui::SameLine(0.0F, 8.0F * scale);

            const bool is_muted = use_video ? v_st.muted : a_st.muted;
            if (icon_transport_button(
                    "np_mute",
                    is_muted ? icons::draw_volume_muted_icon : icons::draw_volume_icon,
                    is_muted ? kColRed : kColMuted,
                    28.0F * scale,
                    ctrl_h)) {
                const bool next_mute = !is_muted;
                controller.audio_player().set_muted(next_mute);
                controller.video_player().set_muted(next_mute);
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("%s (M)", is_muted ? "Unmute" : "Mute");
            }
            ImGui::SameLine(0.0F, 6.0F * scale);

            const float slider_pad_y = std::max(2.0F * scale, (ctrl_h - ImGui::GetFontSize()) * 0.5F);
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(6.0F * scale, slider_pad_y));
            float vol_pct = (use_video ? v_st.volume : a_st.volume) * 100.0F;
            ImGui::SetNextItemWidth(std::max(54.0F * scale, ImGui::GetContentRegionAvail().x - 36.0F * scale));
            if (ImGui::SliderFloat("##np_vol", &vol_pct, 0.0F, 100.0F, "%.0f%%")) {
                const float norm_vol = std::clamp(vol_pct / 100.0F, 0.0F, 1.0F);
                controller.audio_player().set_volume(norm_vol);
                controller.video_player().set_volume(norm_vol);
            }
            ImGui::PopStyleVar();
            ImGui::SameLine(0.0F, 6.0F * scale);
            if (icon_transport_button(
                    "np_fullscreen",
                    state.video_fullscreen ? icons::draw_fullscreen_exit_icon : icons::draw_fullscreen_enter_icon,
                    v_st.loaded ? kColWhite : kColMuted,
                    28.0F * scale,
                    ctrl_h,
                    state.video_fullscreen)) {
                if (v_st.loaded) {
                    set_video_fullscreen(hwnd, state, !state.video_fullscreen);
                } else {
                    state.video_theater_mode = !state.video_theater_mode;
                }
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Fullscreen Player (F)");
            }
        }

        ImGui::EndTable();
    }
    ImGui::PopStyleVar();

    ImGui::EndChild();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(3);
}

void render_toasts(DesktopController& controller, float dpi_scale = 1.0F) {
    const auto toasts = controller.active_toasts();
    if (toasts.empty()) {
        return;
    }

    const float scale = (dpi_scale > 0.5F) ? dpi_scale : 1.0F;
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const auto now = std::chrono::steady_clock::now();
    const float toast_width = 350.0F * scale;
    const float toast_max_h = 170.0F * scale;
    const float pad = 16.0F * scale;
    float y_offset = vp->WorkPos.y + vp->WorkSize.y - 96.0F * scale;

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
            ImVec2(vp->WorkPos.x + vp->WorkSize.x - pad, y_offset),
            ImGuiCond_Always,
            ImVec2(1.0F, 1.0F));
        ImGui::SetNextWindowSizeConstraints(ImVec2(toast_width, 0.0F), ImVec2(toast_width, toast_max_h));
        ImGui::SetNextWindowBgAlpha(alpha * 0.96F);

        ImGui::PushStyleColor(ImGuiCol_Border, accent);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 8.0F * scale);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.5F);

        char win_name[48]{};
        std::snprintf(win_name, sizeof(win_name), "##toast_%llu", static_cast<unsigned long long>(toast.id));
        if (ImGui::Begin(win_name, nullptr, kToastFlags)) {
            if (ImGui::BeginTable("##t_hdr", 2, ImGuiTableFlags_SizingStretchProp)) {
                ImGui::TableSetupColumn("t", ImGuiTableColumnFlags_WidthStretch, 1.0F);
                ImGui::TableSetupColumn("x", ImGuiTableColumnFlags_WidthFixed, 24.0F * scale);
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
            y_offset -= (ImGui::GetWindowHeight() + 8.0F * scale);
        }
        ImGui::End();

        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor();
    }
}

} // namespace

void apply_kaarbit_dark_theme(float dpi_scale) {
    ImGuiStyle& style = ImGui::GetStyle();
    style = ImGuiStyle();
    ImGui::StyleColorsDark(&style);
    style.FontScaleMain = 1.0F;
    style.FontScaleDpi = 1.0F;
    ImGui::GetIO().FontGlobalScale = 1.0F;

    style.WindowRounding = 12.0F;
    style.ChildRounding = 14.0F;
    style.FrameRounding = 10.0F;
    style.PopupRounding = 12.0F;
    style.GrabRounding = 10.0F;
    style.ScrollbarRounding = 10.0F;
    style.TabRounding = 10.0F;

    style.WindowBorderSize = 1.0F;
    style.ChildBorderSize = 1.0F;
    style.PopupBorderSize = 1.0F;

    style.WindowPadding = ImVec2(16.0F, 16.0F);
    style.FramePadding = ImVec2(12.0F, 6.0F);
    style.ButtonTextAlign = ImVec2(0.5F, 0.5F);
    style.ItemSpacing = ImVec2(10.0F, 10.0F);
    style.CellPadding = ImVec2(10.0F, 6.0F);
    style.ScrollbarSize = 12.0F;

    ImVec4* colors = style.Colors;
    colors[ImGuiCol_WindowBg] = ImVec4(0.043F, 0.055F, 0.078F, 1.0F);        // #0B0E14
    colors[ImGuiCol_ChildBg] = ImVec4(0.067F, 0.086F, 0.133F, 1.0F);         // #111622
    colors[ImGuiCol_PopupBg] = ImVec4(0.067F, 0.086F, 0.133F, 0.98F);        // #111622
    colors[ImGuiCol_Border] = ImVec4(0.580F, 0.639F, 0.722F, 0.14F);         // rgba(148,163,184,0.14)
    colors[ImGuiCol_FrameBg] = ImVec4(0.090F, 0.118F, 0.180F, 1.0F);         // #171E2E
    colors[ImGuiCol_FrameBgHovered] = ImVec4(0.122F, 0.161F, 0.239F, 1.0F);  // #1F293D
    colors[ImGuiCol_FrameBgActive] = ImVec4(0.145F, 0.200F, 0.306F, 1.0F);
    colors[ImGuiCol_Button] = ImVec4(0.090F, 0.118F, 0.180F, 1.0F);          // #171E2E
    colors[ImGuiCol_ButtonHovered] = ImVec4(0.122F, 0.161F, 0.239F, 1.0F);   // #1F293D
    colors[ImGuiCol_ButtonActive] = ImVec4(0.114F, 0.306F, 0.847F, 1.0F);    // #1D4ED8
    colors[ImGuiCol_Header] = ImVec4(0.145F, 0.388F, 0.922F, 0.24F);
    colors[ImGuiCol_HeaderHovered] = ImVec4(0.231F, 0.510F, 0.965F, 0.38F);
    colors[ImGuiCol_HeaderActive] = ImVec4(0.145F, 0.388F, 0.922F, 0.55F);
    colors[ImGuiCol_TableHeaderBg] = ImVec4(0.067F, 0.086F, 0.133F, 1.0F);
    colors[ImGuiCol_TableRowBg] = ImVec4(0.0F, 0.0F, 0.0F, 0.0F);
    colors[ImGuiCol_TableRowBgAlt] = ImVec4(0.580F, 0.639F, 0.722F, 0.03F);
    colors[ImGuiCol_SliderGrab] = ImVec4(0.145F, 0.388F, 0.922F, 1.0F);      // #2563EB
    colors[ImGuiCol_SliderGrabActive] = ImVec4(0.231F, 0.510F, 0.965F, 1.0F);// #3B82F6
    colors[ImGuiCol_CheckMark] = ImVec4(0.231F, 0.510F, 0.965F, 1.0F);
    colors[ImGuiCol_Separator] = ImVec4(0.580F, 0.639F, 0.722F, 0.14F);
    colors[ImGuiCol_NavHighlight] = ImVec4(0.145F, 0.388F, 0.922F, 1.0F);
    colors[ImGuiCol_Text] = ImVec4(0.945F, 0.961F, 0.976F, 1.0F);            // #F1F5F9
    colors[ImGuiCol_TextDisabled] = ImVec4(0.580F, 0.639F, 0.722F, 1.0F);    // #94A3B8

    const float scale = (dpi_scale > 0.5F) ? dpi_scale : 1.0F;
    if (std::abs(scale - 1.0F) > 0.01F) {
        style.ScaleAllSizes(scale);
    }
}

void load_kaarbit_fonts(float dpi_scale, UiFonts& out_fonts) {
    ImGuiIO& io = ImGui::GetIO();
    io.FontGlobalScale = 1.0F;
    io.Fonts->Clear();
    const float scale = (dpi_scale > 0.5F) ? dpi_scale : 1.0F;

    std::vector<std::filesystem::path> inter_regular_candidates;
    std::vector<std::filesystem::path> inter_bold_candidates;
    std::array<wchar_t, 1024> exe_buf{};
    const DWORD exe_len = GetModuleFileNameW(nullptr, exe_buf.data(), static_cast<DWORD>(exe_buf.size()));
    if (exe_len > 0U && exe_len < exe_buf.size()) {
        const std::filesystem::path exe_dir = std::filesystem::path(exe_buf.data()).parent_path();
        inter_regular_candidates.emplace_back(exe_dir / "assets" / "fonts" / "Inter-Regular.ttf");
        inter_bold_candidates.emplace_back(exe_dir / "assets" / "fonts" / "Inter-SemiBold.ttf");
    }
    inter_regular_candidates.emplace_back("assets/fonts/Inter-Regular.ttf");
    inter_bold_candidates.emplace_back("assets/fonts/Inter-SemiBold.ttf");
#ifdef KAARBIT_SOURCE_DIR
    inter_regular_candidates.emplace_back(std::filesystem::path(KAARBIT_SOURCE_DIR) / "assets" / "fonts" / "Inter-Regular.ttf");
    inter_bold_candidates.emplace_back(std::filesystem::path(KAARBIT_SOURCE_DIR) / "assets" / "fonts" / "Inter-SemiBold.ttf");
#endif

    std::error_code ec;
    std::filesystem::path body_path;
    std::filesystem::path bold_path;
    for (const auto& p : inter_regular_candidates) {
        if (std::filesystem::is_regular_file(p, ec)) {
            body_path = p;
            break;
        }
    }
    for (const auto& p : inter_bold_candidates) {
        if (std::filesystem::is_regular_file(p, ec)) {
            bold_path = p;
            break;
        }
    }

    if (body_path.empty()) {
        std::filesystem::path font_dir = "C:/Windows/Fonts";
        char* windir = nullptr;
        std::size_t windir_len = 0;
        if (_dupenv_s(&windir, &windir_len, "WINDIR") == 0 && windir != nullptr) {
            font_dir = std::filesystem::path(windir) / "Fonts";
            std::free(windir);
        }

        const auto regular_ttf = font_dir / "segoeui.ttf";
        const auto bold_ttf = font_dir / "segoeuib.ttf";
        const auto semibold_ttf = font_dir / "seguisb.ttf";
        const auto fallback_ttf = font_dir / "arial.ttf";

        if (std::filesystem::exists(regular_ttf, ec)) {
            body_path = regular_ttf;
        } else if (std::filesystem::exists(fallback_ttf, ec)) {
            body_path = fallback_ttf;
        }
        if (std::filesystem::exists(bold_ttf, ec)) {
            bold_path = bold_ttf;
        } else if (std::filesystem::exists(semibold_ttf, ec)) {
            bold_path = semibold_ttf;
        } else {
            bold_path = body_path;
        }
    } else if (bold_path.empty()) {
        bold_path = body_path;
    }

    if (!body_path.empty()) {
        ImFontConfig font_cfg{};
        font_cfg.OversampleH = 3;
        font_cfg.OversampleV = 2;
        font_cfg.PixelSnapH = true;

        const std::string body_str = path_to_utf8(body_path);
        const std::string bold_str = path_to_utf8(bold_path);
        out_fonts.body = io.Fonts->AddFontFromFileTTF(body_str.c_str(), std::round(16.0F * scale), &font_cfg);
        out_fonts.header = io.Fonts->AddFontFromFileTTF(bold_str.c_str(), std::round(20.0F * scale), &font_cfg);
        out_fonts.brand = io.Fonts->AddFontFromFileTTF(bold_str.c_str(), std::round(24.0F * scale), &font_cfg);
        out_fonts.title = io.Fonts->AddFontFromFileTTF(bold_str.c_str(), std::round(28.0F * scale), &font_cfg);
        out_fonts.caption = io.Fonts->AddFontFromFileTTF(body_str.c_str(), std::round(13.0F * scale), &font_cfg);
        io.FontDefault = out_fonts.body;
    } else {
        ImFontConfig font_cfg{};
        font_cfg.SizePixels = std::round(13.0F * scale);
        font_cfg.OversampleH = 3;
        font_cfg.OversampleV = 2;
        font_cfg.PixelSnapH = true;
        out_fonts.body = io.Fonts->AddFontDefault(&font_cfg);
        out_fonts.header = out_fonts.body;
        out_fonts.brand = out_fonts.body;
        out_fonts.title = out_fonts.body;
        out_fonts.caption = out_fonts.body;
        io.FontDefault = out_fonts.body;
    }
}

void init_ui_state(
    UiState& state,
    const DesktopController& controller,
    ID3D11Device* device,
    ID3D11DeviceContext* context) {
    state.textures.init(device, context);
    if (const auto icon_path = find_brand_icon_path(); !icon_path.empty()) {
        state.brand_icon_info = state.textures.get_or_load_file_info(icon_path);
    }
    sync_ui_buffers_from_controller(state, controller);
    state.video_hud_last_activity = std::chrono::steady_clock::now();
    copy_to_buf(state.pack_id_buf.data(), state.pack_id_buf.size(), DesktopController::generate_uuid_v4());
    copy_to_buf(state.title_buf.data(), state.title_buf.size(), "Midnight Synth Pack");
    copy_to_buf(state.artist_buf.data(), state.artist_buf.size(), controller.config().user_handle);
}

void shutdown_ui_state(UiState& state) {
    state.brand_icon_info = TextureInfo{};
    state.textures.shutdown();
}

void render_video_error_banner(UiState& state) {
    if (state.video_error_banner.empty()) {
        return;
    }
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.28F, 0.08F, 0.09F, 0.96F));
    ImGui::PushStyleColor(ImGuiCol_Border, kVecRed);
    ImGui::BeginChild("##video_err_banner", ImVec2(0.0F, 0.0F), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
    ImGui::TextColored(kVecRed, "VIDEO PREVIEW DIAGNOSTIC");
    ImGui::SameLine(std::max(180.0F, ImGui::GetWindowContentRegionMax().x - 86.0F));
    if (ImGui::SmallButton("Dismiss##vid_err")) {
        state.video_error_banner.clear();
    }
    ImGui::TextWrapped("%s", state.video_error_banner.c_str());
    ImGui::EndChild();
    ImGui::PopStyleColor(2);
    ImGui::Spacing();
}

void render_ui_frame(HWND hwnd, DesktopController& controller, UiState& state) {
    // Surface async video decode/load errors as visible UI toasts + banner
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
            state.video_tex_pitch = 0;
            state.video_error_banner = vid_err;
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
                    const std::filesystem::path candidate(pull.final_path);
                    std::error_code ec;
                    if (std::filesystem::is_regular_file(candidate, ec)) {
                        preview_path = candidate;
                    } else if (std::filesystem::is_directory(candidate, ec)) {
                        for (const auto& entry : std::filesystem::recursive_directory_iterator(candidate, ec)) {
                            if (!ec && entry.is_regular_file(ec)) {
                                std::string ext = entry.path().extension().string();
                                std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) {
                                    return static_cast<char>(std::tolower(c));
                                });
                                const bool is_vid_ext = (ext == ".mp4" || ext == ".mov" || ext == ".mkv" || ext == ".webm" || ext == ".avi");
                                const bool is_aud_ext = (ext == ".wav" || ext == ".mp3" || ext == ".flac" || ext == ".ogg" || ext == ".aac" || ext == ".m4a" || ext == ".opus");
                                if ((state.pending_preview_is_video && is_vid_ext) || (!state.pending_preview_is_video && is_aud_ext)) {
                                    preview_path = entry.path();
                                    break;
                                }
                            }
                        }
                    }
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

    const float ui_scale = (state.dpi_scale > 0.5F) ? state.dpi_scale : 1.0F;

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
        render_toasts(controller, ui_scale);
        return;
    }

    ImGui::SetNextWindowPos(vp->WorkPos);
    ImGui::SetNextWindowSize(vp->WorkSize);

    constexpr ImGuiWindowFlags kRootFlags =
        ImGuiWindowFlags_NoTitleBar |
        ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoCollapse |
        ImGuiWindowFlags_NoScrollbar |
        ImGuiWindowFlags_NoScrollWithMouse |
        ImGuiWindowFlags_NoBringToFrontOnFocus;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0F);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0F * ui_scale, 10.0F * ui_scale));
    ImGui::Begin("##kaarbit_root", nullptr, kRootFlags);
    ImGui::PopStyleVar(2);

    render_config_modal(hwnd, controller, state);
    render_duplicate_uid_modal(controller);
    render_rate_and_report_modals(controller, state);
    render_library_delete_modal(controller, state);

    const float player_bar_h = std::max(
        std::round(78.0F * ui_scale),
        ImGui::GetFrameHeight() * 2.0F + 22.0F * ui_scale);
    const float footer_gap = ImGui::GetStyle().ItemSpacing.y;
    const float workspace_h = std::max(
        120.0F * ui_scale,
        std::floor(ImGui::GetContentRegionAvail().y - player_bar_h - footer_gap));
    const bool compact_sidebar = (vp->WorkSize.x < 900.0F * ui_scale);
    const float sidebar_w = compact_sidebar ? (72.0F * ui_scale) : (240.0F * ui_scale);
    const float shell_gap_x = std::round(10.0F * ui_scale);

    render_sidebar(controller, state, sidebar_w, workspace_h, compact_sidebar);
    ImGui::SameLine(0.0F, shell_gap_x);

    ImGui::PushStyleColor(ImGuiCol_ChildBg, kVecCanvasBg);
    ImGui::BeginChild("##main_content_area", ImVec2(0.0F, workspace_h), ImGuiChildFlags_None);
    render_top_header_bar(controller, state);
    ImGui::Spacing();
    render_video_error_banner(state);
    render_admin_notice_banners(controller, ui_scale);
    render_pull_progress_banner(controller, state);

    if (state.video_theater_mode && state.video_pane_open &&
        (v_st.loaded || controller.video_player().is_loading())) {
        const ImVec2 avail = ImGui::GetContentRegionAvail();
        render_video_canvas_with_hud(
            hwnd,
            controller,
            state,
            ImVec2(avail.x, std::max(240.0F, avail.y - 4.0F)),
            false);
    } else {
        switch (state.active_tab) {
            case ActiveTab::Discover:
                render_storefront_view(controller, state);
                break;
            case ActiveTab::Series:
                render_series_view(controller, state);
                break;
            case ActiveTab::MyLibrary:
                render_library_view(hwnd, controller, state);
                break;
            case ActiveTab::PublishPack:
                render_seller_view(hwnd, controller, state);
                break;
            case ActiveTab::ManageSeries:
                render_manage_series_view(hwnd, controller, state);
                break;
            case ActiveTab::Payouts:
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
    ImGui::PopStyleColor();

    render_now_playing_bar(hwnd, controller, state, player_bar_h);

    ImGui::End();

    // Slide-over Detail Drawer, floating drawers & non-blocking toast notifications
    render_detail_drawer(controller, state, workspace_h);
    render_eq_drawer(controller, state);
    render_queue_drawer(controller, state);
    render_toasts(controller, ui_scale);
}

} // namespace desktop::ui
