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
#include <cstring>
#include <string_view>

namespace desktop::ui {

namespace {

constexpr ImU32 kColGreen = IM_COL32(46, 204, 113, 255);
constexpr ImU32 kColRed = IM_COL32(231, 76, 60, 255);
constexpr ImU32 kColBlue = IM_COL32(59, 130, 246, 255);
constexpr ImU32 kColAmber = IM_COL32(245, 158, 11, 255);
constexpr ImU32 kColMuted = IM_COL32(148, 163, 184, 255);
constexpr ImU32 kColWhite = IM_COL32(241, 245, 249, 255);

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

ImVec4 reputation_tag_color(std::string_view tag) noexcept {
    if (tag == "Trusted") {
        return ImVec4(0.18F, 0.80F, 0.44F, 1.0F);
    }
    if (tag == "Caution") {
        return ImVec4(0.96F, 0.62F, 0.04F, 1.0F);
    }
    if (tag == "Suspended") {
        return ImVec4(0.90F, 0.30F, 0.24F, 1.0F);
    }
    return ImVec4(0.23F, 0.51F, 0.96F, 1.0F);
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

void render_admin_notice_banners(DesktopController& controller) {
    const auto notices = controller.active_admin_notices();
    if (notices.empty()) {
        return;
    }

    for (std::size_t i = 0; i < notices.size() && i < 2U; ++i) {
        const auto& n = notices[i];
        ImGui::PushID(n.id.empty() ? static_cast<int>(i) : static_cast<int>(std::hash<std::string>{}(n.id)));
        ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.96F, 0.62F, 0.04F, 0.95F));
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.18F, 0.13F, 0.08F, 0.96F));
        ImGui::BeginChild("##admin_notice_banner", ImVec2(0.0F, 0.0F), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
        if (ImGui::BeginTable("##an_tbl", 2, ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn("msg", ImGuiTableColumnFlags_WidthStretch, 1.0F);
            ImGui::TableSetupColumn("btn", ImGuiTableColumnFlags_WidthFixed, 80.0F);
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::TextColored(
                ImVec4(0.96F, 0.68F, 0.12F, 1.0F),
                "%s  |  %s",
                n.is_broadcast ? "[NETWORK NOTICE]" : "[ADMIN NOTICE]",
                n.title.c_str());
            ImGui::TextWrapped("%s", n.body.c_str());
            ImGui::TableSetColumnIndex(1);
            if (ImGui::Button("Dismiss", ImVec2(-FLT_MIN, 26.0F))) {
                controller.dismiss_admin_notice(n.id);
            }
            ImGui::EndTable();
        }
        ImGui::EndChild();
        ImGui::PopStyleColor(2);
        ImGui::PopID();
    }
}

void render_rate_and_report_modals(DesktopController& controller, UiState& state) {
    if (state.show_rate_modal) {
        ImGui::OpenPopup("Rate Seller");
    }
    if (ImGui::BeginPopupModal("Rate Seller", &state.show_rate_modal, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("Pack: %s", state.rate_pack_title.c_str());
        ImGui::TextColored(ImVec4(0.58F, 0.64F, 0.72F, 1.0F), "Receipt: %s", short_uuid(state.rate_receipt_id).c_str());
        ImGui::Separator();
        ImGui::TextUnformatted("Select Star Rating:");
        for (int s = 1; s <= 5; ++s) {
            if (s > 1) {
                ImGui::SameLine();
            }
            const bool selected = (state.rate_stars == s);
            if (selected) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.96F, 0.62F, 0.04F, 1.0F));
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
        ImGui::SetNextItemWidth(360.0F);
        ImGui::InputText("##rate_comment", state.rate_comment_buf.data(), state.rate_comment_buf.size());

        if (!state.rate_feedback.empty()) {
            ImGui::PushStyleColor(
                ImGuiCol_Text,
                state.rate_feedback_error ? ImVec4(0.90F, 0.30F, 0.24F, 1.0F) : ImVec4(0.18F, 0.80F, 0.44F, 1.0F));
            ImGui::TextWrapped("%s", state.rate_feedback.c_str());
            ImGui::PopStyleColor();
        }

        if (ImGui::Button("Submit Rating", ImVec2(140.0F, 30.0F))) {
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
        if (ImGui::Button("Cancel", ImVec2(90.0F, 30.0F))) {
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
        ImGui::TextColored(
            ImVec4(0.58F, 0.64F, 0.72F, 1.0F),
            "Target Seller: %s",
            short_uuid(state.report_target_user_id).c_str());
        ImGui::Separator();

        static constexpr const char* kCategories[] = {
            "DMCA / Copyright",
            "Corrupt or Fake Media",
            "Fraud / Scam",
            "Harassment / Policy Violation",
        };
        ImGui::SetNextItemWidth(360.0F);
        ImGui::Combo("Category", &state.report_category_idx, kCategories, 4);
        ImGui::TextUnformatted("Details:");
        ImGui::SetNextItemWidth(360.0F);
        ImGui::InputTextMultiline("##report_details", state.report_details_buf.data(), state.report_details_buf.size(), ImVec2(360.0F, 84.0F));

        if (!state.report_feedback.empty()) {
            ImGui::PushStyleColor(
                ImGuiCol_Text,
                state.report_feedback_error ? ImVec4(0.90F, 0.30F, 0.24F, 1.0F) : ImVec4(0.18F, 0.80F, 0.44F, 1.0F));
            ImGui::TextWrapped("%s", state.report_feedback.c_str());
            ImGui::PopStyleColor();
        }

        if (ImGui::Button("Submit Report", ImVec2(140.0F, 30.0F))) {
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
        if (ImGui::Button("Cancel", ImVec2(90.0F, 30.0F))) {
            state.show_report_modal = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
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

void draw_cover_thumbnail(ImTextureID tex_id, float size, bool is_movie) {
    if (tex_id != 0) {
        ImGui::Image(tex_id, ImVec2(size, size));
        return;
    }
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImU32 bg = is_movie ? IM_COL32(48, 28, 62, 255) : IM_COL32(25, 42, 68, 255);
    const ImU32 border = is_movie ? IM_COL32(168, 85, 247, 255) : IM_COL32(59, 130, 246, 255);
    dl->AddRectFilled(pos, ImVec2(pos.x + size, pos.y + size), bg, 4.0F);
    dl->AddRect(pos, ImVec2(pos.x + size, pos.y + size), border, 4.0F, 0, 1.2F);
    ImGui::Dummy(ImVec2(size, size));
}

bool icon_tab_button(
    const char* id,
    const char* label,
    bool active,
    void (*draw_icon)(ImDrawList*, ImVec2, float, ImU32)) {
    ImGui::PushID(id);
    if (active) {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18F, 0.34F, 0.62F, 1.0F));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.22F, 0.40F, 0.72F, 1.0F));
    } else {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.13F, 0.15F, 0.19F, 1.0F));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.18F, 0.21F, 0.26F, 1.0F));
    }

    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const bool clicked = ImGui::Button(label, ImVec2(-FLT_MIN, 34.0F));
    if (draw_icon) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImU32 icon_col = active ? kColWhite : kColMuted;
        draw_icon(dl, ImVec2(pos.x + 10.0F, pos.y + 8.0F), 18.0F, icon_col);
    }

    ImGui::PopStyleColor(2);
    ImGui::PopID();
    return clicked;
}

bool icon_transport_button(
    const char* id,
    void (*draw_icon)(ImDrawList*, ImVec2, float, ImU32),
    ImU32 icon_col) {
    ImGui::PushID(id);
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const bool clicked = ImGui::Button("##transport", ImVec2(36.0F, 32.0F));
    if (draw_icon) {
        draw_icon(ImGui::GetWindowDrawList(), ImVec2(pos.x + 8.0F, pos.y + 6.0F), 20.0F, icon_col);
    }
    ImGui::PopID();
    return clicked;
}

void sync_ui_buffers_from_controller(UiState& state, const DesktopController& controller) {
    const DesktopConfig cfg = controller.config();
    const RelayStats rs = controller.relay_stats();
    copy_to_buf(state.server_url_buf.data(), state.server_url_buf.size(), cfg.server_http_url);
    copy_to_buf(state.user_handle_buf.data(), state.user_handle_buf.size(), cfg.user_handle);
    copy_to_buf(state.user_id_buf.data(), state.user_id_buf.size(), cfg.user_id);
    copy_to_buf(state.storage_dir_buf.data(), state.storage_dir_buf.size(), cfg.storage_dir.string());
    copy_to_buf(state.dev_paddle_secret_buf.data(), state.dev_paddle_secret_buf.size(), cfg.dev_paddle_secret);
    state.relay_enabled = rs.enabled;
    state.relay_max_kbps = static_cast<int>(rs.max_upload_kbps > 0U ? rs.max_upload_kbps : 2000U);
    state.relay_max_cache_gb = static_cast<int>(rs.max_cache_gb > 0U ? rs.max_cache_gb : 5U);
}

void render_top_bar(DesktopController& controller, UiState& state) {
    const DesktopConfig cfg = controller.config();
    const WalletBalanceInfo bal = controller.wallet_balance();
    const bool connected = controller.is_server_connected();
    const bool store_open = controller.is_store_open();

    if (state.copy_id_feedback_timer > 0.0F) {
        state.copy_id_feedback_timer = std::max(0.0F, state.copy_id_feedback_timer - ImGui::GetIO().DeltaTime);
    }

    ImGui::BeginChild("##top_bar", ImVec2(0.0F, 0.0F), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);

    // Row 1: Connection status + Active User ID (with Copy) | Profile, Role, Balance, Reset Profile, Config
    if (ImGui::BeginTable("##top_row1", 2, ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("left", ImGuiTableColumnFlags_WidthStretch, 1.0F);
        ImGui::TableSetupColumn("right", ImGuiTableColumnFlags_WidthFixed, 0.0F);
        ImGui::TableNextRow();

        ImGui::TableSetColumnIndex(0);
        {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImVec2 led_pos = ImGui::GetCursorScreenPos();
            icons::draw_status_dot(
                dl, ImVec2(led_pos.x + 8.0F, led_pos.y + 13.0F), 5.5F, connected ? kColGreen : kColRed);
            ImGui::Dummy(ImVec2(18.0F, 24.0F));
            ImGui::SameLine();
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(
                connected ? ImVec4(0.18F, 0.80F, 0.44F, 1.0F) : ImVec4(0.90F, 0.30F, 0.24F, 1.0F),
                "%s",
                connected ? "ONLINE" : "OFFLINE");

            ImGui::SameLine(0.0F, 12.0F);
            ImGui::TextColored(ImVec4(0.58F, 0.64F, 0.72F, 1.0F), "Profile: %s", cfg.profile_name.c_str());

            ImGui::SameLine(0.0F, 12.0F);
            const bool compact = ImGui::GetContentRegionAvail().x < 340.0F;
            const std::string display_uid = compact ? short_uuid(cfg.user_id) : cfg.user_id;
            ImGui::Text("ID: %s", display_uid.c_str());
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Active User ID: %s", cfg.user_id.c_str());
            }

            ImGui::SameLine(0.0F, 6.0F);
            const char* copy_label = (state.copy_id_feedback_timer > 0.0F) ? "Copied!" : "Copy";
            if (ImGui::SmallButton(copy_label)) {
                ImGui::SetClipboardText(cfg.user_id.c_str());
                state.copy_id_feedback_timer = 1.5F;
            }
        }

        ImGui::TableSetColumnIndex(1);
        {
            const std::string bal_str = format_usd_cents(bal.wallet_balance_cents);
            const std::string role_tag = store_open ? "SELLER LIVE" : (controller.relay_stats().enabled ? "RELAY" : "BUYER");
            ImGui::AlignTextToFramePadding();
            ImGui::Text("%s [%s]", cfg.user_handle.c_str(), role_tag.c_str());

            ImGui::SameLine(0.0F, 10.0F);
            ImGui::TextColored(ImVec4(0.18F, 0.80F, 0.44F, 1.0F), "%s", bal_str.c_str());

            ImGui::SameLine(0.0F, 10.0F);
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.55F, 0.18F, 0.16F, 1.0F));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.72F, 0.24F, 0.20F, 1.0F));
            if (ImGui::Button("Reset Profile")) {
                std::string reset_err;
                if (controller.reset_profile(reset_err)) {
                    sync_ui_buffers_from_controller(state, controller);
                    copy_to_buf(state.pack_id_buf.data(), state.pack_id_buf.size(), DesktopController::generate_uuid_v4());
                    state.scanned_folder_preview.clear();
                    state.seller_feedback = "Profile wiped and fresh identity generated.";
                    state.seller_feedback_error = false;
                } else {
                    state.seller_feedback = reset_err;
                    state.seller_feedback_error = true;
                }
            }
            ImGui::PopStyleColor(2);
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Wipe local profile state, library, and generate a new User ID");
            }

            ImGui::SameLine(0.0F, 8.0F);
            if (ImGui::Button("Config")) {
                sync_ui_buffers_from_controller(state, controller);
                state.settings_feedback.clear();
                state.settings_feedback_error = false;
                state.show_settings_popup = true;
                state.open_config_modal = true;
            }
        }

        ImGui::EndTable();
    }

    ImGui::Spacing();

    // Row 2: Responsive full-width navigation tab bar
    if (ImGui::BeginTable("##nav_tabs", 5, ImGuiTableFlags_SizingStretchSame)) {
        ImGui::TableNextRow();

        ImGui::TableSetColumnIndex(0);
        if (icon_tab_button("tab_seller", "     Seller", state.active_tab == ActiveTab::Seller, icons::draw_store_icon)) {
            state.active_tab = ActiveTab::Seller;
        }
        ImGui::TableSetColumnIndex(1);
        if (icon_tab_button("tab_buyer", "     Buyer", state.active_tab == ActiveTab::Buyer, icons::draw_bag_icon)) {
            state.active_tab = ActiveTab::Buyer;
        }
        ImGui::TableSetColumnIndex(2);
        if (icon_tab_button("tab_ledger", "     Sales & Invoices", state.active_tab == ActiveTab::SalesInvoices, icons::draw_ledger_icon)) {
            state.active_tab = ActiveTab::SalesInvoices;
            std::string err;
            (void)controller.refresh_sales_and_invoices_now(err);
        }
        ImGui::TableSetColumnIndex(3);
        if (icon_tab_button("tab_relay", "     Relay", state.active_tab == ActiveTab::Relay, icons::draw_relay_icon)) {
            state.active_tab = ActiveTab::Relay;
        }
        ImGui::TableSetColumnIndex(4);
        if (icon_tab_button("tab_inspect", "     Inspect", state.active_tab == ActiveTab::Inspector, icons::draw_shield_icon)) {
            state.active_tab = ActiveTab::Inspector;
        }
        ImGui::EndTable();
    }

    ImGui::EndChild();
}

void render_config_modal(DesktopController& controller, UiState& state) {
    if (state.open_config_modal) {
        ImGui::OpenPopup("Node Settings");
        state.open_config_modal = false;
    }

    if (ImGui::BeginPopupModal("Node Settings", &state.show_settings_popup, ImGuiWindowFlags_AlwaysAutoResize)) {
        const DesktopConfig cfg = controller.config();
        const WalletBalanceInfo bal = controller.wallet_balance();

        ImGui::TextColored(ImVec4(0.58F, 0.64F, 0.72F, 1.0F), "Active Profile: %s", cfg.profile_name.c_str());
        if (!cfg.state_file_path.empty()) {
            ImGui::TextColored(ImVec4(0.58F, 0.64F, 0.72F, 1.0F), "State File: %s", cfg.state_file_path.string().c_str());
        }
        ImGui::Separator();

        ImGui::SetNextItemWidth(380.0F);
        ImGui::InputText("Control Plane URL", state.server_url_buf.data(), state.server_url_buf.size());
        ImGui::SetNextItemWidth(380.0F);
        ImGui::InputText("Handle", state.user_handle_buf.data(), state.user_handle_buf.size());
        ImGui::SetNextItemWidth(300.0F);
        ImGui::InputText("User UUID", state.user_id_buf.data(), state.user_id_buf.size());
        ImGui::SameLine();
        if (ImGui::Button("New UUID")) {
            copy_to_buf(state.user_id_buf.data(), state.user_id_buf.size(), DesktopController::generate_uuid_v4());
        }
        ImGui::SetNextItemWidth(380.0F);
        ImGui::InputText("Storage Dir", state.storage_dir_buf.data(), state.storage_dir_buf.size());

        ImGui::Separator();
        ImGui::TextColored(
            ImVec4(0.18F, 0.80F, 0.44F, 1.0F),
            "Wallet Balance: %s",
            format_usd_cents(bal.wallet_balance_cents).c_str());
        ImGui::SetNextItemWidth(380.0F);
        ImGui::InputText("Dev Paddle Secret", state.dev_paddle_secret_buf.data(), state.dev_paddle_secret_buf.size());
        if (ImGui::Button("Dev Top-Up +$20.00")) {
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
            ImGui::PushStyleColor(
                ImGuiCol_Text,
                state.settings_feedback_error ? ImVec4(0.90F, 0.30F, 0.24F, 1.0F) : ImVec4(0.18F, 0.80F, 0.44F, 1.0F));
            ImGui::TextWrapped("%s", state.settings_feedback.c_str());
            ImGui::PopStyleColor();
        }

        ImGui::Separator();
        if (ImGui::Button("Apply & Reconnect", ImVec2(160.0F, 30.0F))) {
            DesktopConfig next_cfg = cfg;
            next_cfg.server_http_url = state.server_url_buf.data();
            next_cfg.user_handle = state.user_handle_buf.data();
            next_cfg.user_id = state.user_id_buf.data();
            next_cfg.storage_dir = state.storage_dir_buf.data();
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
        if (ImGui::Button("Close", ImVec2(90.0F, 30.0F))) {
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
        ImGui::TextColored(ImVec4(0.95F, 0.35F, 0.28F, 1.0F),
                           "Duplicate Pack Registration Blocked");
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
                ImGui::TableNextRow();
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

void render_seller_view(HWND hwnd, DesktopController& controller, UiState& state) {
    const bool is_open = controller.is_store_open();
    const WalletBalanceInfo bal = controller.wallet_balance();
    const std::string store_icon_b64 = controller.store_icon_b64();

    // Responsive Storefront Toggle Banner
    ImGui::BeginChild("##seller_banner", ImVec2(0.0F, 0.0F), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
    if (ImGui::BeginTable("##seller_banner_tbl", 3, ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("info", ImGuiTableColumnFlags_WidthStretch, 1.0F);
        ImGui::TableSetupColumn("icon_btn", ImGuiTableColumnFlags_WidthFixed, 130.0F);
        ImGui::TableSetupColumn("action", ImGuiTableColumnFlags_WidthFixed, 190.0F);
        ImGui::TableNextRow();

        ImGui::TableSetColumnIndex(0);
        {
            const ImTextureID store_tex = state.textures.get_or_load_b64(
                "self_store_icon", store_icon_b64);
            if (store_tex != 0) {
                ImGui::Image(store_tex, ImVec2(38.0F, 38.0F));
            } else {
                ImDrawList* dl = ImGui::GetWindowDrawList();
                const ImVec2 p = ImGui::GetCursorScreenPos();
                icons::draw_status_dot(dl, ImVec2(p.x + 12.0F, p.y + 20.0F), 7.5F, is_open ? kColGreen : kColRed);
                ImGui::Dummy(ImVec2(26.0F, 40.0F));
            }
            ImGui::SameLine();
            ImGui::BeginGroup();
            ImGui::TextColored(
                is_open ? ImVec4(0.18F, 0.80F, 0.44F, 1.0F) : ImVec4(0.90F, 0.30F, 0.24F, 1.0F),
                "%s",
                is_open ? "STORE OPEN  (Live Redis/WS Presence)" : "STORE CLOSED");
            ImGui::TextColored(ImVec4(0.58F, 0.64F, 0.72F, 1.0F),
                               "Creator Payable: %s",
                               format_usd_cents(bal.seller_payable_cents).c_str());
            ImGui::EndGroup();
        }

        ImGui::TableSetColumnIndex(1);
        if (ImGui::Button("Store Icon...", ImVec2(-FLT_MIN, 42.0F))) {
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
            if (ImGui::Button("CLOSE STORE", ImVec2(-FLT_MIN, 42.0F))) {
                std::string err;
                state.seller_feedback_error = !controller.seller_set_store_open(false, err);
                state.seller_feedback = state.seller_feedback_error ? err : "Store closed.";
            }
            ImGui::PopStyleColor(2);
        } else {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.14F, 0.62F, 0.34F, 1.0F));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.18F, 0.75F, 0.42F, 1.0F));
            if (ImGui::Button("OPEN STORE", ImVec2(-FLT_MIN, 42.0F))) {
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

    // Responsive 2-column Seller workspace
    const float body_h = std::max(220.0F, ImGui::GetContentRegionAvail().y);
    if (ImGui::BeginTable("##seller_split", 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_SizingStretchProp, ImVec2(0.0F, body_h))) {
        ImGui::TableSetupColumn("mount_col", ImGuiTableColumnFlags_WidthStretch, 0.52F);
        ImGui::TableSetupColumn("list_col", ImGuiTableColumnFlags_WidthStretch, 0.48F);
        ImGui::TableNextRow();

        // Left: Mount Pack Form
        ImGui::TableSetColumnIndex(0);
        ImGui::BeginChild("##seller_mount", ImVec2(0.0F, body_h - 4.0F), ImGuiChildFlags_Borders);
        ImGui::TextColored(ImVec4(0.58F, 0.64F, 0.72F, 1.0F), "MOUNT PACK FOLDER (MULTI-FILE SCAN)");
        ImGui::Separator();

        const float browse_btn_w = 92.0F;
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

                // Check if folder already has pack_manifest.json and guard against duplicate UIDs.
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
                ImVec4(0.18F, 0.80F, 0.44F, 1.0F),
                "Detected %zu supported media file(s) in folder:",
                state.scanned_folder_preview.size());
            const float preview_h = std::min(90.0F, 24.0F + static_cast<float>(state.scanned_folder_preview.size()) * 19.0F);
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
            ImGui::TextColored(ImVec4(0.96F, 0.62F, 0.04F, 1.0F), "Mandatory Trailer Video (.mp4/.mov/.mkv/.webm)");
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
                ImGui::TextColored(ImVec4(0.90F, 0.30F, 0.24F, 1.0F),
                                   "A trailer file is required before mounting a MOVIE listing.");
            }
        }

        ImGui::Spacing();
        if (ImGui::Button("Mount Pack", ImVec2(std::min(180.0F, ImGui::GetContentRegionAvail().x), 34.0F))) {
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
            ImGui::PushStyleColor(
                ImGuiCol_Text,
                state.seller_feedback_error ? ImVec4(0.90F, 0.30F, 0.24F, 1.0F) : ImVec4(0.18F, 0.80F, 0.44F, 1.0F));
            ImGui::TextWrapped("%s", state.seller_feedback.c_str());
            ImGui::PopStyleColor();
        }
        ImGui::EndChild();

        // Right: Mounted Packs Table
        ImGui::TableSetColumnIndex(1);
        ImGui::BeginChild("##seller_list", ImVec2(0.0F, body_h - 4.0F), ImGuiChildFlags_Borders);
        const auto packs = controller.mounted_packs();
        ImGui::TextColored(ImVec4(0.58F, 0.64F, 0.72F, 1.0F), "MOUNTED PACKS (%zu)", packs.size());
        ImGui::Separator();

        if (packs.empty()) {
            ImGui::TextColored(ImVec4(0.58F, 0.64F, 0.72F, 1.0F), "No packs mounted yet.");
        } else if (ImGui::BeginTable(
                       "##mounted_packs_tbl",
                       4,
                       ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY)) {
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableSetupColumn("Title", ImGuiTableColumnFlags_WidthStretch, 0.34F);
            ImGui::TableSetupColumn("Price", ImGuiTableColumnFlags_WidthFixed, 76.0F);
            ImGui::TableSetupColumn("Files", ImGuiTableColumnFlags_WidthFixed, 56.0F);
            ImGui::TableSetupColumn("Pack UID / Folder", ImGuiTableColumnFlags_WidthStretch, 0.44F);
            ImGui::TableHeadersRow();

            for (const auto& p_item : packs) {
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                const bool item_is_movie = (p_item.media_type == "MOVIE");
                const ImTextureID thumb = state.textures.get_or_load_b64(
                    "mounted_" + p_item.pack_id, p_item.cover_art_b64);
                draw_cover_thumbnail(thumb, 26.0F, item_is_movie);
                ImGui::SameLine();
                ImGui::BeginGroup();
                ImGui::TextWrapped("%s", p_item.title.c_str());
                ImGui::TextColored(
                    item_is_movie ? ImVec4(0.66F, 0.33F, 0.97F, 1.0F) : ImVec4(0.23F, 0.51F, 0.96F, 1.0F),
                    "[%s]",
                    p_item.media_type.c_str());
                ImGui::EndGroup();
                ImGui::TableSetColumnIndex(1);
                ImGui::TextUnformatted(format_usd_cents(p_item.price_cents).c_str());
                ImGui::TableSetColumnIndex(2);
                ImGui::Text("%zu", p_item.media_files.size());
                if (ImGui::IsItemHovered() && !p_item.media_files.empty()) {
                    ImGui::BeginTooltip();
                    for (const auto& mf : p_item.media_files) {
                        ImGui::Text("%s (%s)", mf.relative_path.c_str(), format_bytes_human(mf.size_bytes).c_str());
                    }
                    ImGui::EndTooltip();
                }
                ImGui::TableSetColumnIndex(3);
                ImGui::TextColored(ImVec4(0.58F, 0.64F, 0.72F, 1.0F), "%s", short_uuid(p_item.pack_id).c_str());
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("UID: %s\nFolder: %s", p_item.pack_id.c_str(), p_item.folder_path.string().c_str());
                }
                ImGui::TextWrapped("%s", p_item.folder_path.filename().string().c_str());
            }
            ImGui::EndTable();
        }
        ImGui::EndChild();

        ImGui::EndTable();
    }
}

void render_buyer_view(DesktopController& controller, UiState& state) {
    const float player_h = 90.0F;
    const VideoPlaybackStatus v_st = controller.video_player().status();
    const bool show_video_pane = state.video_pane_open && v_st.loaded;
    const float video_pane_h = show_video_pane ? 250.0F : 0.0F;
    const float body_h = std::max(160.0F, ImGui::GetContentRegionAvail().y - player_h - video_pane_h - (show_video_pane ? 16.0F : 8.0F));

    if (ImGui::BeginTable("##buyer_split", 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_SizingStretchProp, ImVec2(0.0F, body_h))) {
        ImGui::TableSetupColumn("stores_col", ImGuiTableColumnFlags_WidthStretch, 0.58F);
        ImGui::TableSetupColumn("lib_col", ImGuiTableColumnFlags_WidthStretch, 0.42F);
        ImGui::TableNextRow();

        // Left: Live Online Stores Directory + Category Tabs + Search + Pull Progress
        ImGui::TableSetColumnIndex(0);
        ImGui::BeginChild("##buyer_stores", ImVec2(0.0F, body_h - 4.0F), ImGuiChildFlags_Borders);
        if (ImGui::BeginTable("##buyer_hdr", 2, ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn("title", ImGuiTableColumnFlags_WidthStretch, 1.0F);
            ImGui::TableSetupColumn("btn", ImGuiTableColumnFlags_WidthFixed, 84.0F);
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(ImVec4(0.58F, 0.64F, 0.72F, 1.0F), "LIVE ONLINE STORES");
            ImGui::TableSetColumnIndex(1);
            if (ImGui::Button("Refresh", ImVec2(-FLT_MIN, 24.0F))) {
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

        // Category Filter Tabs (All / Music / Movies) & Live Search Bar
        {
            auto cat_btn = [&](const char* label, BuyerMediaFilter val) {
                const bool active = (state.buyer_filter == val);
                if (active) {
                    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.20F, 0.45F, 0.85F, 1.0F));
                } else {
                    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.14F, 0.16F, 0.21F, 1.0F));
                }
                if (ImGui::Button(label, ImVec2(72.0F, 26.0F))) {
                    state.buyer_filter = val;
                }
                ImGui::PopStyleColor();
            };

            cat_btn("All", BuyerMediaFilter::All);
            ImGui::SameLine(0.0F, 6.0F);
            cat_btn("Music", BuyerMediaFilter::Music);
            ImGui::SameLine(0.0F, 6.0F);
            cat_btn("Movies", BuyerMediaFilter::Movies);
            ImGui::SameLine(0.0F, 12.0F);
            const float clear_w = 54.0F;
            const float avail_search = std::max(80.0F, ImGui::GetContentRegionAvail().x - clear_w - 6.0F);
            ImGui::SetNextItemWidth(avail_search);
            ImGui::InputTextWithHint(
                "##buyer_search",
                "Search title, creator, or type...",
                state.buyer_search_buf.data(),
                state.buyer_search_buf.size());
            ImGui::SameLine(0.0F, 6.0F);
            if (ImGui::Button("Clear", ImVec2(clear_w, 26.0F))) {
                state.buyer_search_buf[0] = '\0';
            }
        }
        ImGui::Separator();

        const PullProgressState pull = controller.pull_progress();
        if (pull.active || pull.succeeded || pull.failed) {
            ImGui::BeginChild("##pull_progress", ImVec2(0.0F, 0.0F), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
            const float frac = (pull.chunks_total > 0U)
                ? static_cast<float>(pull.chunks_done) / static_cast<float>(pull.chunks_total)
                : (pull.succeeded ? 1.0F : 0.0F);
            char overlay[64]{};
            std::snprintf(overlay, sizeof(overlay), "%u / %u chunks", pull.chunks_done, pull.chunks_total);
            ImGui::ProgressBar(frac, ImVec2(-FLT_MIN, 20.0F), overlay);
            ImGui::PushStyleColor(
                ImGuiCol_Text,
                pull.failed ? ImVec4(0.90F, 0.30F, 0.24F, 1.0F) : ImVec4(0.75F, 0.82F, 0.90F, 1.0F));
            ImGui::TextWrapped("%s", pull.status_message.c_str());
            ImGui::PopStyleColor();
            ImGui::EndChild();
            ImGui::Spacing();
        }

        const std::string_view search_sv(state.buyer_search_buf.data());
        const bool filtering = (state.buyer_filter != BuyerMediaFilter::All) || !search_sv.empty();
        const auto stores = controller.online_stores();
        int visible_store_count = 0;

        if (stores.empty()) {
            ImGui::TextColored(ImVec4(0.58F, 0.64F, 0.72F, 1.0F), "No stores currently online.");
        } else {
            for (const auto& st : stores) {
                std::vector<const OnlinePackEntry*> matching_packs;
                matching_packs.reserve(st.packs.size());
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
                    matching_packs.push_back(&pk);
                }

                if (filtering && matching_packs.empty()) {
                    continue;
                }
                ++visible_store_count;

                ImGui::PushID(st.store_id.c_str());
                ImGui::BeginChild("##store_card", ImVec2(0.0F, 0.0F), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
                const ImTextureID store_icon_tex = state.textures.get_or_load_b64(
                    "store_" + st.store_id, st.store_icon_b64);
                if (store_icon_tex != 0) {
                    ImGui::Image(store_icon_tex, ImVec2(24.0F, 24.0F));
                } else {
                    ImDrawList* dl = ImGui::GetWindowDrawList();
                    const ImVec2 p = ImGui::GetCursorScreenPos();
                    icons::draw_store_icon(dl, ImVec2(p.x + 2.0F, p.y + 2.0F), 20.0F, kColGreen);
                    ImGui::Dummy(ImVec2(24.0F, 24.0F));
                }
                ImGui::SameLine();
                ImGui::AlignTextToFramePadding();
                const std::string store_label = !st.store_name.empty()
                    ? st.store_name
                    : ("Store " + short_uuid(st.store_id));
                const std::string rep_tag = st.reputation_tag.empty() ? std::string("New Seller") : st.reputation_tag;
                ImGui::Text("OPEN  |  %s", store_label.c_str());
                ImGui::SameLine();
                ImGui::TextColored(reputation_tag_color(rep_tag), "[%s]", rep_tag.c_str());
                ImGui::SameLine();
                if (st.rating_count > 0) {
                    ImGui::TextColored(
                        ImVec4(0.96F, 0.76F, 0.22F, 1.0F),
                        "%.1f/5 (%d)",
                        st.avg_rating,
                        st.rating_count);
                } else {
                    ImGui::TextColored(ImVec4(0.58F, 0.64F, 0.72F, 1.0F), "No ratings");
                }

                if (matching_packs.empty()) {
                    ImGui::TextColored(ImVec4(0.58F, 0.64F, 0.72F, 1.0F), "  Store online (no packs mounted)");
                } else if (ImGui::BeginTable("##store_packs", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
                    ImGui::TableSetupColumn("Pack", ImGuiTableColumnFlags_WidthStretch, 0.52F);
                    ImGui::TableSetupColumn("Files", ImGuiTableColumnFlags_WidthFixed, 60.0F);
                    ImGui::TableSetupColumn("Price", ImGuiTableColumnFlags_WidthFixed, 72.0F);
                    ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthFixed, 174.0F);
                    for (const OnlinePackEntry* pk_ptr : matching_packs) {
                        const auto& pk = *pk_ptr;
                        const bool is_movie = (pk.media_type == "MOVIE");
                        ImGui::PushID(pk.pack_id.c_str());
                        ImGui::TableNextRow();
                        ImGui::TableSetColumnIndex(0);
                        const ImTextureID cover_tex = state.textures.get_or_load_b64(
                            "pack_" + pk.pack_id, pk.cover_art_b64);
                        draw_cover_thumbnail(cover_tex, 36.0F, is_movie);
                        ImGui::SameLine();
                        ImGui::BeginGroup();
                        ImGui::TextWrapped("%s", pk.title.c_str());
                        ImGui::TextColored(
                            is_movie ? ImVec4(0.66F, 0.33F, 0.97F, 1.0F) : ImVec4(0.23F, 0.51F, 0.96F, 1.0F),
                            "[%s]",
                            pk.media_type.c_str());
                        if (!pk.artist.empty()) {
                            ImGui::SameLine();
                            ImGui::TextColored(ImVec4(0.58F, 0.64F, 0.72F, 1.0F), "by %s", pk.artist.c_str());
                        }
                        ImGui::EndGroup();

                        ImGui::TableSetColumnIndex(1);
                        ImGui::AlignTextToFramePadding();
                        ImGui::Text("%u file%s", pk.file_count, pk.file_count == 1U ? "" : "s");
                        ImGui::TableSetColumnIndex(2);
                        ImGui::AlignTextToFramePadding();
                        ImGui::TextUnformatted(format_usd_cents(pk.price_cents).c_str());
                        ImGui::TableSetColumnIndex(3);
                        ImGui::BeginDisabled(pull.active);
                        if (is_movie && !pk.trailer_pack_id.empty()) {
                            if (ImGui::Button("Trailer", ImVec2(66.0F, 26.0F))) {
                                std::string err;
                                state.buyer_feedback_error = !controller.start_trailer_pull(
                                    st.seller_id, pk.trailer_pack_id, pk.title + " (Trailer)", err);
                                if (state.buyer_feedback_error) {
                                    state.buyer_feedback = err;
                                } else {
                                    state.buyer_feedback.clear();
                                }
                            }
                            if (ImGui::IsItemHovered()) {
                                ImGui::SetTooltip("1st trailer pull is FREE; re-downloads cost $0.10");
                            }
                            ImGui::SameLine(0.0F, 4.0F);
                        }
                        if (ImGui::Button("Buy & Pull", ImVec2(-FLT_MIN, 26.0F))) {
                            std::string err;
                            state.buyer_feedback_error = !controller.start_buy_and_pull(
                                st.seller_id, pk.pack_id, pk.price_cents, err, pk.title);
                            if (state.buyer_feedback_error) {
                                state.buyer_feedback = err;
                            } else {
                                state.buyer_feedback.clear();
                            }
                        }
                        ImGui::EndDisabled();
                        ImGui::PopID();
                    }
                    ImGui::EndTable();
                }
                ImGui::EndChild();
                ImGui::PopID();
                ImGui::Spacing();
            }
            if (visible_store_count == 0) {
                ImGui::TextColored(ImVec4(0.58F, 0.64F, 0.72F, 1.0F),
                                   "No packs match the active category or search filter.");
            }
        }

        if (!state.buyer_feedback.empty()) {
            ImGui::PushStyleColor(
                ImGuiCol_Text,
                state.buyer_feedback_error ? ImVec4(0.90F, 0.30F, 0.24F, 1.0F) : ImVec4(0.18F, 0.80F, 0.44F, 1.0F));
            ImGui::TextWrapped("%s", state.buyer_feedback.c_str());
            ImGui::PopStyleColor();
        }
        ImGui::EndChild();

        // Right: Local Library
        ImGui::TableSetColumnIndex(1);
        ImGui::BeginChild("##buyer_library", ImVec2(0.0F, body_h - 4.0F), ImGuiChildFlags_Borders);
        if (ImGui::BeginTable("##lib_hdr", 2, ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn("title", ImGuiTableColumnFlags_WidthStretch, 1.0F);
            ImGui::TableSetupColumn("btn", ImGuiTableColumnFlags_WidthFixed, 76.0F);
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(ImVec4(0.58F, 0.64F, 0.72F, 1.0F), "LOCAL LIBRARY");
            ImGui::TableSetColumnIndex(1);
            if (ImGui::Button("Scan", ImVec2(-FLT_MIN, 24.0F))) {
                controller.rescan_library();
            }
            ImGui::EndTable();
        }
        ImGui::Separator();

        const auto tracks = controller.library_tracks();
        const auto buyer_inv = controller.buyer_invoices();
        if (tracks.empty()) {
            ImGui::TextColored(ImVec4(0.58F, 0.64F, 0.72F, 1.0F), "No pulled packs in library yet.");
        } else if (ImGui::BeginTable(
                       "##lib_tbl",
                       4,
                       ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY)) {
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthFixed, 54.0F);
            ImGui::TableSetupColumn("Media", ImGuiTableColumnFlags_WidthStretch, 0.68F);
            ImGui::TableSetupColumn("Size", ImGuiTableColumnFlags_WidthFixed, 76.0F);
            ImGui::TableSetupColumn("Trust", ImGuiTableColumnFlags_WidthFixed, 108.0F);
            ImGui::TableHeadersRow();
            const auto current_audio_path = controller.audio_player().status().current_path;
            const auto current_video_path = v_st.current_path;
            for (const auto& tr : tracks) {
                ImGui::PushID(tr.full_path.string().c_str());
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                ImGui::TextColored(
                    tr.is_video ? ImVec4(0.66F, 0.33F, 0.97F, 1.0F) : ImVec4(0.23F, 0.51F, 0.96F, 1.0F),
                    "%s",
                    tr.is_video ? "VIDEO" : "AUDIO");
                ImGui::TableSetColumnIndex(1);
                const bool is_selected = tr.is_video
                    ? (current_video_path == tr.full_path)
                    : (current_audio_path == tr.full_path);
                if (ImGui::Selectable(tr.file_name.c_str(), is_selected)) {
                    std::string err;
                    if (tr.is_video) {
                        controller.audio_player().stop();
                        if (controller.video_player().load_file(tr.full_path, err)) {
                            state.video_frame_serial = 0;
                            state.video_pane_open = true;
                            (void)controller.video_player().play();
                            state.buyer_feedback.clear();
                        } else {
                            state.buyer_feedback_error = true;
                            state.buyer_feedback = err;
                        }
                    } else {
                        controller.video_player().pause();
                        if (controller.audio_player().load_file(tr.full_path, err)) {
                            (void)controller.audio_player().play();
                            state.buyer_feedback.clear();
                        } else {
                            state.buyer_feedback_error = true;
                            state.buyer_feedback = err;
                        }
                    }
                }
                ImGui::TableSetColumnIndex(2);
                ImGui::TextUnformatted(format_bytes_human(tr.size_bytes).c_str());
                ImGui::TableSetColumnIndex(3);
                const BuyerInvoiceEntry* matched_inv = nullptr;
                for (const auto& inv : buyer_inv.invoices) {
                    if (inv.pack_id == tr.pack_id && inv.event_type == "PACK_PURCHASE") {
                        matched_inv = &inv;
                        break;
                    }
                }
                if (matched_inv != nullptr) {
                    if (ImGui::SmallButton("Rate")) {
                        open_rate_modal(
                            state,
                            matched_inv->receipt_id,
                            matched_inv->pack_title.empty() ? tr.file_name : matched_inv->pack_title);
                    }
                    ImGui::SameLine(0.0F, 4.0F);
                    if (ImGui::SmallButton("Report")) {
                        open_report_modal(
                            state,
                            matched_inv->seller_id,
                            matched_inv->pack_id,
                            matched_inv->receipt_id,
                            matched_inv->pack_title.empty() ? tr.file_name : matched_inv->pack_title);
                    }
                } else {
                    ImGui::TextColored(ImVec4(0.58F, 0.64F, 0.72F, 1.0F), "-");
                }
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
        ImGui::EndChild();

        ImGui::EndTable();
    }

    // Embedded FFmpeg + DX11 Video Player Pane
    if (show_video_pane) {
        if (controller.video_player().fetch_latest_frame_rgba(
                state.video_frame_serial,
                state.video_rgba_scratch,
                state.video_tex_w,
                state.video_tex_h)) {
            (void)state.textures.update_video_frame(
                state.video_rgba_scratch, state.video_tex_w, state.video_tex_h);
        }

        ImGui::BeginChild("##video_pane", ImVec2(0.0F, video_pane_h), ImGuiChildFlags_Borders);
        if (ImGui::BeginTable("##vid_hdr", 2, ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn("title", ImGuiTableColumnFlags_WidthStretch, 1.0F);
            ImGui::TableSetupColumn("close", ImGuiTableColumnFlags_WidthFixed, 72.0F);
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::TextColored(ImVec4(0.66F, 0.33F, 0.97F, 1.0F),
                               "VIDEO PLAYER  |  %s (%dx%d)",
                               v_st.current_file_name.c_str(),
                               v_st.width,
                               v_st.height);
            ImGui::TableSetColumnIndex(1);
            if (ImGui::Button("Close", ImVec2(-FLT_MIN, 22.0F))) {
                controller.video_player().unload();
                state.video_pane_open = false;
            }
            ImGui::EndTable();
        }

        if (ImGui::BeginTable("##vid_body", 2, ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn("frame", ImGuiTableColumnFlags_WidthFixed, 320.0F);
            ImGui::TableSetupColumn("ctrl", ImGuiTableColumnFlags_WidthStretch, 1.0F);
            ImGui::TableNextRow();

            ImGui::TableSetColumnIndex(0);
            const ImTextureID vid_tex = state.textures.current_video_texture();
            const float box_w = 310.0F;
            const float box_h = 180.0F;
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

            ImGui::TableSetColumnIndex(1);
            if (icon_transport_button("v_play", icons::draw_play_triangle, v_st.playing ? kColGreen : kColWhite)) {
                (void)controller.video_player().play();
            }
            ImGui::SameLine(0.0F, 6.0F);
            if (icon_transport_button("v_pause", icons::draw_pause_bars, v_st.paused ? kColAmber : kColWhite)) {
                controller.video_player().pause();
            }
            ImGui::SameLine(0.0F, 6.0F);
            if (icon_transport_button("v_stop", icons::draw_stop_square, kColWhite)) {
                controller.video_player().stop();
            }
            ImGui::SameLine(0.0F, 12.0F);
            ImGui::AlignTextToFramePadding();
            ImGui::Text("%s / %s",
                        format_mm_ss(static_cast<float>(v_st.position_seconds)).c_str(),
                        format_mm_ss(static_cast<float>(v_st.duration_seconds)).c_str());

            ImGui::Spacing();
            float seek_pos = static_cast<float>(v_st.position_seconds);
            const float max_dur = std::max(0.1F, static_cast<float>(v_st.duration_seconds));
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::SliderFloat("##v_seek", &seek_pos, 0.0F, max_dur, "Seek %.1fs")) {
                (void)controller.video_player().seek(static_cast<double>(seek_pos));
            }

            float v_vol = v_st.volume;
            ImGui::SetNextItemWidth(200.0F);
            if (ImGui::SliderFloat("##v_vol", &v_vol, 0.0F, 1.0F, "Vol %.2f")) {
                controller.video_player().set_volume(v_vol);
            }
            ImGui::EndTable();
        }
        ImGui::EndChild();
        ImGui::Spacing();
    }

    // Bottom: Responsive miniaudio Player Bar
    ImGui::BeginChild("##player_bar", ImVec2(0.0F, player_h), ImGuiChildFlags_Borders);
    const PlaybackStatus pb = controller.audio_player().status();

    if (ImGui::BeginTable("##player_top", 2, ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("track", ImGuiTableColumnFlags_WidthStretch, 1.0F);
        ImGui::TableSetupColumn("time", ImGuiTableColumnFlags_WidthFixed, 110.0F);
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        ImGui::TextUnformatted(pb.loaded ? pb.current_file_name.c_str() : "No track loaded");
        ImGui::TableSetColumnIndex(1);
        ImGui::Text("%s / %s", format_mm_ss(pb.cursor_seconds).c_str(), format_mm_ss(pb.length_seconds).c_str());
        ImGui::EndTable();
    }

    if (ImGui::BeginTable("##player_controls", 3, ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("transport", ImGuiTableColumnFlags_WidthFixed, 128.0F);
        ImGui::TableSetupColumn("progress", ImGuiTableColumnFlags_WidthStretch, 1.0F);
        ImGui::TableSetupColumn("vol", ImGuiTableColumnFlags_WidthFixed, 150.0F);
        ImGui::TableNextRow();

        ImGui::TableSetColumnIndex(0);
        if (icon_transport_button("btn_play", icons::draw_play_triangle, pb.playing ? kColGreen : kColWhite)) {
            (void)controller.audio_player().play();
        }
        ImGui::SameLine(0.0F, 6.0F);
        if (icon_transport_button("btn_pause", icons::draw_pause_bars, pb.paused ? kColAmber : kColWhite)) {
            controller.audio_player().pause();
        }
        ImGui::SameLine(0.0F, 6.0F);
        if (icon_transport_button("btn_stop", icons::draw_stop_square, kColWhite)) {
            controller.audio_player().stop();
        }

        ImGui::TableSetColumnIndex(1);
        const float track_frac = (pb.length_seconds > 0.01F)
            ? std::clamp(pb.cursor_seconds / pb.length_seconds, 0.0F, 1.0F)
            : 0.0F;
        ImGui::ProgressBar(track_frac, ImVec2(-FLT_MIN, 24.0F), "");

        ImGui::TableSetColumnIndex(2);
        float vol = pb.volume;
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::SliderFloat("##vol", &vol, 0.0F, 1.0F, "Vol %.2f")) {
            controller.audio_player().set_volume(vol);
        }

        ImGui::EndTable();
    }
    ImGui::EndChild();
}

void render_sales_invoices_view(HWND hwnd, DesktopController& controller, UiState& state) {
    const SellerSalesApiResponse sales = controller.seller_sales();
    const BuyerInvoicesApiResponse invoices = controller.buyer_invoices();
    const PullProgressState pull = controller.pull_progress();

    ImGui::BeginChild("##ledger_header", ImVec2(0.0F, 0.0F), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
    if (ImGui::BeginTable("##ledger_hdr_tbl", 2, ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("summary", ImGuiTableColumnFlags_WidthStretch, 1.0F);
        ImGui::TableSetupColumn("actions", ImGuiTableColumnFlags_WidthFixed, 230.0F);
        ImGui::TableNextRow();

        ImGui::TableSetColumnIndex(0);
        ImGui::TextColored(ImVec4(0.23F, 0.51F, 0.96F, 1.0F), "SALES & INVOICES LEDGER");
        ImGui::TextColored(
            ImVec4(0.58F, 0.64F, 0.72F, 1.0F),
            "Seller Gross: %s (Payable 85%%: %s)  |  Buyer Spent: %s",
            format_usd_cents(sales.total_gross_cents).c_str(),
            format_usd_cents(sales.total_seller_payable_cents).c_str(),
            format_usd_cents(invoices.total_spent_cents).c_str());

        ImGui::TableSetColumnIndex(1);
        if (ImGui::Button("Refresh", ImVec2(96.0F, 30.0F))) {
            std::string err;
            state.ledger_feedback_error = !controller.refresh_sales_and_invoices_now(err);
            state.ledger_feedback = state.ledger_feedback_error ? err : "Sales & invoices refreshed.";
        }
        ImGui::SameLine();
        if (ImGui::Button("Export CSV", ImVec2(120.0F, 30.0F))) {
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
        ImGui::PushStyleColor(
            ImGuiCol_Text,
            state.ledger_feedback_error ? ImVec4(0.90F, 0.30F, 0.24F, 1.0F) : ImVec4(0.18F, 0.80F, 0.44F, 1.0F));
        ImGui::TextWrapped("%s", state.ledger_feedback.c_str());
        ImGui::PopStyleColor();
    }
    ImGui::EndChild();

    ImGui::Spacing();

    const float avail_y = std::max(240.0F, ImGui::GetContentRegionAvail().y);
    const float half_y = std::max(115.0F, (avail_y - 10.0F) * 0.50F);

    // Top Panel: Seller Sales & Re-download Fee History
    ImGui::BeginChild("##seller_sales_panel", ImVec2(0.0F, half_y), ImGuiChildFlags_Borders);
    ImGui::TextColored(ImVec4(0.18F, 0.80F, 0.44F, 1.0F), "SELLER SALES & RE-DOWNLOAD FEES (%zu)", sales.sales.size());
    ImGui::Separator();

    if (sales.sales.empty()) {
        ImGui::TextColored(ImVec4(0.58F, 0.64F, 0.72F, 1.0F), "No sales recorded for this User ID yet.");
    } else if (ImGui::BeginTable(
                   "##seller_sales_tbl",
                   8,
                   ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY)) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Date (UTC)", ImGuiTableColumnFlags_WidthFixed, 155.0F);
        ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthFixed, 120.0F);
        ImGui::TableSetupColumn("Pack", ImGuiTableColumnFlags_WidthStretch, 0.32F);
        ImGui::TableSetupColumn("Buyer", ImGuiTableColumnFlags_WidthStretch, 0.22F);
        ImGui::TableSetupColumn("Gross", ImGuiTableColumnFlags_WidthFixed, 76.0F);
        ImGui::TableSetupColumn("Payable 85%", ImGuiTableColumnFlags_WidthFixed, 86.0F);
        ImGui::TableSetupColumn("Fee 15%", ImGuiTableColumnFlags_WidthFixed, 74.0F);
        ImGui::TableSetupColumn("DL #", ImGuiTableColumnFlags_WidthFixed, 48.0F);
        ImGui::TableHeadersRow();

        for (const auto& s : sales.sales) {
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::TextUnformatted(s.created_at_utc.c_str());
            ImGui::TableSetColumnIndex(1);
            ImGui::TextColored(
                s.event_type == "REDOWNLOAD_FEE" ? ImVec4(0.96F, 0.62F, 0.04F, 1.0F) : ImVec4(0.18F, 0.80F, 0.44F, 1.0F),
                "%s",
                s.event_type.c_str());
            ImGui::TableSetColumnIndex(2);
            ImGui::TextUnformatted(s.pack_title.empty() ? short_uuid(s.pack_id).c_str() : s.pack_title.c_str());
            ImGui::TableSetColumnIndex(3);
            ImGui::TextUnformatted(short_uuid(s.buyer_id).c_str());
            ImGui::TableSetColumnIndex(4);
            ImGui::TextUnformatted(format_usd_cents(s.gross_amount_cents).c_str());
            ImGui::TableSetColumnIndex(5);
            ImGui::TextColored(ImVec4(0.18F, 0.80F, 0.44F, 1.0F), "%s", format_usd_cents(s.seller_payable_cents).c_str());
            ImGui::TableSetColumnIndex(6);
            ImGui::TextUnformatted(format_usd_cents(s.platform_fee_cents).c_str());
            ImGui::TableSetColumnIndex(7);
            ImGui::Text("%d", s.download_count);
        }
        ImGui::EndTable();
    }
    ImGui::EndChild();

    ImGui::Spacing();

    // Bottom Panel: Buyer Purchase & Re-download Invoices
    ImGui::BeginChild("##buyer_invoices_panel", ImVec2(0.0F, 0.0F), ImGuiChildFlags_Borders);
    ImGui::TextColored(ImVec4(0.23F, 0.51F, 0.96F, 1.0F), "BUYER PURCHASE & RE-DOWNLOAD INVOICES (%zu)", invoices.invoices.size());
    ImGui::Separator();

    if (invoices.invoices.empty()) {
        ImGui::TextColored(ImVec4(0.58F, 0.64F, 0.72F, 1.0F), "No purchases recorded for this User ID yet.");
    } else if (ImGui::BeginTable(
                   "##buyer_invoices_tbl",
                   8,
                   ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY)) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Date (UTC)", ImGuiTableColumnFlags_WidthFixed, 155.0F);
        ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthFixed, 130.0F);
        ImGui::TableSetupColumn("Pack", ImGuiTableColumnFlags_WidthStretch, 0.30F);
        ImGui::TableSetupColumn("Seller", ImGuiTableColumnFlags_WidthStretch, 0.20F);
        ImGui::TableSetupColumn("Amount", ImGuiTableColumnFlags_WidthFixed, 76.0F);
        ImGui::TableSetupColumn("Downloads", ImGuiTableColumnFlags_WidthFixed, 72.0F);
        ImGui::TableSetupColumn("Free Left", ImGuiTableColumnFlags_WidthFixed, 68.0F);
        ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthFixed, 236.0F);
        ImGui::TableHeadersRow();

        for (std::size_t idx = 0; idx < invoices.invoices.size(); ++idx) {
            const auto& inv = invoices.invoices[idx];
            ImGui::PushID(static_cast<int>(idx));
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::TextUnformatted(inv.created_at_utc.c_str());
            ImGui::TableSetColumnIndex(1);
            ImGui::TextUnformatted(inv.event_type.c_str());
            ImGui::TableSetColumnIndex(2);
            ImGui::TextUnformatted(inv.pack_title.empty() ? short_uuid(inv.pack_id).c_str() : inv.pack_title.c_str());
            ImGui::TableSetColumnIndex(3);
            ImGui::TextUnformatted(short_uuid(inv.seller_id).c_str());
            ImGui::TableSetColumnIndex(4);
            ImGui::TextUnformatted(format_usd_cents(inv.amount_cents).c_str());
            ImGui::TableSetColumnIndex(5);
            ImGui::Text("%d", inv.download_count);
            ImGui::TableSetColumnIndex(6);
            ImGui::Text("%d", inv.remaining_free_downloads);
            ImGui::TableSetColumnIndex(7);
            if (inv.event_type == "PACK_PURCHASE") {
                ImGui::BeginDisabled(pull.active);
                const char* btn_label = (inv.remaining_free_downloads > 0) ? "Re-download (Free)" : "Re-download (10%)";
                if (ImGui::SmallButton(btn_label)) {
                    std::string err;
                    state.ledger_feedback_error = !controller.start_redownload_and_pull(inv.pack_id, err);
                    state.ledger_feedback = state.ledger_feedback_error
                        ? err
                        : ("Started re-download for " + (inv.pack_title.empty() ? short_uuid(inv.pack_id) : inv.pack_title));
                }
                ImGui::EndDisabled();
                ImGui::SameLine(0.0F, 4.0F);
                if (ImGui::SmallButton("Rate")) {
                    open_rate_modal(
                        state,
                        inv.receipt_id,
                        inv.pack_title.empty() ? short_uuid(inv.pack_id) : inv.pack_title);
                }
                ImGui::SameLine(0.0F, 4.0F);
                if (ImGui::SmallButton("Report")) {
                    open_report_modal(
                        state,
                        inv.seller_id,
                        inv.pack_id,
                        inv.receipt_id,
                        inv.pack_title.empty() ? short_uuid(inv.pack_id) : inv.pack_title);
                }
            } else {
                ImGui::TextColored(ImVec4(0.58F, 0.64F, 0.72F, 1.0F), "-");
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
    ImGui::TextColored(ImVec4(0.96F, 0.62F, 0.04F, 1.0F), "OPT-IN RELAY MODE (RETENTION ENGINE)");
    ImGui::TextWrapped("Seed encrypted canonical blobs only (never watermarked audio) and earn 3%% store credit.");
    ImGui::Separator();
    ImGui::Spacing();

    const float slider_w = std::clamp(ImGui::GetContentRegionAvail().x * 0.55F, 160.0F, 420.0F);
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

    if (ImGui::Button("Apply Relay Settings", ImVec2(190.0F, 34.0F)) || changed) {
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
    ImGui::Text("Cached Canonical Blobs: %zu (%llu MiB)",
                rs.cached_blobs,
                static_cast<unsigned long long>(rs.cached_bytes / (1024ULL * 1024ULL)));
    ImGui::TextColored(ImVec4(0.18F, 0.80F, 0.44F, 1.0F),
                       "Live Relay Earnings: %s",
                       format_usd_cents(bal.relay_earnings_cents).c_str());

    if (!state.relay_feedback.empty()) {
        ImGui::Spacing();
        ImGui::PushStyleColor(
            ImGuiCol_Text,
            state.relay_feedback_error ? ImVec4(0.90F, 0.30F, 0.24F, 1.0F) : ImVec4(0.18F, 0.80F, 0.44F, 1.0F));
        ImGui::TextWrapped("%s", state.relay_feedback.c_str());
        ImGui::PopStyleColor();
    }
    ImGui::EndChild();
}

void render_inspector_view(HWND hwnd, DesktopController& controller, UiState& state) {
    ImGui::BeginChild("##inspector_panel", ImVec2(0.0F, 0.0F), ImGuiChildFlags_Borders);
    ImGui::TextColored(ImVec4(0.23F, 0.51F, 0.96F, 1.0F), "WATERMARK PROVENANCE INSPECTOR");
    ImGui::TextWrapped("Verify any local .wav file for an embedded 128-bit ReceiptID watermark.");
    ImGui::Separator();
    ImGui::Spacing();

    const float browse_w = 130.0F;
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

    if (ImGui::Button("Verify Watermark", ImVec2(170.0F, 34.0F))) {
        state.last_watermark = controller.verify_watermark(std::filesystem::path(state.inspect_wav_buf.data()));
    }

    ImGui::Spacing();
    if (state.last_watermark.checked) {
        ImGui::BeginChild("##wm_result", ImVec2(0.0F, 0.0F), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
        if (state.last_watermark.verified) {
            ImGui::TextColored(ImVec4(0.18F, 0.80F, 0.44F, 1.0F), "VERIFIED PROVENANCE");
            ImGui::Text("Embedded ReceiptID: %s", state.last_watermark.receipt_id.c_str());
            if (ImGui::Button("Copy ReceiptID")) {
                ImGui::SetClipboardText(state.last_watermark.receipt_id.c_str());
            }
        } else {
            ImGui::TextColored(ImVec4(0.90F, 0.30F, 0.24F, 1.0F), "Unverified / No Watermark");
            ImGui::TextWrapped("%s", state.last_watermark.file_path.c_str());
        }
        ImGui::EndChild();
    }

    ImGui::EndChild();
}

void render_toasts(DesktopController& controller) {
    const auto toasts = controller.active_toasts();
    if (toasts.empty()) {
        return;
    }

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const auto now = std::chrono::steady_clock::now();
    constexpr float kToastWidth = 340.0F;
    constexpr float kPad = 16.0F;
    float y_offset = vp->Pos.y + vp->Size.y - kPad;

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

        const bool is_admin_msg = (toast.event_type == "admin_message");
        const bool is_purchase = (toast.event_type == "purchase_confirmed");
        const ImVec4 accent = is_admin_msg
            ? ImVec4(0.96F, 0.62F, 0.04F, alpha)
            : (is_purchase ? ImVec4(0.18F, 0.80F, 0.44F, alpha) : ImVec4(0.23F, 0.51F, 0.96F, alpha));

        ImGui::SetNextWindowPos(
            ImVec2(vp->Pos.x + vp->Size.x - kPad, y_offset),
            ImGuiCond_Always,
            ImVec2(1.0F, 1.0F));
        ImGui::SetNextWindowSizeConstraints(ImVec2(kToastWidth, 0.0F), ImVec2(kToastWidth, 160.0F));
        ImGui::SetNextWindowBgAlpha(alpha * 0.95F);

        ImGui::PushStyleColor(ImGuiCol_Border, accent);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 6.0F);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.5F);

        char win_name[48]{};
        std::snprintf(win_name, sizeof(win_name), "##toast_%llu", static_cast<unsigned long long>(toast.id));
        if (ImGui::Begin(win_name, nullptr, kToastFlags)) {
            if (ImGui::BeginTable("##t_hdr", 2, ImGuiTableFlags_SizingStretchProp)) {
                ImGui::TableSetupColumn("t", ImGuiTableColumnFlags_WidthStretch, 1.0F);
                ImGui::TableSetupColumn("x", ImGuiTableColumnFlags_WidthFixed, 22.0F);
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

void apply_kaarbit_dark_theme() {
    ImGui::StyleColorsDark();
    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowRounding = 0.0F;
    style.ChildRounding = 6.0F;
    style.FrameRounding = 5.0F;
    style.GrabRounding = 4.0F;
    style.WindowPadding = ImVec2(12.0F, 12.0F);
    style.FramePadding = ImVec2(10.0F, 6.0F);
    style.ItemSpacing = ImVec2(10.0F, 8.0F);

    ImVec4* colors = style.Colors;
    colors[ImGuiCol_WindowBg] = ImVec4(0.07F, 0.08F, 0.11F, 1.0F);
    colors[ImGuiCol_ChildBg] = ImVec4(0.10F, 0.11F, 0.15F, 1.0F);
    colors[ImGuiCol_Border] = ImVec4(0.20F, 0.23F, 0.30F, 0.85F);
    colors[ImGuiCol_FrameBg] = ImVec4(0.14F, 0.16F, 0.21F, 1.0F);
    colors[ImGuiCol_FrameBgHovered] = ImVec4(0.19F, 0.22F, 0.29F, 1.0F);
    colors[ImGuiCol_Button] = ImVec4(0.20F, 0.38F, 0.70F, 1.0F);
    colors[ImGuiCol_ButtonHovered] = ImVec4(0.26F, 0.46F, 0.82F, 1.0F);
    colors[ImGuiCol_ButtonActive] = ImVec4(0.16F, 0.32F, 0.60F, 1.0F);
    colors[ImGuiCol_Text] = ImVec4(0.95F, 0.96F, 0.98F, 1.0F);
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

    ImGui::Begin("##kaarbit_root", nullptr, kRootFlags);
    render_top_bar(controller, state);
    render_config_modal(controller, state);
    render_admin_notice_banners(controller);
    render_duplicate_uid_modal(controller);
    render_rate_and_report_modals(controller, state);
    ImGui::Spacing();

    switch (state.active_tab) {
        case ActiveTab::Seller:
            render_seller_view(hwnd, controller, state);
            break;
        case ActiveTab::Buyer:
            render_buyer_view(controller, state);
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

    ImGui::End();

    // Non-blocking floating toast notifications
    render_toasts(controller);
}

} // namespace desktop::ui
