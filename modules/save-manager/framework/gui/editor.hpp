#pragma once

#include <imgui.h>
#include <imgui_internal.h>
#include "paper.hpp"

#include <algorithm>
#include <cfloat>
#include <optional>
#include <utility>

namespace framework::gui::editor {

inline bool checkbox_with_tooltip(const char* label, bool* value, const char* tooltip) {
    const bool changed = ImGui::Checkbox(label, value);
    ImGui::SetItemTooltip("%s", tooltip);
    return changed;
}

// Call after forwarding the native toolbar's SameLine. Consume the flag before
// drawing so chained editor tools can forward the spacing hook again.
template<class Draw>
inline void insert_toolbar_button(bool& pending, float offset, float spacing, Draw draw) {
    if (!std::exchange(pending, false)) return;
    draw();
    ImGui::SameLine(offset, spacing);
}

enum class PanelAppearance { host, paper };

struct PanelLayout {
    ImVec2 initial_offset_em;
    ImVec2 initial_size_em;
    ImVec2 minimum_size_em;
    bool fit_to_viewport = false;
};

// Keep the scope alive while drawing the window's contents.
class FloatingPanel {
public:
    FloatingPanel(const char* title, bool& open, const PanelLayout& layout,
                  PanelAppearance appearance = PanelAppearance::paper) {
        if (appearance == PanelAppearance::paper) paper_.emplace(PaperTypography{}, PaperSpacing::host);
        else ImTextInitClassifiers(); // The host atlas belongs to the game's copy of ImGui.
        const float em = ImGui::GetFontSize();
        const auto& viewport = *ImGui::GetMainViewport();
        ImVec2 offset = {layout.initial_offset_em.x * em, layout.initial_offset_em.y * em};
        ImVec2 size = {layout.initial_size_em.x * em, layout.initial_size_em.y * em};
        ImVec2 minimum = {layout.minimum_size_em.x * em, layout.minimum_size_em.y * em};
        ImVec2 maximum = {FLT_MAX, FLT_MAX};
        if (layout.fit_to_viewport) {
            const auto& padding = ImGui::GetStyle().DisplayWindowPadding;
            maximum = {std::max(1.f, viewport.WorkSize.x - padding.x),
                       std::max(1.f, viewport.WorkSize.y - padding.y)};
            minimum = {std::min(minimum.x, maximum.x), std::min(minimum.y, maximum.y)};
            size = {std::clamp(size.x, minimum.x, maximum.x), std::clamp(size.y, minimum.y, maximum.y)};
            offset = {std::clamp(offset.x, 0.f, maximum.x - size.x),
                      std::clamp(offset.y, 0.f, maximum.y - size.y)};
        }
        ImGui::SetNextWindowPos({viewport.WorkPos.x + offset.x, viewport.WorkPos.y + offset.y},
                                ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSize(size, ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSizeConstraints(minimum, maximum);
        draw_contents_ = ImGui::Begin(title, &open, ImGuiWindowFlags_NoDocking) && open;
        const ImVec2 pos = ImGui::GetWindowPos();
        const ImVec2 drawn_size = ImGui::GetWindowSize();
        blocks_pointer_ = ImGui::IsMouseHoveringRect(pos, {pos.x + drawn_size.x, pos.y + drawn_size.y}, false);
    }

    ~FloatingPanel() { ImGui::End(); }

    FloatingPanel(const FloatingPanel&) = delete;
    FloatingPanel& operator=(const FloatingPanel&) = delete;

    explicit operator bool() const { return draw_contents_; }
    bool blocks_pointer() const { return blocks_pointer_; }

private:
    std::optional<PaperStyle> paper_;
    bool draw_contents_;
    bool blocks_pointer_;
};

// End the scrolling body before drawing a one-row footer in the parent panel.
class PanelBody {
public:
    explicit PanelBody(const char* id)
        : visible_(ImGui::BeginChild(id, {0.f, -ImGui::GetFrameHeightWithSpacing()},
                                    ImGuiChildFlags_NavFlattened, ImGuiWindowFlags_NoBackground)) {}

    ~PanelBody() { ImGui::EndChild(); }

    PanelBody(const PanelBody&) = delete;
    PanelBody& operator=(const PanelBody&) = delete;

    explicit operator bool() const { return visible_; }

private:
    bool visible_;
};

struct FooterActions {
    bool left;
    bool right;
};

inline FooterActions footer_buttons(const char* left_label, const char* right_label, bool left_enabled = true) {
    const float right_edge = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
    const float right_width = ImGui::CalcTextSize(right_label, nullptr, true).x + 2.f * ImGui::GetStyle().FramePadding.x;
    ImGui::BeginDisabled(!left_enabled);
    const bool left = ImGui::Button(left_label);
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), right_edge - right_width));
    return {left, ImGui::Button(right_label)};
}

// Check after drawing the controls. The caller can block on freshly opened
// panels or during the tool's activation frame.
inline bool viewport_accepts_pointer(const ImGuiViewport& viewport, bool blocked) {
    const auto& io = ImGui::GetIO();
    return !blocked && !io.AppFocusLost && !io.WantCaptureMouse &&
           !ImGui::IsWindowHovered(ImGuiHoveredFlags_AnyWindow) && !ImGui::IsAnyItemActive() &&
           !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel) &&
           ImGui::IsMouseHoveringRect(viewport.Pos, {viewport.Pos.x + viewport.Size.x,
                                                     viewport.Pos.y + viewport.Size.y}, false) &&
           !ImGui::IsMouseDown(ImGuiMouseButton_Right) && !ImGui::IsMouseDown(ImGuiMouseButton_Middle);
}

struct FooterButton {
    const char* label;
    bool pressed = false;
};

// Draw after the stock controls in a native panel. When the contents are tall,
// leave the checkboxes in the scrollable flow after the last control.
template<class Checkbox>
inline FooterActions footer_checkboxes(const char* left_label, bool& left_value,
                                       const char* right_label, bool& right_value, Checkbox checkbox,
                                       FooterButton* action = nullptr) {
    const auto* window = ImGui::GetCurrentWindowRead();
    const auto cursor = ImGui::GetCursorScreenPos();
    const auto& style = ImGui::GetStyle();
    const float height = ImGui::GetFrameHeight();
    const float label_offset = height + style.ItemInnerSpacing.x;
    const float left_width = label_offset + ImGui::CalcTextSize(left_label, nullptr, true).x;
    const float right_width = label_offset + ImGui::CalcTextSize(right_label, nullptr, true).x;
    const float right_edge = (std::min)(cursor.x + ImGui::GetContentRegionAvail().x,
                                       window->InnerRect.Max.x - window->WindowPadding.x);
    const float available = right_edge - cursor.x;
    const float action_width = action ? ImGui::CalcTextSize(action->label, nullptr, true).x + 2.f * style.FramePadding.x : 0.f;
    const bool action_same_row = action && left_width + style.ItemSpacing.x + action_width <= available;
    const float occupied = !action ? left_width :
        action_same_row ? left_width + style.ItemSpacing.x + action_width : action_width;
    const bool right_same_row = occupied + style.ItemSpacing.x + right_width <= available;
    const int extra_rows = (action && !action_same_row ? 1 : 0) + (!right_same_row ? 1 : 0);
    const float footer_height = height + extra_rows * ImGui::GetFrameHeightWithSpacing();
    const bool fixed_panel = !(window->Flags & ImGuiWindowFlags_AlwaysAutoResize) && window->Scroll.y == 0.f;
    if (fixed_panel) {
        const float bottom = window->InnerRect.Max.y - window->WindowPadding.y;
        ImGui::SetCursorScreenPos({cursor.x, (std::max)(cursor.y, bottom - footer_height)});
    }
    const bool left = checkbox(left_label, &left_value);
    if (action) {
        if (action_same_row) ImGui::SameLine();
        action->pressed = ImGui::Button(action->label);
    }
    if (right_same_row) ImGui::SameLine();
    const auto right_cursor = ImGui::GetCursorScreenPos();
    ImGui::SetCursorScreenPos({(std::max)(right_cursor.x, right_edge - right_width), right_cursor.y});
    return {left, checkbox(right_label, &right_value)};
}

}  // namespace framework::gui::editor
