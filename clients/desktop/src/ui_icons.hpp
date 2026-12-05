#pragma once

#include <imgui.h>

namespace desktop::ui::icons {

inline void draw_status_dot(ImDrawList* dl, ImVec2 center, float radius, ImU32 color) {
    dl->AddCircleFilled(center, radius, color, 16);
}

inline void draw_store_icon(ImDrawList* dl, ImVec2 min_pt, float size, ImU32 color) {
    const float w = size;
    const float h = size;
    // Awning top
    dl->AddRectFilled(
        ImVec2(min_pt.x + w * 0.10F, min_pt.y + h * 0.14F),
        ImVec2(min_pt.x + w * 0.90F, min_pt.y + h * 0.36F),
        color,
        2.0F);
    // Storefront body
    dl->AddRect(
        ImVec2(min_pt.x + w * 0.16F, min_pt.y + h * 0.36F),
        ImVec2(min_pt.x + w * 0.84F, min_pt.y + h * 0.86F),
        color,
        1.5F,
        0,
        1.6F);
    // Door
    dl->AddRectFilled(
        ImVec2(min_pt.x + w * 0.42F, min_pt.y + h * 0.56F),
        ImVec2(min_pt.x + w * 0.58F, min_pt.y + h * 0.86F),
        color);
}

inline void draw_bag_icon(ImDrawList* dl, ImVec2 min_pt, float size, ImU32 color) {
    const float w = size;
    const float h = size;
    dl->AddRect(
        ImVec2(min_pt.x + w * 0.18F, min_pt.y + h * 0.32F),
        ImVec2(min_pt.x + w * 0.82F, min_pt.y + h * 0.88F),
        color,
        2.0F,
        0,
        1.7F);
    dl->AddBezierCubic(
        ImVec2(min_pt.x + w * 0.34F, min_pt.y + h * 0.32F),
        ImVec2(min_pt.x + w * 0.34F, min_pt.y + h * 0.10F),
        ImVec2(min_pt.x + w * 0.66F, min_pt.y + h * 0.10F),
        ImVec2(min_pt.x + w * 0.66F, min_pt.y + h * 0.32F),
        color,
        1.7F);
}

inline void draw_relay_icon(ImDrawList* dl, ImVec2 min_pt, float size, ImU32 color) {
    const ImVec2 top(min_pt.x + size * 0.50F, min_pt.y + size * 0.20F);
    const ImVec2 bl(min_pt.x + size * 0.22F, min_pt.y + size * 0.78F);
    const ImVec2 br(min_pt.x + size * 0.78F, min_pt.y + size * 0.78F);
    dl->AddLine(top, bl, color, 1.5F);
    dl->AddLine(top, br, color, 1.5F);
    dl->AddLine(bl, br, color, 1.5F);
    dl->AddCircleFilled(top, size * 0.12F, color, 12);
    dl->AddCircleFilled(bl, size * 0.12F, color, 12);
    dl->AddCircleFilled(br, size * 0.12F, color, 12);
}

inline void draw_shield_icon(ImDrawList* dl, ImVec2 min_pt, float size, ImU32 color) {
    const float w = size;
    const float h = size;
    const ImVec2 pts[5] = {
        ImVec2(min_pt.x + w * 0.50F, min_pt.y + h * 0.12F),
        ImVec2(min_pt.x + w * 0.84F, min_pt.y + h * 0.26F),
        ImVec2(min_pt.x + w * 0.76F, min_pt.y + h * 0.68F),
        ImVec2(min_pt.x + w * 0.50F, min_pt.y + h * 0.90F),
        ImVec2(min_pt.x + w * 0.24F, min_pt.y + h * 0.68F),
    };
    const ImVec2 pts_full[6] = {
        pts[0], pts[1], pts[2], pts[3], pts[4],
        ImVec2(min_pt.x + w * 0.16F, min_pt.y + h * 0.26F),
    };
    dl->AddPolyline(pts_full, 6, color, ImDrawFlags_Closed, 1.7F);
}

inline void draw_play_triangle(ImDrawList* dl, ImVec2 min_pt, float size, ImU32 color) {
    dl->AddTriangleFilled(
        ImVec2(min_pt.x + size * 0.26F, min_pt.y + size * 0.18F),
        ImVec2(min_pt.x + size * 0.26F, min_pt.y + size * 0.82F),
        ImVec2(min_pt.x + size * 0.82F, min_pt.y + size * 0.50F),
        color);
}

inline void draw_pause_bars(ImDrawList* dl, ImVec2 min_pt, float size, ImU32 color) {
    dl->AddRectFilled(
        ImVec2(min_pt.x + size * 0.24F, min_pt.y + size * 0.20F),
        ImVec2(min_pt.x + size * 0.42F, min_pt.y + size * 0.80F),
        color,
        1.0F);
    dl->AddRectFilled(
        ImVec2(min_pt.x + size * 0.58F, min_pt.y + size * 0.20F),
        ImVec2(min_pt.x + size * 0.76F, min_pt.y + size * 0.80F),
        color,
        1.0F);
}

inline void draw_stop_square(ImDrawList* dl, ImVec2 min_pt, float size, ImU32 color) {
    dl->AddRectFilled(
        ImVec2(min_pt.x + size * 0.24F, min_pt.y + size * 0.24F),
        ImVec2(min_pt.x + size * 0.76F, min_pt.y + size * 0.76F),
        color,
        1.5F);
}

inline void draw_ledger_icon(ImDrawList* dl, ImVec2 min_pt, float size, ImU32 color) {
    const float w = size;
    const float h = size;
    dl->AddRect(
        ImVec2(min_pt.x + w * 0.16F, min_pt.y + h * 0.12F),
        ImVec2(min_pt.x + w * 0.84F, min_pt.y + h * 0.88F),
        color,
        2.0F,
        0,
        1.6F);
    dl->AddLine(
        ImVec2(min_pt.x + w * 0.28F, min_pt.y + h * 0.34F),
        ImVec2(min_pt.x + w * 0.72F, min_pt.y + h * 0.34F),
        color,
        1.5F);
    dl->AddLine(
        ImVec2(min_pt.x + w * 0.28F, min_pt.y + h * 0.52F),
        ImVec2(min_pt.x + w * 0.72F, min_pt.y + h * 0.52F),
        color,
        1.5F);
    dl->AddLine(
        ImVec2(min_pt.x + w * 0.28F, min_pt.y + h * 0.70F),
        ImVec2(min_pt.x + w * 0.58F, min_pt.y + h * 0.70F),
        color,
        1.5F);
}

} // namespace desktop::ui::icons
