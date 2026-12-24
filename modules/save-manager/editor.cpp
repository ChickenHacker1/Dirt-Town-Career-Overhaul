#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <modloader.h>

#include "editor.hpp"
#include "core.hpp"
#include "framework/gui/editor.hpp"
#include "dropdown.hpp"
#include "gui.hpp"

#include <algorithm>
#include <cstring>
#include <stdexcept>

namespace linked_saves::editor {
namespace {
namespace gui = framework::gui;
constexpr char mod_id[] = "save_manager";
constexpr char panel_title[] = "Linked Saves###linked_saves_editor";
constexpr uintptr_t filename_offset = 0x5D20;
constexpr uint32_t toolbar_call = 0xB32DDC, toolbar_rva = 0xB13D90;
constexpr uint32_t spacing_call = 0xB1483D, spacing_rva = 0x18493C0;
constexpr uint32_t input_call = 0x9F33A9, input_rva = 0x9A3A90;
constexpr uint32_t button_rva = 0x137AAF0;
constexpr uint32_t push_style_rva = 0x1376C50, pop_style_rva = 0x1376C90;
constexpr uint32_t context_rva = 0x22BA728;

using Toolbar = bool (*)(uintptr_t, uintptr_t, uintptr_t, float);
using Spacing = void (*)(float, float);
using Input = bool (*)(uint32_t*, uintptr_t, uintptr_t, uintptr_t);
using Button = bool (*)(const char*, int, bool, float, uintptr_t, int);

const MLApi* loader;
fs::path (*profile_path)();
void (*groups_changed)();
void *original_toolbar, *original_spacing, *original_input;
Button stock_button;
void (*push_style)();
void (*pop_style)();
bool installed;
thread_local bool button_pending;

struct Group {
    Id id;
    std::string label;
    std::vector<std::string> maps;
};

struct State {
    uintptr_t site = 0;
    int frame = -1;
    bool open = false;
    fs::path filename, profile, map;
    Id membership;
    std::optional<size_t> selected;
    std::vector<Group> groups;
    std::string error;
};
State state;

void report(const char* message) {
    state.error = message;
    if (loader->Log) loader->Log(mod_id, "Map editor: %s", message);
}

fs::path map_filename(uintptr_t site) {
    struct String { const char* data; size_t size; } field{};
    SIZE_T bytes = 0;
    if (!ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(site + filename_offset),
                           &field, sizeof field, &bytes) || bytes != sizeof field ||
        !field.data || !field.size || field.size > 32767) return {};
    std::string filename(field.size, '\0');
    if (!ReadProcessMemory(GetCurrentProcess(), field.data, filename.data(), filename.size(), &bytes) ||
        bytes != filename.size() || filename.find('\0') != filename.npos) return {};
    return fs::u8path(filename).lexically_normal();
}

void reload() {
    state.profile = profile_path();
    state.map.clear();
    state.membership.clear();
    state.selected.reset();
    state.groups.clear();
    state.error.clear();
    if (state.profile.empty()) throw std::runtime_error("Could not identify the active Dirt Town profile.");
    const Registry registry(state.profile);
    state.map = registry.editable_map(state.filename);
    if (state.map.empty()) return;
    std::map<Id, size_t> indices;
    for (const auto& member : registry.members()) {
        const auto index = indices.try_emplace(member.group, state.groups.size());
        if (index.second) state.groups.push_back({member.group, {}, {}});
        state.groups.at(index.first->second).maps.push_back(member.map.stem().u8string());
        if (_wcsicmp(member.map.c_str(), state.map.c_str()) == 0) state.membership = member.group;
    }
    for (auto& group : state.groups) {
        group.label = group.maps.front();
        if (group.maps.size() > 1) group.label += " (" + std::to_string(group.maps.size()) + " maps)";
    }
}

void save_group(const Id& group) {
    try {
        Registry registry(profile_path());
        const auto map = registry.editable_map(map_filename(state.site));
        if (map.empty() || _wcsicmp(map.c_str(), state.map.c_str()) != 0 ||
            _wcsicmp(registry.profile.c_str(), state.profile.c_str()) != 0)
            throw std::runtime_error("The editable map changed. Reopen Linked Saves.");
        registry.add_map(map, group);
        if (groups_changed) groups_changed();
        reload();
    } catch (const std::exception& error) { report(error.what()); }
}

void draw_panel() {
    struct Style {
        Style() { push_style(); }
        ~Style() { pop_style(); }
    } style;
    constexpr gui::editor::PanelLayout layout{{3.f, 4.f}, {27.f, 17.f}, {19.f, 10.f}, true};
    const gui::editor::FloatingPanel panel(panel_title, state.open, layout, gui::editor::PanelAppearance::host);
    if (!panel) return;
    if (!state.error.empty()) {
        ImGui::TextWrapped("%s", state.error.c_str());
        return;
    }
    if (state.map.empty()) {
        ImGui::TextWrapped("Save this map as a local site, then reopen Linked Saves.");
        return;
    }
    ImGui::TextUnformatted(state.map.stem().u8string().c_str());
    if (!state.membership.empty()) {
        ImGui::TextUnformatted("Maps in this group");
        for (const auto& group : state.groups) {
            if (group.id != state.membership) continue;
            for (const auto& map : group.maps) ImGui::BulletText("%s", map.c_str());
            break;
        }
        return;
    }
    if (ImGui::Button("Create group")) {
        save_group({});
        return;
    }
    if (state.groups.empty()) return;
    ImGui::Separator();
    ImGui::TextUnformatted("Existing group");
    ImGui::SetNextItemWidth(-FLT_MIN);
    {
        gui::Dropdown groups("##linked_save_group", state.selected
            ? state.groups[*state.selected].label.c_str() : "Choose a group");
        if (groups)
            for (size_t index = 0; index < state.groups.size(); ++index)
                if (groups.option(static_cast<int>(index), state.groups[index].label.c_str(), state.selected == index))
                    state.selected = index;
    }
    ImGui::BeginDisabled(!state.selected);
    const bool join = ImGui::Button("Join group");
    ImGui::EndDisabled();
    if (join && state.selected) {
        const auto group = state.groups[*state.selected].id;
        save_group(group);
    }
}

void insert_button(float offset, float spacing) {
    reinterpret_cast<Spacing>(original_spacing)(offset, spacing);
    gui::editor::insert_toolbar_button(button_pending, offset, spacing, [] {
        if (!stock_button("Linked Saves", 0, state.open, 0.7f, 0, 0)) return;
        state.open = !state.open;
        if (state.open) {
            try { reload(); }
            catch (const std::exception& error) { report(error.what()); }
        }
    });
}

bool draw_toolbar(uintptr_t site, uintptr_t settings, uintptr_t tools, float height) {
    const auto next = reinterpret_cast<Toolbar>(original_toolbar);
    if (!installed || !site || !tools) return next(site, settings, tools, height);
    const gui::FrameScope frame(gui::capture(*loader));
    if (!frame || !frame.has_window()) return next(site, settings, tools, height);
    const int current = ImGui::GetFrameCount();
    try {
        auto filename = map_filename(site);
        if (state.site != site || state.filename != filename || current > state.frame + 1) {
            state = {};
            state.filename = std::move(filename);
            state.site = site;
        }
    } catch (const std::exception& error) {
        state = {};
        report(error.what());
        return next(site, settings, tools, height);
    }
    state.frame = current;
    button_pending = true;
    const bool finished = next(site, settings, tools, height);
    button_pending = false;
    if (finished) state.open = false;
    if (state.open) {
        try { draw_panel(); }
        catch (const std::exception& error) { report(error.what()); }
    }
    return finished;
}

bool filter_input(uint32_t* type, uintptr_t window, uintptr_t third, uintptr_t fourth) {
    const bool handled = reinterpret_cast<Input>(original_input)(type, window, third, fourth);
    if (installed && state.open && type && *type >= 0x400 && *type <= 0x403) {
        const auto* context = *reinterpret_cast<ImGuiContext* const*>(loader->game + context_rva);
        // Dirt Town has already sent the pointer event to ImGui.
        if (context && context->FrameCount == state.frame) *type = 0;
    }
    return handled;
}
}

bool initialize(const MLApi& api, fs::path (*profile)(), void (*changed)()) {
    static_assert(IMGUI_VERSION_NUM == 19290 && offsetof(ImGuiContext, FrameCount) == 4);
    constexpr uint8_t button_signature[]{0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x55,0x57,0x56,0x53};
    constexpr uint8_t push_signature[]{0x48,0x83,0xEC,0x28,0xE8,0xB7,0xDC,0x4B,0x00};
    constexpr uint8_t pop_signature[]{0x48,0x83,0xEC,0x38,0xC5,0xF8,0x11,0x74,0x24,0x20};
    if (std::memcmp(api.game + button_rva, button_signature, sizeof button_signature) ||
        std::memcmp(api.game + push_style_rva, push_signature, sizeof push_signature) ||
        std::memcmp(api.game + pop_style_rva, pop_signature, sizeof pop_signature)) return false;
    loader = &api;
    profile_path = profile;
    groups_changed = changed;
    stock_button = reinterpret_cast<Button>(api.game + button_rva);
    push_style = reinterpret_cast<void (*)()>(api.game + push_style_rva);
    pop_style = reinterpret_cast<void (*)()>(api.game + pop_style_rva);
    installed = api.HookCall(mod_id, toolbar_call, toolbar_rva, reinterpret_cast<void*>(&draw_toolbar), &original_toolbar) &&
                api.HookCall(mod_id, spacing_call, spacing_rva, reinterpret_cast<void*>(&insert_button), &original_spacing) &&
                api.HookCall(mod_id, input_call, input_rva, reinterpret_cast<void*>(&filter_input), &original_input);
    return installed;
}
}
