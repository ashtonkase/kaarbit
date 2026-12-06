---
name: imgui-visual-qa
description: Enforces strict visual design, spacing, and live screenshot verification for Dear ImGui desktop UI changes.
---

# ImGui Visual QA Protocol

## Hard Rules (Before Writing Code)
1. **8px Grid Only:** All padding, margins, and gaps must be multiples of 8px (`8, 16, 24, 32`) scaled by `dpi_scale`. Never use arbitrary magic numbers.
2. **Never Guess Widths:** Always compute available width via `ImGui::GetContentRegionAvail().x` before placing `SameLine()` controls. If a row exceeds available width, wrap to a new line—never clip.
3. **One Visual Hierarchy:** Every screen gets ONE primary blue CTA (`#2563EB`). Secondary actions use subtle dark fills with 1px borders.
4. **No Raw Text Buttons:** Every clickable action must have visible padding (`FramePadding`), a hover state, and clear hit bounds.

## Mandatory Screenshot Verification Gate (Zero Exceptions)
You are NOT allowed to finish a UI task based on CTest alone. After `cmake --build --preset release` succeeds:
1. Launch `kaarbit-desktop.exe` in the background.
2. Capture a screenshot of the active window to `build/ui_check.png` using PowerShell (`System.Drawing.Graphics.CopyFromScreen`).
3. Inspect `build/ui_check.png` directly and verify:
   - Zero clipped text or cut-off controls (especially the bottom player bar and form right edges).
   - Zero overlapping elements or duplicate pills.
   - Cover art maintains exact aspect ratio with crisp rendering.
   - Brand logo and primary CTAs are immediately legible.
4. If ANY defect is visible in `build/ui_check.png`, fix it, rebuild, and re-screenshot until clean.
5. Close `kaarbit-desktop.exe` and delete `build/ui_check.png` before reporting completion.