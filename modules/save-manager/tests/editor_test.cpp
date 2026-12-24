#include "../editor.cpp"

#include <array>
#include <cassert>
#include <fstream>
#include <iostream>

namespace linked_saves::editor {
namespace {
fs::path profile;
bool toggle_panel;
unsigned button_calls;

struct TestSite {
    std::string filename;
    alignas(uintptr_t) std::array<unsigned char, filename_offset + 32> data{};

    void select(const fs::path& map) {
        filename = map.u8string();
        struct { const char* data; size_t size; } native{filename.c_str(), filename.size()};
        std::memcpy(data.data() + filename_offset, &native, sizeof native);
    }
};

bool draw_button(const char* label, int, bool, float, uintptr_t, int) {
    assert(std::string_view(label) == "Linked Saves");
    ++button_calls;
    ImGui::Button(label);
    return std::exchange(toggle_panel, false);
}

bool stock_toolbar(uintptr_t, uintptr_t, uintptr_t, float) {
    ImGui::SetNextWindowPos({0, 710});
    ImGui::SetNextWindowSize({900, 40});
    ImGui::Begin("Stock toolbar", nullptr, ImGuiWindowFlags_NoTitleBar);
    ImGui::Button("Mission");
    insert_button(0.f, 6.f);
    ImGui::Button("Cash Control");
    insert_button(0.f, 6.f);
    ImGui::Button("Pricing");
    ImGui::End();
    return false;
}

void frame(const TestSite& site, bool open = false) {
    toggle_panel = open;
    const auto before = button_calls;
    ImGui::NewFrame();
    assert(!draw_toolbar(reinterpret_cast<uintptr_t>(site.data.data()), 0, 1, 0.f));
    ImGui::Render();
    assert(button_calls == before + 1);
}

void click(const TestSite& site, const char* label) {
    auto* window = ImGui::FindWindowByName(panel_title);
    assert(window && window->Active);
    const auto id = window->GetID(label);
    auto& io = ImGui::GetIO();
    for (float y = window->DC.CursorStartPos.y; y < window->InnerRect.Max.y; y += 3.f) {
        io.AddMousePosEvent(window->DC.CursorStartPos.x + 5.f, y);
        frame(site);
        if (ImGui::GetHoveredID() != id) continue;
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        frame(site);
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        frame(site);
        return;
    }
    assert(false && "Editor panel control was not clickable");
}

void test() {
    profile = fs::absolute("build/editor-fixtures") / fs::u8path(new_id());
    fs::create_directories(profile);
    profile = fs::canonical(profile);
    Registry registry(profile);
    const auto quarry = profile / L"sites/Quarry/Quarry.toml";
    const auto valley = profile / L"sites/River Valley/River Valley.toml";
    const auto outside = profile / L"workshop/Ridge/Ridge.toml";
    for (const auto& map : {quarry, valley, outside}) fs::create_directories(map.parent_path());
    std::ofstream(valley) << "# native map contents\n";
    std::ofstream(outside) << "# workshop map\n";

    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = {1080, 750};
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    io.Fonts->AddFontDefault();
    MLApi api{};
    api.ImGui = +[](MLImGui* gui) -> int {
        gui->context = ImGui::GetCurrentContext();
        ImGui::GetAllocatorFunctions(&gui->alloc, &gui->free, &gui->user);
        return 1;
    };
    loader = &api;
    profile_path = +[] { return profile; };
    installed = true;
    stock_button = &draw_button;
    push_style = pop_style = +[] {};
    original_toolbar = reinterpret_cast<void*>(&stock_toolbar);
    original_spacing = reinterpret_cast<void*>(static_cast<Spacing>(&ImGui::SameLine));

    TestSite site;
    site.select(quarry);
    frame(site, true);
    assert(state.open && state.map.empty() && registry.members().empty());
    std::ofstream(quarry) << "# native map contents\n";
    frame(site, true);
    frame(site, true);
    frame(site);
    assert(state.map == quarry && registry.members().empty());
    click(site, "Create group");
    const auto first = registry.members().at(0);
    assert(valid_id(first.group) && valid_id(first.id) && state.membership == first.group);
    const auto run = registry.start(first.group, first.id);

    site.select(valley);
    frame(site, true);
    frame(site);
    assert(state.open && state.groups.size() == 1 && state.groups.front().label == "Quarry" && !state.selected);
    state.selected = 0; // Choose the existing group before committing the change.
    click(site, "Join group");
    const auto members = registry.members();
    assert(members.size() == 2 && members[1].map == valley && members[1].group == first.group &&
           members[1].id != first.id && state.membership == first.group);
    assert(registry.read().at(run).slots.size() == 1); // Nothing has opened Valley yet.
    registry.begin_visit(run, members[1].id);
    assert(registry.read().at(run).slots.at(members[1].id).started);
    std::ifstream unchanged(valley);
    std::string content;
    std::getline(unchanged, content);
    assert(content == "# native map contents");

    site.select(outside);
    frame(site, true);
    assert(state.open && state.map.empty() && registry.members().size() == 2);
    ImGui::DestroyContext();
}
}
}

int main() {
    linked_saves::editor::test();
    std::cout << "Linked Saves map editor create, join, reload, and local map checks passed.\n";
}
