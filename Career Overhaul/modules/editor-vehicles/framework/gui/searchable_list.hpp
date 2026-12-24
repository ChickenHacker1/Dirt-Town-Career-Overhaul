#pragma once

#include <imgui.h>
#include <imgui_internal.h>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace framework::gui::editor {

struct SearchListItem {
    std::string_view id;
    std::string_view label;
};

inline bool search_list_matches(const SearchListItem& item, const char* query) {
    if (!*query) return true;
    return ImStristr(item.label.data(), item.label.data() + item.label.size(), query, nullptr) ||
           ImStristr(item.id.data(), item.id.data() + item.id.size(), query, nullptr);
}

inline std::optional<std::string_view> searchable_list(const char* id, const char* hint, char* query,
        size_t query_size, const std::vector<SearchListItem>& items, std::string_view selected,
        bool reset_scroll = false, int visible_rows = 8) {
    ImTextInitClassifiers(); // The editor can supply an atlas from another ImGui instance.
    ImGui::PushID(id);
    ImGui::SetNextItemWidth(-1.f);
    const bool edited = ImGui::InputTextWithHint("##search", hint, query, query_size);
    std::vector<const SearchListItem*> results;
    results.reserve(items.size());
    for (const auto& item : items) {
        if (search_list_matches(item, query)) results.push_back(&item);
    }

    std::optional<std::string_view> choice;
    const float height = (visible_rows > 0 ? visible_rows : 1) * ImGui::GetTextLineHeightWithSpacing();
    if (ImGui::BeginChild("##results", {0.f, height}, ImGuiChildFlags_Borders)) {
        if (edited || reset_scroll) ImGui::SetScrollY(0.f);
        if (results.empty()) ImGui::TextUnformatted("No matches");
        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>(results.size()));
        while (clipper.Step()) {
            for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
                const auto& item = *results[row];
                ImGui::PushID(item.id.data(), item.id.data() + item.id.size());
                if (ImGui::Selectable(std::string(item.label).c_str(), selected == item.id)) choice = item.id;
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
                    ImGui::BeginTooltip();
                    ImGui::TextUnformatted(item.id.data(), item.id.data() + item.id.size());
                    ImGui::EndTooltip();
                }
                ImGui::PopID();
            }
        }
    }
    ImGui::EndChild();
    ImGui::PopID();
    return choice;
}

}  // namespace framework::gui::editor
