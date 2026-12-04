#include "ui_shell.hpp"

#include "ui_icons.hpp"
#include "win_dialogs.hpp"

#include <imgui.h>

#include <algorithm>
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
    const bool clicked = ImGui::Button(label, ImVec2(126.0F, 34.0F));
    if (draw_icon) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImU32 icon_col = active ? kColWhite : kColMuted;
        draw_icon(dl, ImVec2(pos.x + 9.0F, pos.y + 8.0F), 18.0F, icon_col);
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

void render_top_bar(DesktopController& controller, UiState& state) {
    const DesktopConfig cfg = controller.config();
    const WalletBalanceInfo bal = controller.wallet_balance();
    const bool connected = controller.is_server_connected();
    const bool store_open = controller.is_store_open();

    ImGui::BeginChild("##top_bar", ImVec2(0.0F, 52.0F), ImGuiChildFlags_Borders);
    ImDrawList* dl = ImGui::GetWindowDrawList();

    // Connection LED + Title
    const ImVec2 led_pos = ImGui::GetCursorScreenPos();
    icons::draw_status_dot(dl, ImVec2(led_pos.x + 10.0F, led_pos.y + 17.0F), 6.0F, connected ? kColGreen : kColRed);
    ImGui::Dummy(ImVec2(22.0F, 34.0F));
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(
        connected ? ImVec4(0.18F, 0.80F, 0.44F, 1.0F) : ImVec4(0.90F, 0.30F, 0.24F, 1.0F),
        "%s",
        connected ? "ONLINE" : "OFFLINE");

    ImGui::SameLine(0.0F, 18.0F);
    if (icon_tab_button("tab_seller", "    Seller", state.active_tab == ActiveTab::Seller, icons::draw_store_icon)) {
        state.active_tab = ActiveTab::Seller;
    }
    ImGui::SameLine(0.0F, 8.0F);
    if (icon_tab_button("tab_buyer", "    Buyer", state.active_tab == ActiveTab::Buyer, icons::draw_bag_icon)) {
        state.active_tab = ActiveTab::Buyer;
    }
    ImGui::SameLine(0.0F, 8.0F);
    if (icon_tab_button("tab_relay", "    Relay", state.active_tab == ActiveTab::Relay, icons::draw_relay_icon)) {
        state.active_tab = ActiveTab::Relay;
    }
    ImGui::SameLine(0.0F, 8.0F);
    if (icon_tab_button("tab_inspect", "    Inspect", state.active_tab == ActiveTab::Inspector, icons::draw_shield_icon)) {
        state.active_tab = ActiveTab::Inspector;
    }

    // Right-aligned status: Role/Handle, Wallet Balance, Settings
    const std::string bal_str = format_usd_cents(bal.wallet_balance_cents);
    const std::string role_tag = store_open ? "SELLER LIVE" : (controller.relay_stats().enabled ? "RELAY" : "BUYER");
    const std::string right_label = cfg.user_handle + " [" + role_tag + "]  |  Wallet: " + bal_str;
    const float text_w = ImGui::CalcTextSize(right_label.c_str()).x;
    const float avail_w = ImGui::GetContentRegionAvail().x;
    const float target_x = ImGui::GetCursorPosX() + std::max(12.0F, avail_w - text_w - 110.0F);
    ImGui::SameLine();
    ImGui::SetCursorPosX(target_x);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted((cfg.user_handle + " [" + role_tag + "]").c_str());

    ImGui::SameLine(0.0F, 12.0F);
    ImGui::TextColored(ImVec4(0.18F, 0.80F, 0.44F, 1.0F), "%s", bal_str.c_str());

    ImGui::SameLine(0.0F, 12.0F);
    if (ImGui::Button("Config", ImVec2(72.0F, 34.0F))) {
        state.show_settings_popup = true;
        ImGui::OpenPopup("Node Settings");
    }

    if (ImGui::BeginPopupModal("Node Settings", &state.show_settings_popup, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::InputText("Control Plane URL", state.server_url_buf.data(), state.server_url_buf.size());
        ImGui::InputText("Handle", state.user_handle_buf.data(), state.user_handle_buf.size());
        ImGui::InputText("User UUID", state.user_id_buf.data(), state.user_id_buf.size());
        ImGui::SameLine();
        if (ImGui::Button("New UUID")) {
            copy_to_buf(state.user_id_buf.data(), state.user_id_buf.size(), DesktopController::generate_uuid_v4());
        }
        ImGui::InputText("Storage Dir", state.storage_dir_buf.data(), state.storage_dir_buf.size());

        ImGui::Separator();
        ImGui::InputText("Dev Paddle Secret", state.dev_paddle_secret_buf.data(), state.dev_paddle_secret_buf.size());
        if (ImGui::Button("Dev Top-Up +$20.00")) {
            std::string err;
            (void)controller.simulate_topup(state.dev_paddle_secret_buf.data(), 2000, err);
        }

        ImGui::Separator();
        if (ImGui::Button("Apply & Reconnect", ImVec2(160.0F, 30.0F))) {
            DesktopConfig next_cfg{};
            next_cfg.server_http_url = state.server_url_buf.data();
            next_cfg.user_handle = state.user_handle_buf.data();
            next_cfg.user_id = state.user_id_buf.data();
            next_cfg.storage_dir = state.storage_dir_buf.data();
            std::string err;
            (void)controller.connect(next_cfg, err);
            state.show_settings_popup = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Close", ImVec2(90.0F, 30.0F))) {
            state.show_settings_popup = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    ImGui::EndChild();
}

void render_seller_view(HWND hwnd, DesktopController& controller, UiState& state) {
    const bool is_open = controller.is_store_open();
    const WalletBalanceInfo bal = controller.wallet_balance();

    // Storefront Toggle Banner
    ImGui::BeginChild("##seller_banner", ImVec2(0.0F, 72.0F), ImGuiChildFlags_Borders);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    icons::draw_status_dot(dl, ImVec2(p.x + 14.0F, p.y + 26.0F), 8.0F, is_open ? kColGreen : kColRed);
    ImGui::Dummy(ImVec2(28.0F, 48.0F));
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

    ImGui::SameLine(ImGui::GetContentRegionAvail().x - 190.0F);
    if (is_open) {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.75F, 0.22F, 0.17F, 1.0F));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.88F, 0.28F, 0.22F, 1.0F));
        if (ImGui::Button("CLOSE STORE", ImVec2(180.0F, 44.0F))) {
            std::string err;
            state.seller_feedback_error = !controller.seller_set_store_open(false, err);
            state.seller_feedback = state.seller_feedback_error ? err : "Store closed.";
        }
        ImGui::PopStyleColor(2);
    } else {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.14F, 0.62F, 0.34F, 1.0F));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.18F, 0.75F, 0.42F, 1.0F));
        if (ImGui::Button("OPEN STORE", ImVec2(180.0F, 44.0F))) {
            std::string err;
            state.seller_feedback_error = !controller.seller_set_store_open(true, err);
            state.seller_feedback = state.seller_feedback_error ? err : "Store is now LIVE.";
        }
        ImGui::PopStyleColor(2);
    }
    ImGui::EndChild();

    ImGui::Spacing();

    // Left: Mount Pack Form | Right: Mounted Packs
    const float left_w = ImGui::GetContentRegionAvail().x * 0.52F;
    ImGui::BeginChild("##seller_mount", ImVec2(left_w, 0.0F), ImGuiChildFlags_Borders);
    ImGui::TextColored(ImVec4(0.58F, 0.64F, 0.72F, 1.0F), "MOUNT PACK FOLDER");
    ImGui::Separator();

    ImGui::InputText("Pack Folder", state.folder_path_buf.data(), state.folder_path_buf.size());
    ImGui::SameLine();
    if (ImGui::Button("Browse...")) {
        std::filesystem::path picked;
        if (pick_folder_dialog(hwnd, picked)) {
            copy_to_buf(state.folder_path_buf.data(), state.folder_path_buf.size(), picked.string());
        }
    }

    ImGui::InputText("Pack UUID", state.pack_id_buf.data(), state.pack_id_buf.size());
    ImGui::SameLine();
    if (ImGui::Button("Gen ID")) {
        copy_to_buf(state.pack_id_buf.data(), state.pack_id_buf.size(), DesktopController::generate_uuid_v4());
    }

    ImGui::InputText("Title", state.title_buf.data(), state.title_buf.size());
    ImGui::InputText("Artist", state.artist_buf.data(), state.artist_buf.size());
    ImGui::InputFloat("Price (USD)", &state.price_usd, 1.0F, 5.0F, "%.2f");
    if (state.price_usd < 0.50F) {
        state.price_usd = 0.50F;
    }
    ImGui::InputText("Notes", state.desc_buf.data(), state.desc_buf.size());

    ImGui::Spacing();
    if (ImGui::Button("Mount Pack", ImVec2(150.0F, 34.0F))) {
        const auto price_cents = static_cast<std::int64_t>(std::llround(static_cast<double>(state.price_usd) * 100.0));
        std::string err;
        const bool ok = controller.seller_mount_pack(
            state.pack_id_buf.data(),
            std::filesystem::path(state.folder_path_buf.data()),
            state.title_buf.data(),
            state.artist_buf.data(),
            price_cents,
            state.desc_buf.data(),
            err);
        state.seller_feedback_error = !ok;
        state.seller_feedback = ok ? "Pack mounted & manifest saved." : err;
    }

    if (!state.seller_feedback.empty()) {
        ImGui::Spacing();
        ImGui::TextColored(
            state.seller_feedback_error ? ImVec4(0.90F, 0.30F, 0.24F, 1.0F) : ImVec4(0.18F, 0.80F, 0.44F, 1.0F),
            "%s",
            state.seller_feedback.c_str());
    }
    ImGui::EndChild();

    ImGui::SameLine();
    ImGui::BeginChild("##seller_list", ImVec2(0.0F, 0.0F), ImGuiChildFlags_Borders);
    ImGui::TextColored(ImVec4(0.58F, 0.64F, 0.72F, 1.0F), "MOUNTED PACKS");
    ImGui::Separator();

    const auto packs = controller.mounted_packs();
    if (packs.empty()) {
        ImGui::TextColored(ImVec4(0.58F, 0.64F, 0.72F, 1.0F), "No packs mounted yet.");
    } else {
        for (const auto& p_item : packs) {
            ImGui::BeginChild(p_item.pack_id.c_str(), ImVec2(0.0F, 68.0F), ImGuiChildFlags_Borders);
            ImGui::Text("%s  (%s)", p_item.title.c_str(), format_usd_cents(p_item.price_cents).c_str());
            ImGui::TextColored(ImVec4(0.58F, 0.64F, 0.72F, 1.0F),
                               "ID: %s | %s",
                               p_item.pack_id.c_str(),
                               p_item.folder_path.string().c_str());
            ImGui::EndChild();
        }
    }
    ImGui::EndChild();
}

void render_buyer_view(DesktopController& controller, UiState& state) {
    const float player_h = 88.0F;
    const float body_h = std::max(180.0F, ImGui::GetContentRegionAvail().y - player_h - 8.0F);
    const float left_w = ImGui::GetContentRegionAvail().x * 0.56F;

    // Left: Live Online Stores Directory + Pull Progress
    ImGui::BeginChild("##buyer_stores", ImVec2(left_w, body_h), ImGuiChildFlags_Borders);
    ImGui::TextColored(ImVec4(0.58F, 0.64F, 0.72F, 1.0F), "LIVE ONLINE STORES");
    ImGui::SameLine(ImGui::GetContentRegionAvail().x - 90.0F);
    if (ImGui::Button("Refresh", ImVec2(82.0F, 24.0F))) {
        std::string err;
        if (!controller.refresh_online_stores_now(err)) {
            state.buyer_feedback_error = true;
            state.buyer_feedback = err;
        } else {
            state.buyer_feedback.clear();
        }
    }
    ImGui::Separator();

    const PullProgressState pull = controller.pull_progress();
    if (pull.active || pull.succeeded || pull.failed) {
        ImGui::BeginChild("##pull_progress", ImVec2(0.0F, 62.0F), ImGuiChildFlags_Borders);
        const float frac = (pull.chunks_total > 0U)
            ? static_cast<float>(pull.chunks_done) / static_cast<float>(pull.chunks_total)
            : (pull.succeeded ? 1.0F : 0.0F);
        char overlay[64]{};
        std::snprintf(overlay, sizeof(overlay), "%u / %u chunks", pull.chunks_done, pull.chunks_total);
        ImGui::ProgressBar(frac, ImVec2(-1.0F, 20.0F), overlay);
        ImGui::TextColored(
            pull.failed ? ImVec4(0.90F, 0.30F, 0.24F, 1.0F) : ImVec4(0.75F, 0.82F, 0.90F, 1.0F),
            "%s",
            pull.status_message.c_str());
        ImGui::EndChild();
        ImGui::Spacing();
    }

    const auto stores = controller.online_stores();
    if (stores.empty()) {
        ImGui::TextColored(ImVec4(0.58F, 0.64F, 0.72F, 1.0F), "No stores currently online.");
    } else {
        for (const auto& st : stores) {
            ImGui::PushID(st.store_id.c_str());
            ImGui::BeginChild("##store_card", ImVec2(0.0F, 36.0F + static_cast<float>(std::max<std::size_t>(1U, st.packs.size())) * 46.0F), ImGuiChildFlags_Borders);
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImVec2 p = ImGui::GetCursorScreenPos();
            icons::draw_status_dot(dl, ImVec2(p.x + 8.0F, p.y + 10.0F), 5.0F, kColGreen);
            ImGui::Dummy(ImVec2(18.0F, 18.0F));
            ImGui::SameLine();
            ImGui::Text("OPEN  |  Store %s", st.store_id.substr(0, std::min<std::size_t>(12U, st.store_id.size())).c_str());

            if (st.packs.empty()) {
                ImGui::TextColored(ImVec4(0.58F, 0.64F, 0.72F, 1.0F), "  Store online (no packs mounted)");
            } else {
                for (const auto& pk : st.packs) {
                    ImGui::PushID(pk.pack_id.c_str());
                    ImGui::Text("  %s - %s", pk.title.c_str(), format_usd_cents(pk.price_cents).c_str());
                    ImGui::SameLine(ImGui::GetContentRegionAvail().x - 115.0F);
                    ImGui::BeginDisabled(pull.active);
                    if (ImGui::Button("Buy & Pull", ImVec2(105.0F, 26.0F))) {
                        std::string err;
                        state.buyer_feedback_error = !controller.start_buy_and_pull(
                            st.seller_id, pk.pack_id, pk.price_cents, err);
                        if (state.buyer_feedback_error) {
                            state.buyer_feedback = err;
                        } else {
                            state.buyer_feedback.clear();
                        }
                    }
                    ImGui::EndDisabled();
                    ImGui::PopID();
                }
            }
            ImGui::EndChild();
            ImGui::PopID();
        }
    }

    if (!state.buyer_feedback.empty()) {
        ImGui::TextColored(
            state.buyer_feedback_error ? ImVec4(0.90F, 0.30F, 0.24F, 1.0F) : ImVec4(0.18F, 0.80F, 0.44F, 1.0F),
            "%s",
            state.buyer_feedback.c_str());
    }
    ImGui::EndChild();

    // Right: Local Library
    ImGui::SameLine();
    ImGui::BeginChild("##buyer_library", ImVec2(0.0F, body_h), ImGuiChildFlags_Borders);
    ImGui::TextColored(ImVec4(0.58F, 0.64F, 0.72F, 1.0F), "LOCAL LIBRARY");
    ImGui::SameLine(ImGui::GetContentRegionAvail().x - 84.0F);
    if (ImGui::Button("Scan", ImVec2(76.0F, 24.0F))) {
        controller.rescan_library();
    }
    ImGui::Separator();

    const auto tracks = controller.library_tracks();
    if (tracks.empty()) {
        ImGui::TextColored(ImVec4(0.58F, 0.64F, 0.72F, 1.0F), "No pulled WAV packs yet.");
    } else {
        for (const auto& tr : tracks) {
            ImGui::PushID(tr.full_path.string().c_str());
            if (ImGui::Selectable(tr.file_name.c_str(), controller.audio_player().status().current_path == tr.full_path)) {
                std::string err;
                if (controller.audio_player().load_file(tr.full_path, err)) {
                    (void)controller.audio_player().play();
                } else {
                    state.buyer_feedback_error = true;
                    state.buyer_feedback = err;
                }
            }
            ImGui::PopID();
        }
    }
    ImGui::EndChild();

    // Bottom: miniaudio Player Bar
    ImGui::BeginChild("##player_bar", ImVec2(0.0F, player_h), ImGuiChildFlags_Borders);
    const PlaybackStatus pb = controller.audio_player().status();

    ImGui::Text("%s", pb.loaded ? pb.current_file_name.c_str() : "No track loaded");
    ImGui::SameLine(ImGui::GetContentRegionAvail().x - 130.0F);
    ImGui::Text("%s / %s", format_mm_ss(pb.cursor_seconds).c_str(), format_mm_ss(pb.length_seconds).c_str());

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

    ImGui::SameLine(0.0F, 14.0F);
    const float track_frac = (pb.length_seconds > 0.01F)
        ? std::clamp(pb.cursor_seconds / pb.length_seconds, 0.0F, 1.0F)
        : 0.0F;
    const float avail_bar_w = std::max(120.0F, ImGui::GetContentRegionAvail().x - 170.0F);
    ImGui::ProgressBar(track_frac, ImVec2(avail_bar_w, 24.0F), "");

    ImGui::SameLine(0.0F, 12.0F);
    float vol = pb.volume;
    ImGui::SetNextItemWidth(140.0F);
    if (ImGui::SliderFloat("Vol", &vol, 0.0F, 1.0F, "%.2f")) {
        controller.audio_player().set_volume(vol);
    }
    ImGui::EndChild();
}

void render_relay_view(DesktopController& controller, UiState& state) {
    const RelayStats rs = controller.relay_stats();
    const WalletBalanceInfo bal = controller.wallet_balance();

    ImGui::BeginChild("##relay_panel", ImVec2(0.0F, 0.0F), ImGuiChildFlags_Borders);
    ImGui::TextColored(ImVec4(0.96F, 0.62F, 0.04F, 1.0F), "OPT-IN RELAY MODE (RETENTION ENGINE)");
    ImGui::TextColored(ImVec4(0.58F, 0.64F, 0.72F, 1.0F),
                       "Seed encrypted canonical blobs only (never watermarked audio) and earn 3%% store credit.");
    ImGui::Separator();
    ImGui::Spacing();

    bool changed = false;
    if (ImGui::Checkbox("Enable Opt-In Relay Seeding", &state.relay_enabled)) {
        changed = true;
    }
    ImGui::SetNextItemWidth(340.0F);
    if (ImGui::SliderInt("Max Upload Speed (kbps)", &state.relay_max_kbps, 250, 20000)) {
        changed = true;
    }
    ImGui::SetNextItemWidth(340.0F);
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
        ImGui::TextColored(
            state.relay_feedback_error ? ImVec4(0.90F, 0.30F, 0.24F, 1.0F) : ImVec4(0.18F, 0.80F, 0.44F, 1.0F),
            "%s",
            state.relay_feedback.c_str());
    }
    ImGui::EndChild();
}

void render_inspector_view(HWND hwnd, DesktopController& controller, UiState& state) {
    ImGui::BeginChild("##inspector_panel", ImVec2(0.0F, 0.0F), ImGuiChildFlags_Borders);
    ImGui::TextColored(ImVec4(0.23F, 0.51F, 0.96F, 1.0F), "WATERMARK PROVENANCE INSPECTOR");
    ImGui::TextColored(ImVec4(0.58F, 0.64F, 0.72F, 1.0F),
                       "Verify any local .wav file for an embedded 128-bit ReceiptID watermark.");
    ImGui::Separator();
    ImGui::Spacing();

    ImGui::InputText("WAV File", state.inspect_wav_buf.data(), state.inspect_wav_buf.size());
    ImGui::SameLine();
    if (ImGui::Button("Browse WAV...")) {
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
        ImGui::BeginChild("##wm_result", ImVec2(0.0F, 120.0F), ImGuiChildFlags_Borders);
        if (state.last_watermark.verified) {
            ImGui::TextColored(ImVec4(0.18F, 0.80F, 0.44F, 1.0F), "VERIFIED PROVENANCE");
            ImGui::Text("Embedded ReceiptID: %s", state.last_watermark.receipt_id.c_str());
            if (ImGui::Button("Copy ReceiptID")) {
                ImGui::SetClipboardText(state.last_watermark.receipt_id.c_str());
            }
        } else {
            ImGui::TextColored(ImVec4(0.90F, 0.30F, 0.24F, 1.0F), "Unverified / No Watermark");
            ImGui::TextColored(ImVec4(0.58F, 0.64F, 0.72F, 1.0F), "%s", state.last_watermark.file_path.c_str());
        }
        ImGui::EndChild();
    }

    ImGui::EndChild();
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

void init_ui_state(UiState& state, const DesktopConfig& cfg) {
    copy_to_buf(state.server_url_buf.data(), state.server_url_buf.size(), cfg.server_http_url);
    copy_to_buf(state.user_handle_buf.data(), state.user_handle_buf.size(), cfg.user_handle);
    copy_to_buf(state.user_id_buf.data(), state.user_id_buf.size(), cfg.user_id);
    copy_to_buf(state.storage_dir_buf.data(), state.storage_dir_buf.size(), cfg.storage_dir.string());
    copy_to_buf(state.dev_paddle_secret_buf.data(), state.dev_paddle_secret_buf.size(), "dev_paddle_webhook_secret");
    copy_to_buf(state.pack_id_buf.data(), state.pack_id_buf.size(), DesktopController::generate_uuid_v4());
    copy_to_buf(state.title_buf.data(), state.title_buf.size(), "Midnight Synth Pack");
    copy_to_buf(state.artist_buf.data(), state.artist_buf.size(), cfg.user_handle);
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
    ImGui::Spacing();

    switch (state.active_tab) {
        case ActiveTab::Seller:
            render_seller_view(hwnd, controller, state);
            break;
        case ActiveTab::Buyer:
            render_buyer_view(controller, state);
            break;
        case ActiveTab::Relay:
            render_relay_view(controller, state);
            break;
        case ActiveTab::Inspector:
            render_inspector_view(hwnd, controller, state);
            break;
    }

    ImGui::End();
}

} // namespace desktop::ui
