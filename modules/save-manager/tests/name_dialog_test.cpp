#include "paper.hpp"

#include <array>
#include <cassert>
#include <iostream>

namespace {
using framework::gui::NameDialogResult;
constexpr char button[] = "Create New Group";

struct Fixture {
    std::array<char, 128> draft{};
    std::string popup;
    ImVec2 trigger{};
    NameDialogResult result = NameDialogResult::idle;

    void frame() {
        ImGui::NewFrame();
        {
            const framework::gui::PaperDialog dialog("##host", "##new_save", "Save Manager", 400.f, {},
                                                     framework::gui::PaperBacking::clipboard);
            if (dialog) {
                const framework::gui::PaperSettingsBody body("##settings", 240.f, 4.f);
                popup = "###dt_name_dialog_" + std::to_string(ImGui::GetID(button));
                result = framework::gui::paper_name_dialog(button, "Name the new Group", "Group name", "Create",
                                                           draft.data(), draft.size());
                if (result == NameDialogResult::idle) {
                    const auto lo = ImGui::GetItemRectMin();
                    const auto hi = ImGui::GetItemRectMax();
                    trigger = {(lo.x + hi.x) / 2, (lo.y + hi.y) / 2};
                }
            }
        }
        ImGui::Render();
    }

    void click(ImVec2 point) {
        auto& io = ImGui::GetIO();
        io.AddMousePosEvent(point.x, point.y);
        frame();
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        frame();
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        frame();
    }

    void click_action(const char* label) {
        auto* window = ImGui::FindWindowByName(popup.c_str());
        assert(window && window->Active);
        const auto id = window->GetID(label);
        float x = window->DC.CursorStartPos.x + 6.f;
        if (std::string_view(label) == "Create")
            x += ImGui::CalcTextSize("Cancel").x + 2 * ImGui::GetStyle().FramePadding.x + ImGui::GetStyle().ItemSpacing.x;
        float first = 0.f;
        float last = 0.f;
        for (float y = window->DC.CursorStartPos.y; y < window->InnerRect.Max.y; y += 3.f) {
            ImGui::GetIO().AddMousePosEvent(x, y);
            frame();
            if (ImGui::GetCurrentContext()->HoveredId != id) continue;
            if (first == 0.f) first = y;
            last = y;
        }
        assert(first != 0.f && "Could not find the name dialog action");
        click({x, (first + last) / 2});
    }

    void enter(const char* text) {
        frame(); // Apply the input's focus request from the opening frame.
        ImGui::GetIO().AddInputCharactersUTF8(text);
        frame();
        assert(std::string_view(draft.data()) == text);
    }
};
}

int main() {
    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = {1000, 700};
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    io.Fonts->AddFontDefault();

    Fixture dialog;
    dialog.frame();
    dialog.frame();
    dialog.click(dialog.trigger);
    assert(dialog.result == NameDialogResult::open);
    dialog.enter("Discard this");
    dialog.click_action("Cancel");
    assert(dialog.result == NameDialogResult::canceled && dialog.draft[0] == '\0');
    dialog.frame();
    dialog.click(dialog.trigger);
    assert(dialog.result == NameDialogResult::open && dialog.draft[0] == '\0');
    dialog.enter("Mining career");
    dialog.click_action("Create");
    assert(dialog.result == NameDialogResult::confirmed && std::string_view(dialog.draft.data()) == "Mining career");
    ImGui::DestroyContext();
    std::cout << "Linked Saves naming dialog opened, accepted text, canceled, and confirmed inside Save Manager.\n";
}
