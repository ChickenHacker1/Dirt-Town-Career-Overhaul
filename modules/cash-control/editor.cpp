#define NOMINMAX
#include <windows.h>
#include <modloader.h>

#include "editor.hpp"
#include "wallets.hpp"
#include "framework/session_log.hpp"
#include "framework/release_features.hpp"
#include "framework/gui/editor.hpp"
#include "framework/gui/gui.hpp"
#include "framework/native_site.hpp"

#include <array>
#include <cstring>
#include <stdexcept>
#include <utility>

namespace cash_control {
namespace {
namespace fs = std::filesystem;
namespace gui = framework::gui;
constexpr char mod_id[] = "cash_control";
constexpr uint32_t toolbar_call = 0xB32DDC;
constexpr uint32_t toolbar_rva = 0xB13D90;
constexpr uint32_t insert_call = 0xB1483D;
constexpr uint32_t same_line_rva = 0x18493C0;
constexpr uint32_t input_call = 0x9F33A9;
constexpr uint32_t input_rva = 0x9A3A90;
constexpr uint32_t button_rva = 0x137AAF0;
constexpr uint32_t push_style_rva = 0x1376C50;
constexpr uint32_t pop_style_rva = 0x1376C90;
constexpr uint32_t imgui_context_rva = 0x22BA728;

using Toolbar = bool (*)(uintptr_t, uintptr_t, uintptr_t, float);
using SameLine = void (*)(float, float);
using Button = bool (*)(const char*, int, bool, float, uintptr_t, int);
using Input = bool (*)(uint32_t*, uintptr_t, uintptr_t, uintptr_t);

const MLApi* loader;
void* original_toolbar;
void* original_same_line;
void* original_input;
Button stock_button;
void (*push_style)();
void (*pop_style)();
bool installed;
bool use_vehicle_groups;
thread_local bool toolbar_button_pending;

struct Editor {
    uintptr_t site = 0;
    fs::path filename, local_map;
    int frame = -1;
    bool open = false;
    bool readable = false;
    MapCash loaded;
    bool enabled = false;
    std::array<char, cash_group_limit + 1> group{};
    std::string vehicle_group;
    GroupCashEdit group_cash;
    double map_starting_cash = 0;
    double starting_cash = 0;
    std::string group_error;
    std::string error;
};
Editor editor;

struct EditorStyle {
    EditorStyle() { push_style(); }
    ~EditorStyle() { pop_style(); }
};

void select_cash_group() {
    if (!valid_cash_group(editor.group.data())) return;
    const auto key = group_key(editor.group.data(), editor.vehicle_group);
    if (editor.group_cash.key == key) return;
    const auto amount = read_group_cash(editor.local_map, key);
    if (editor.group_cash.key.empty()) editor.map_starting_cash = editor.starting_cash;
    editor.group_cash = {key, amount, amount.value_or(editor.map_starting_cash)};
    editor.starting_cash = editor.group_cash.starting_cash;
}

void open_settings() {
    editor.open = true;
    editor.readable = false;
    editor.group_error.clear();
    editor.error.clear();
    try {
        editor.loaded = read_map_cash(editor.local_map);
        editor.enabled = editor.loaded.enabled;
        editor.map_starting_cash = editor.loaded.starting_cash;
        editor.starting_cash = editor.loaded.starting_cash;
        if constexpr (framework::release_features::linked_maps) {
            editor.group.fill('\0');
            editor.loaded.group.copy(editor.group.data(), editor.group.size() - 1);
            editor.vehicle_group = use_vehicle_groups ? vehicle_cash_group(editor.site) : std::string{};
            editor.group_cash = {};
            select_cash_group();
        }
        editor.readable = true;
    } catch (const std::exception& error) {
        editor.error = error.what();
    }
}

void save_settings() {
    const auto map = pricing_site::local_map(pricing_site::native_filename(editor.site), pricing_site::local_root());
    if (map.empty() || map != editor.local_map) throw std::runtime_error("The editable map changed. Reopen Cash Control.");
    if constexpr (framework::release_features::linked_maps) {
        const auto vehicle_group = use_vehicle_groups ? vehicle_cash_group(editor.site) : std::string{};
        if (group_key(editor.group.data(), vehicle_group) != editor.group_cash.key)
            throw std::runtime_error("The map's cash group changed. Reopen Cash Control.");
        const bool grouped = !editor.group_cash.key.empty();
        const auto individual_amount = grouped ? editor.map_starting_cash : editor.starting_cash;
        editor.group_cash.starting_cash = editor.starting_cash;
        save_map_cash(map, editor.loaded, {editor.enabled, editor.group.data(), individual_amount}, editor.group_cash);
    } else {
        auto draft = editor.loaded;
        draft.enabled = editor.enabled;
        draft.starting_cash = editor.starting_cash;
        save_map_cash(map, editor.loaded, draft);
    }
    editor.open = false;
}

void draw_settings() {
    const EditorStyle style;
    constexpr gui::editor::PanelLayout layout{{3.f, 4.f}, {28.f, 20.f}, {20.f, 10.f}, true};
    const gui::editor::FloatingPanel panel("Cash Control###cash_control_editor", editor.open, layout,
                                          gui::editor::PanelAppearance::host);
    if (!panel) return;

    if (editor.readable) {
        ImGui::Checkbox("Enable Cash Control for this map", &editor.enabled);
        if constexpr (framework::release_features::linked_maps) {
            ImGui::TextUnformatted("Cash group (optional)");
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::InputTextWithHint("##cash_group", "Enter a group name", editor.group.data(), editor.group.size())) {
                try {
                    select_cash_group();
                    editor.group_error.clear();
                } catch (const std::exception& error) {
                    editor.group_error = error.what();
                }
            }
            ImGui::TextWrapped("Use the same group name on each enabled map that should share cash.");
        }

        ImGui::TextUnformatted("Starting cash");
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::PushItemFlag(ImGuiItemFlags_LiveEditOnInputScalar, true);
        ImGui::InputDouble("##starting_cash", &editor.starting_cash, 0., 0., "%.2f", ImGuiInputTextFlags_CharsScientific);
        ImGui::PopItemFlag();
        ImGui::TextWrapped("Applied once, when this map's wallet is first created.");
        if constexpr (framework::release_features::linked_maps) {
            if (!editor.group_cash.key.empty())
                ImGui::TextWrapped("Changing starting cash here changes it for all maps in this group.");
        }
        const bool valid_group = !framework::release_features::linked_maps || valid_cash_group(editor.group.data());
        const bool valid_amount = valid_starting_cash(editor.starting_cash);
        if (!valid_group) ImGui::TextWrapped("Use letters, numbers, hyphens, or underscores in the group name.");
        if (!valid_amount) ImGui::TextWrapped("Enter a finite starting amount of zero or more.");
        if (!editor.group_error.empty()) ImGui::TextWrapped("%s", editor.group_error.c_str());
        ImGui::BeginDisabled(!valid_group || !valid_amount || !editor.group_error.empty());
        const bool save = ImGui::Button("Save cash settings");
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (save) {
            try {
                save_settings();
            } catch (const std::exception& error) {
                editor.error = error.what();
                framework::log(framework::LogLevel::warning, "cash editor", "%s", error.what());
            }
        }
    }
    if (ImGui::Button(editor.readable ? "Cancel" : "Close")) editor.open = false;
    if (!editor.error.empty()) ImGui::TextWrapped("%s", editor.error.c_str());
}

void insert_button(float offset, float spacing) noexcept {
    const auto same_line = reinterpret_cast<SameLine>(original_same_line);
    same_line(offset, spacing);
    if (!toolbar_button_pending || editor.local_map.empty()) return;
    // Another mod can call this hook again to space its own toolbar button.
    toolbar_button_pending = false;
    if (stock_button("Cash Control", 0, editor.open, 0.7f, 0, 0)) {
        if (editor.open) editor.open = false;
        else open_settings();
    }
    ImGui::SameLine(offset, spacing);
}

bool draw_toolbar(uintptr_t site, uintptr_t settings, uintptr_t tools, float height) noexcept {
    const auto original = reinterpret_cast<Toolbar>(original_toolbar);
    if (!installed || !site || !tools) return original(site, settings, tools, height);
    const gui::FrameScope frame(gui::capture(*loader));
    if (!frame || !frame.has_window()) return original(site, settings, tools, height);

    const int current_frame = ImGui::GetFrameCount();
    try {
        auto filename = pricing_site::native_filename(site);
        if (site != editor.site || filename != editor.filename || current_frame > editor.frame + 1) {
            editor = {};
            editor.site = site;
            editor.filename = std::move(filename);
        }
        // A newly created map may have a name before the editor writes its first save.
        if (editor.local_map.empty() && !editor.filename.empty())
            editor.local_map = pricing_site::local_map(editor.filename, pricing_site::local_root());
    } catch (const std::exception& error) {
        editor = {};
        framework::log(framework::LogLevel::warning, "cash editor", "%s", error.what());
    }
    editor.frame = current_frame;
    toolbar_button_pending = true;
    const bool finished = original(site, settings, tools, height);
    toolbar_button_pending = false;
    if (finished) editor.open = false;
    if (editor.open) {
        try {
            draw_settings();
        } catch (const std::exception& error) {
            editor.open = false;
            framework::log(framework::LogLevel::error, "cash editor", "%s", error.what());
        }
    }
    return finished;
}

bool filter_input(uint32_t* type, uintptr_t window, uintptr_t third, uintptr_t fourth) noexcept {
    const bool handled = reinterpret_cast<Input>(original_input)(type, window, third, fourth);
    if (!installed || !editor.open || !type) return handled;
    const auto* context = *reinterpret_cast<ImGuiContext* const*>(loader->game + imgui_context_rva);
    if (!context || context->FrameCount != editor.frame) return handled;
    // The editor already forwarded these events to ImGui before the terrain tools process them.
    const bool pointer = *type >= 0x400 && *type <= 0x403;
    const bool typing = context->IO.WantTextInput && *type >= 0x300 && *type <= 0x303;
    if (pointer || typing) *type = 0;
    return handled;
}
} // namespace

bool initialize_editor(const MLApi& api, bool reuse_vehicle_groups) {
    static_assert(IMGUI_VERSION_NUM == 19290);
    static_assert(offsetof(ImGuiContext, FrameCount) == 4);
    constexpr uint8_t button_sig[]{0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x55,0x57,0x56,0x53};
    constexpr uint8_t push_sig[]{0x48,0x83,0xEC,0x28,0xE8,0xB7,0xDC,0x4B,0x00};
    constexpr uint8_t pop_sig[]{0x48,0x83,0xEC,0x38,0xC5,0xF8,0x11,0x74,0x24,0x20};
    if (std::memcmp(api.game + button_rva, button_sig, sizeof button_sig) ||
        std::memcmp(api.game + push_style_rva, push_sig, sizeof push_sig) ||
        std::memcmp(api.game + pop_style_rva, pop_sig, sizeof pop_sig)) return false;

    loader = &api;
    use_vehicle_groups = reuse_vehicle_groups;
    stock_button = reinterpret_cast<Button>(api.game + button_rva);
    push_style = reinterpret_cast<void (*)()>(api.game + push_style_rva);
    pop_style = reinterpret_cast<void (*)()>(api.game + pop_style_rva);
    installed = api.HookCall(mod_id, toolbar_call, toolbar_rva,
                             reinterpret_cast<void*>(&draw_toolbar), &original_toolbar) &&
        api.HookCall(mod_id, insert_call, same_line_rva, reinterpret_cast<void*>(&insert_button), &original_same_line) &&
        api.HookCall(mod_id, input_call, input_rva, reinterpret_cast<void*>(&filter_input), &original_input);
    return installed;
}
} // namespace cash_control
