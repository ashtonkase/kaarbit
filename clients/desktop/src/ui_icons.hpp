#pragma once

#include <imgui.h>
#include <cmath>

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

inline void draw_star_icon(ImDrawList* dl, ImVec2 center, float radius, ImU32 color, bool filled = true) {
    ImVec2 pts[10]{};
    constexpr float kPi = 3.14159265F;
    const float inner_r = radius * 0.44F;
    for (int i = 0; i < 10; ++i) {
        const float angle = -kPi * 0.5F + static_cast<float>(i) * (kPi / 5.0F);
        const float r = (i % 2 == 0) ? radius : inner_r;
        pts[i] = ImVec2(center.x + std::cos(angle) * r, center.y + std::sin(angle) * r);
    }
    if (filled) {
        // Draw 5 triangles from center to outer/inner vertices for concave star fill
        for (int i = 0; i < 10; ++i) {
            const int next = (i + 1) % 10;
            dl->AddTriangleFilled(center, pts[i], pts[next], color);
        }
    } else {
        dl->AddPolyline(pts, 10, color, ImDrawFlags_Closed, 1.4F);
    }
}

inline void draw_music_icon(ImDrawList* dl, ImVec2 min_pt, float size, ImU32 color) {
    dl->AddCircleFilled(ImVec2(min_pt.x + size * 0.30F, min_pt.y + size * 0.74F), size * 0.14F, color, 12);
    dl->AddCircleFilled(ImVec2(min_pt.x + size * 0.72F, min_pt.y + size * 0.66F), size * 0.14F, color, 12);
    dl->AddLine(ImVec2(min_pt.x + size * 0.40F, min_pt.y + size * 0.72F),
                ImVec2(min_pt.x + size * 0.40F, min_pt.y + size * 0.24F), color, 1.8F);
    dl->AddLine(ImVec2(min_pt.x + size * 0.82F, min_pt.y + size * 0.64F),
                ImVec2(min_pt.x + size * 0.82F, min_pt.y + size * 0.18F), color, 1.8F);
    dl->AddLine(ImVec2(min_pt.x + size * 0.40F, min_pt.y + size * 0.24F),
                ImVec2(min_pt.x + size * 0.82F, min_pt.y + size * 0.18F), color, 2.2F);
}

inline void draw_movie_icon(ImDrawList* dl, ImVec2 min_pt, float size, ImU32 color) {
    dl->AddRect(
        ImVec2(min_pt.x + size * 0.14F, min_pt.y + size * 0.20F),
        ImVec2(min_pt.x + size * 0.86F, min_pt.y + size * 0.80F),
        color, 2.0F, 0, 1.6F);
    dl->AddLine(ImVec2(min_pt.x + size * 0.14F, min_pt.y + size * 0.36F),
                ImVec2(min_pt.x + size * 0.86F, min_pt.y + size * 0.36F), color, 1.4F);
    dl->AddTriangleFilled(
        ImVec2(min_pt.x + size * 0.42F, min_pt.y + size * 0.46F),
        ImVec2(min_pt.x + size * 0.42F, min_pt.y + size * 0.70F),
        ImVec2(min_pt.x + size * 0.64F, min_pt.y + size * 0.58F),
        color);
}

inline void draw_library_icon(ImDrawList* dl, ImVec2 min_pt, float size, ImU32 color) {
    dl->AddRectFilled(
        ImVec2(min_pt.x + size * 0.16F, min_pt.y + size * 0.20F),
        ImVec2(min_pt.x + size * 0.30F, min_pt.y + size * 0.82F),
        color, 1.0F);
    dl->AddRectFilled(
        ImVec2(min_pt.x + size * 0.38F, min_pt.y + size * 0.16F),
        ImVec2(min_pt.x + size * 0.52F, min_pt.y + size * 0.82F),
        color, 1.0F);
    dl->AddLine(
        ImVec2(min_pt.x + size * 0.60F, min_pt.y + size * 0.22F),
        ImVec2(min_pt.x + size * 0.80F, min_pt.y + size * 0.80F),
        color, 2.6F);
}

inline void draw_settings_icon(ImDrawList* dl, ImVec2 min_pt, float size, ImU32 color) {
    const ImVec2 c(min_pt.x + size * 0.50F, min_pt.y + size * 0.50F);
    dl->AddCircle(c, size * 0.20F, color, 16, 1.7F);
    dl->AddCircle(c, size * 0.36F, color, 8, 1.4F);
}

inline void draw_folder_icon(ImDrawList* dl, ImVec2 min_pt, float size, ImU32 color) {
    dl->AddRect(
        ImVec2(min_pt.x + size * 0.12F, min_pt.y + size * 0.28F),
        ImVec2(min_pt.x + size * 0.88F, min_pt.y + size * 0.80F),
        color, 2.0F, 0, 1.6F);
    dl->AddLine(
        ImVec2(min_pt.x + size * 0.14F, min_pt.y + size * 0.28F),
        ImVec2(min_pt.x + size * 0.44F, min_pt.y + size * 0.18F),
        color, 1.6F);
    dl->AddLine(
        ImVec2(min_pt.x + size * 0.44F, min_pt.y + size * 0.18F),
        ImVec2(min_pt.x + size * 0.54F, min_pt.y + size * 0.28F),
        color, 1.6F);
}

inline void draw_prev_icon(ImDrawList* dl, ImVec2 min_pt, float size, ImU32 color) {
    dl->AddRectFilled(
        ImVec2(min_pt.x + size * 0.20F, min_pt.y + size * 0.22F),
        ImVec2(min_pt.x + size * 0.30F, min_pt.y + size * 0.78F),
        color, 1.0F);
    dl->AddTriangleFilled(
        ImVec2(min_pt.x + size * 0.78F, min_pt.y + size * 0.22F),
        ImVec2(min_pt.x + size * 0.78F, min_pt.y + size * 0.78F),
        ImVec2(min_pt.x + size * 0.34F, min_pt.y + size * 0.50F),
        color);
}

inline void draw_next_icon(ImDrawList* dl, ImVec2 min_pt, float size, ImU32 color) {
    dl->AddTriangleFilled(
        ImVec2(min_pt.x + size * 0.22F, min_pt.y + size * 0.22F),
        ImVec2(min_pt.x + size * 0.22F, min_pt.y + size * 0.78F),
        ImVec2(min_pt.x + size * 0.66F, min_pt.y + size * 0.50F),
        color);
    dl->AddRectFilled(
        ImVec2(min_pt.x + size * 0.70F, min_pt.y + size * 0.22F),
        ImVec2(min_pt.x + size * 0.80F, min_pt.y + size * 0.78F),
        color, 1.0F);
}

inline void draw_volume_icon(ImDrawList* dl, ImVec2 min_pt, float size, ImU32 color) {
    dl->AddRectFilled(
        ImVec2(min_pt.x + size * 0.16F, min_pt.y + size * 0.38F),
        ImVec2(min_pt.x + size * 0.34F, min_pt.y + size * 0.62F),
        color);
    dl->AddTriangleFilled(
        ImVec2(min_pt.x + size * 0.32F, min_pt.y + size * 0.38F),
        ImVec2(min_pt.x + size * 0.32F, min_pt.y + size * 0.62F),
        ImVec2(min_pt.x + size * 0.58F, min_pt.y + size * 0.80F),
        color);
    dl->AddTriangleFilled(
        ImVec2(min_pt.x + size * 0.32F, min_pt.y + size * 0.38F),
        ImVec2(min_pt.x + size * 0.58F, min_pt.y + size * 0.20F),
        ImVec2(min_pt.x + size * 0.58F, min_pt.y + size * 0.80F),
        color);
    dl->AddBezierCubic(
        ImVec2(min_pt.x + size * 0.68F, min_pt.y + size * 0.32F),
        ImVec2(min_pt.x + size * 0.82F, min_pt.y + size * 0.44F),
        ImVec2(min_pt.x + size * 0.82F, min_pt.y + size * 0.56F),
        ImVec2(min_pt.x + size * 0.68F, min_pt.y + size * 0.68F),
        color, 1.6F);
}

inline void draw_upload_icon(ImDrawList* dl, ImVec2 min_pt, float size, ImU32 color) {
    dl->AddTriangleFilled(
        ImVec2(min_pt.x + size * 0.50F, min_pt.y + size * 0.16F),
        ImVec2(min_pt.x + size * 0.26F, min_pt.y + size * 0.44F),
        ImVec2(min_pt.x + size * 0.74F, min_pt.y + size * 0.44F),
        color);
    dl->AddRectFilled(
        ImVec2(min_pt.x + size * 0.43F, min_pt.y + size * 0.42F),
        ImVec2(min_pt.x + size * 0.57F, min_pt.y + size * 0.72F),
        color);
    dl->AddLine(
        ImVec2(min_pt.x + size * 0.18F, min_pt.y + size * 0.84F),
        ImVec2(min_pt.x + size * 0.82F, min_pt.y + size * 0.84F),
        color, 1.8F);
}

inline void draw_volume_muted_icon(ImDrawList* dl, ImVec2 min_pt, float size, ImU32 color) {
    dl->AddRectFilled(
        ImVec2(min_pt.x + size * 0.14F, min_pt.y + size * 0.38F),
        ImVec2(min_pt.x + size * 0.32F, min_pt.y + size * 0.62F),
        color);
    dl->AddTriangleFilled(
        ImVec2(min_pt.x + size * 0.30F, min_pt.y + size * 0.38F),
        ImVec2(min_pt.x + size * 0.30F, min_pt.y + size * 0.62F),
        ImVec2(min_pt.x + size * 0.54F, min_pt.y + size * 0.80F),
        color);
    dl->AddTriangleFilled(
        ImVec2(min_pt.x + size * 0.30F, min_pt.y + size * 0.38F),
        ImVec2(min_pt.x + size * 0.54F, min_pt.y + size * 0.20F),
        ImVec2(min_pt.x + size * 0.54F, min_pt.y + size * 0.80F),
        color);
    dl->AddLine(
        ImVec2(min_pt.x + size * 0.64F, min_pt.y + size * 0.34F),
        ImVec2(min_pt.x + size * 0.88F, min_pt.y + size * 0.66F),
        color, 2.0F);
    dl->AddLine(
        ImVec2(min_pt.x + size * 0.88F, min_pt.y + size * 0.34F),
        ImVec2(min_pt.x + size * 0.64F, min_pt.y + size * 0.66F),
        color, 2.0F);
}

inline void draw_shuffle_icon(ImDrawList* dl, ImVec2 min_pt, float size, ImU32 color) {
    dl->AddLine(
        ImVec2(min_pt.x + size * 0.16F, min_pt.y + size * 0.30F),
        ImVec2(min_pt.x + size * 0.80F, min_pt.y + size * 0.70F),
        color, 1.7F);
    dl->AddLine(
        ImVec2(min_pt.x + size * 0.16F, min_pt.y + size * 0.70F),
        ImVec2(min_pt.x + size * 0.80F, min_pt.y + size * 0.30F),
        color, 1.7F);
    // Arrowheads on right
    dl->AddTriangleFilled(
        ImVec2(min_pt.x + size * 0.74F, min_pt.y + size * 0.20F),
        ImVec2(min_pt.x + size * 0.74F, min_pt.y + size * 0.40F),
        ImVec2(min_pt.x + size * 0.88F, min_pt.y + size * 0.30F),
        color);
    dl->AddTriangleFilled(
        ImVec2(min_pt.x + size * 0.74F, min_pt.y + size * 0.60F),
        ImVec2(min_pt.x + size * 0.74F, min_pt.y + size * 0.80F),
        ImVec2(min_pt.x + size * 0.88F, min_pt.y + size * 0.70F),
        color);
}

inline void draw_repeat_icon(ImDrawList* dl, ImVec2 min_pt, float size, ImU32 color, bool one_badge = false) {
    dl->AddRect(
        ImVec2(min_pt.x + size * 0.18F, min_pt.y + size * 0.28F),
        ImVec2(min_pt.x + size * 0.82F, min_pt.y + size * 0.72F),
        color, 3.0F, 0, 1.7F);
    dl->AddTriangleFilled(
        ImVec2(min_pt.x + size * 0.68F, min_pt.y + size * 0.16F),
        ImVec2(min_pt.x + size * 0.68F, min_pt.y + size * 0.38F),
        ImVec2(min_pt.x + size * 0.86F, min_pt.y + size * 0.27F),
        color);
    if (one_badge) {
        dl->AddCircleFilled(
            ImVec2(min_pt.x + size * 0.50F, min_pt.y + size * 0.50F),
            size * 0.12F,
            color, 12);
    }
}

inline void draw_queue_icon(ImDrawList* dl, ImVec2 min_pt, float size, ImU32 color) {
    dl->AddLine(
        ImVec2(min_pt.x + size * 0.16F, min_pt.y + size * 0.28F),
        ImVec2(min_pt.x + size * 0.84F, min_pt.y + size * 0.28F),
        color, 1.8F);
    dl->AddLine(
        ImVec2(min_pt.x + size * 0.16F, min_pt.y + size * 0.50F),
        ImVec2(min_pt.x + size * 0.84F, min_pt.y + size * 0.50F),
        color, 1.8F);
    dl->AddLine(
        ImVec2(min_pt.x + size * 0.16F, min_pt.y + size * 0.72F),
        ImVec2(min_pt.x + size * 0.60F, min_pt.y + size * 0.72F),
        color, 1.8F);
    dl->AddTriangleFilled(
        ImVec2(min_pt.x + size * 0.68F, min_pt.y + size * 0.62F),
        ImVec2(min_pt.x + size * 0.68F, min_pt.y + size * 0.82F),
        ImVec2(min_pt.x + size * 0.86F, min_pt.y + size * 0.72F),
        color);
}

inline void draw_eq_icon(ImDrawList* dl, ImVec2 min_pt, float size, ImU32 color) {
    const float xs[3] = {0.26F, 0.50F, 0.74F};
    const float knobs[3] = {0.36F, 0.64F, 0.42F};
    for (int i = 0; i < 3; ++i) {
        const float x = min_pt.x + size * xs[i];
        dl->AddLine(
            ImVec2(x, min_pt.y + size * 0.18F),
            ImVec2(x, min_pt.y + size * 0.82F),
            color, 1.6F);
        dl->AddCircleFilled(
            ImVec2(x, min_pt.y + size * knobs[i]),
            size * 0.10F,
            color, 12);
    }
}

inline void draw_fullscreen_enter_icon(ImDrawList* dl, ImVec2 min_pt, float size, ImU32 color) {
    const float a = size * 0.18F;
    const float b = size * 0.38F;
    const float c = size * 0.62F;
    const float d = size * 0.82F;
    // Top-left
    dl->AddLine(ImVec2(min_pt.x + a, min_pt.y + b), ImVec2(min_pt.x + a, min_pt.y + a), color, 1.8F);
    dl->AddLine(ImVec2(min_pt.x + a, min_pt.y + a), ImVec2(min_pt.x + b, min_pt.y + a), color, 1.8F);
    // Top-right
    dl->AddLine(ImVec2(min_pt.x + c, min_pt.y + a), ImVec2(min_pt.x + d, min_pt.y + a), color, 1.8F);
    dl->AddLine(ImVec2(min_pt.x + d, min_pt.y + a), ImVec2(min_pt.x + d, min_pt.y + b), color, 1.8F);
    // Bottom-left
    dl->AddLine(ImVec2(min_pt.x + a, min_pt.y + c), ImVec2(min_pt.x + a, min_pt.y + d), color, 1.8F);
    dl->AddLine(ImVec2(min_pt.x + a, min_pt.y + d), ImVec2(min_pt.x + b, min_pt.y + d), color, 1.8F);
    // Bottom-right
    dl->AddLine(ImVec2(min_pt.x + c, min_pt.y + d), ImVec2(min_pt.x + d, min_pt.y + d), color, 1.8F);
    dl->AddLine(ImVec2(min_pt.x + d, min_pt.y + c), ImVec2(min_pt.x + d, min_pt.y + d), color, 1.8F);
}

inline void draw_fullscreen_exit_icon(ImDrawList* dl, ImVec2 min_pt, float size, ImU32 color) {
    const float a = size * 0.16F;
    const float b = size * 0.36F;
    const float c = size * 0.64F;
    const float d = size * 0.84F;
    // Top-left inward
    dl->AddLine(ImVec2(min_pt.x + a, min_pt.y + b), ImVec2(min_pt.x + b, min_pt.y + b), color, 1.8F);
    dl->AddLine(ImVec2(min_pt.x + b, min_pt.y + a), ImVec2(min_pt.x + b, min_pt.y + b), color, 1.8F);
    // Top-right inward
    dl->AddLine(ImVec2(min_pt.x + c, min_pt.y + a), ImVec2(min_pt.x + c, min_pt.y + b), color, 1.8F);
    dl->AddLine(ImVec2(min_pt.x + c, min_pt.y + b), ImVec2(min_pt.x + d, min_pt.y + b), color, 1.8F);
    // Bottom-left inward
    dl->AddLine(ImVec2(min_pt.x + a, min_pt.y + c), ImVec2(min_pt.x + b, min_pt.y + c), color, 1.8F);
    dl->AddLine(ImVec2(min_pt.x + b, min_pt.y + c), ImVec2(min_pt.x + b, min_pt.y + d), color, 1.8F);
    // Bottom-right inward
    dl->AddLine(ImVec2(min_pt.x + c, min_pt.y + c), ImVec2(min_pt.x + d, min_pt.y + c), color, 1.8F);
    dl->AddLine(ImVec2(min_pt.x + c, min_pt.y + c), ImVec2(min_pt.x + c, min_pt.y + d), color, 1.8F);
}

inline void draw_bell_icon(ImDrawList* dl, ImVec2 min_pt, float size, ImU32 color) {
    const float cx = min_pt.x + size * 0.50F;
    dl->AddBezierCubic(
        ImVec2(min_pt.x + size * 0.24F, min_pt.y + size * 0.66F),
        ImVec2(min_pt.x + size * 0.24F, min_pt.y + size * 0.20F),
        ImVec2(min_pt.x + size * 0.76F, min_pt.y + size * 0.20F),
        ImVec2(min_pt.x + size * 0.76F, min_pt.y + size * 0.66F),
        color, 1.8F);
    dl->AddLine(
        ImVec2(min_pt.x + size * 0.16F, min_pt.y + size * 0.68F),
        ImVec2(min_pt.x + size * 0.84F, min_pt.y + size * 0.68F),
        color, 1.8F);
    dl->AddCircleFilled(ImVec2(cx, min_pt.y + size * 0.16F), size * 0.06F, color, 8);
    dl->AddCircleFilled(ImVec2(cx, min_pt.y + size * 0.80F), size * 0.09F, color, 10);
}

inline void draw_series_icon(ImDrawList* dl, ImVec2 min_pt, float size, ImU32 color) {
    dl->AddRect(
        ImVec2(min_pt.x + size * 0.24F, min_pt.y + size * 0.16F),
        ImVec2(min_pt.x + size * 0.84F, min_pt.y + size * 0.70F),
        color, 2.0F, 0, 1.4F);
    dl->AddRectFilled(
        ImVec2(min_pt.x + size * 0.14F, min_pt.y + size * 0.28F),
        ImVec2(min_pt.x + size * 0.74F, min_pt.y + size * 0.84F),
        IM_COL32(24, 22, 30, 220), 2.0F);
    dl->AddRect(
        ImVec2(min_pt.x + size * 0.14F, min_pt.y + size * 0.28F),
        ImVec2(min_pt.x + size * 0.74F, min_pt.y + size * 0.84F),
        color, 2.0F, 0, 1.7F);
}

inline void draw_panel_right_icon(ImDrawList* dl, ImVec2 min_pt, float size, ImU32 color) {
    dl->AddRect(
        ImVec2(min_pt.x + size * 0.14F, min_pt.y + size * 0.18F),
        ImVec2(min_pt.x + size * 0.86F, min_pt.y + size * 0.82F),
        color, 2.0F, 0, 1.6F);
    dl->AddLine(
        ImVec2(min_pt.x + size * 0.58F, min_pt.y + size * 0.18F),
        ImVec2(min_pt.x + size * 0.58F, min_pt.y + size * 0.82F),
        color, 1.6F);
}

} // namespace desktop::ui::icons
