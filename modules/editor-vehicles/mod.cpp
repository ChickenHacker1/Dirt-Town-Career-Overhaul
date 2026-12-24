#define NOMINMAX
#include "framework/gui/gui.hpp"
#include "framework/gui/searchable_list.hpp"
#include "framework/station_catalog.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <exception>
#include <filesystem>
#include <string>
#include <vector>

namespace {
namespace gui = framework::gui;
namespace editor_ui = gui::editor;

constexpr char mod_id[] = "editor_vehicles";
constexpr char version[] = "0.1.9";
constexpr char game_id[] = "8bc760ee0dcf";
constexpr uintptr_t editor_tool_offset = 0xFF8;
constexpr uintptr_t attachment_choice_offset = 0x19214;
constexpr uintptr_t vehicle_choice_offset = 0x19218;
constexpr int spawn_tool = 24;

constexpr uint32_t enter_editor_call = 0x9F12CA;
constexpr uint32_t enter_editor_target = 0x18403E0;
constexpr uint32_t tool_panel_call = 0xB32E20;
constexpr uint32_t tool_panel_target = 0xB1E7E0;
constexpr uint32_t spawn_hint_call = 0xB20CE1;
constexpr uint32_t spawn_hint_target = 0x13BE2D0;
constexpr uint32_t ground_click_call = 0x9F9D0A;
constexpr uint32_t ground_click_target = 0xB6AFC0;
constexpr uint32_t submit_machine_call = 0xB6B8B2;
constexpr uint32_t submit_edit_target = 0xEFF910;
constexpr uint32_t validate_item_call = 0xF0095D;
constexpr uint32_t replay_item_call = 0x7446AC;
constexpr uint32_t compare_item_target = 0x1CF2D10;
constexpr uint32_t assign_string_rva = 0xB3ED30;
constexpr uint32_t set_edit_tool_rva = 0xB3F0A0;
constexpr uintptr_t edit_tool_name_offset = 0x08;
constexpr uintptr_t edit_item_name_offset = 0x1F8;

constexpr uint32_t item_preview_call = 0x1046B5C;
constexpr uint32_t item_preview_target = 0xF8FBE0;
constexpr uint32_t preview_mesh_call = 0xF90E16;
constexpr uint32_t preview_mesh_target = 0xF7D020;
constexpr uint32_t copy_preview_model_call = 0xF90E3D;
constexpr uint32_t copy_preview_model_target = 0x1A0F700;
constexpr uint32_t preview_bounds_call = 0xF8FDB3;
constexpr uint32_t preview_bounds_target = 0xF59150;
constexpr uint32_t static_preview_draw_rva = 0xF2A160;
constexpr uint32_t static_preview_manager_rva = 0xF64950;
constexpr uint32_t loaded_mods_rva = 0x49A270;
constexpr uint32_t find_item_rva = 0x47A9F0;
constexpr uintptr_t placed_item_id_offset = 0x150;
constexpr uintptr_t installed_mod_stride = 0xE8;
constexpr uintptr_t installed_mod_root_offset = 0x60;
constexpr uintptr_t item_mod_id_offset = 0x20;
constexpr uintptr_t item_definition_offset = 0x60;
constexpr uintptr_t model_file_offset = 0x1B80;
constexpr uintptr_t model_axes_offset = 0x1C20;
constexpr uintptr_t vehicle_paint_colors_offset = 0x240;
constexpr uintptr_t vehicle_paint_list_offset = 0x268;
constexpr uintptr_t preview_paint_offset = 0x1A0;
constexpr uintptr_t preview_draw_offset = 0x50;

constexpr int temporary_vehicle_choice = 0; // A valid stock index, used only inside the ground-click call.

struct EditorState {
    uintptr_t site = 0;
    uintptr_t editor = 0;
    bool picker_drawn = false;
    char query[128]{};
    std::string armed_id;
    std::string armed_label;
};

const MLApi* loader;
framework::ReadStationCatalog read_catalog;
size_t stock_count;
EditorState state;
bool enabled;
thread_local bool in_tool_panel;
thread_local const char* click_model;
thread_local bool submitted_vehicle;

struct NativeString {
    const char* data;
    size_t size;

    std::string_view view(size_t limit) const {
        return data && size <= limit ? std::string_view(data, size) : std::string_view{};
    }
};
struct InstalledMods {
    uintptr_t first;
    size_t count;
};

struct WorkshopPreview {
    std::string mesh_path;
    const uint8_t* definition = nullptr;
};

struct PreviewBuild {
    const NativeString* item_id = nullptr;
    const uint8_t* vehicle_definition = nullptr;
};

struct PaintList {
    const void* begin;
    size_t count;
    size_t capacity;
};

struct PreviewPaint {
    float body_and_trim[6];
    float accent[3];
    uint32_t reserved;
    PaintList named_colors;
};

static_assert(offsetof(PreviewPaint, named_colors) == 0x28);

using Axes = std::array<int8_t, 3>;

struct alignas(32) DrawTransform {
    float axes[3][4];
    uint8_t padding[0x10];
    double position[4];
};

// The native static mesh functor uses only the allocation pointer in its
// 16-byte capture. Store the signed axis order in the remaining bytes.
struct PreviewCapture {
    const void* model;
    Axes axes;
};

using DrawPreview = void (*)(const PreviewCapture*, const void*, const int*, const DrawTransform*, void*);
using ManagePreview = bool (*)(PreviewCapture*, const PreviewCapture*, int);

struct PreviewDraw {
    PreviewCapture capture;
    ManagePreview manage;
    DrawPreview draw;
};

static_assert(offsetof(DrawTransform, position) == 0x40 && sizeof(DrawTransform) == 0x60);
static_assert(sizeof(PreviewCapture) == 0x10 && sizeof(PreviewDraw) == 0x20);

using EnterEditor = void* (*)();
using ToolPanel = void (*)(uintptr_t, uintptr_t, uintptr_t);
using Translate = const char* (*)(const char*);
using ApplyTool = void (*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, const void*, float);
using AssignString = void (*)(void*, const char*);
using SubmitEdit = void (*)(uintptr_t, uint8_t*);
using CompareItem = bool (*)(const NativeString*, const char*);
using CreatePreview = void (*)(uintptr_t, const uint8_t*, const NativeString*);
using LoadMesh = int (*)(uintptr_t, const NativeString*);
using CopyPreviewModel = void (*)(uint8_t*, const uint8_t*);
using PreviewBounds = void (*)(uintptr_t, uint8_t*);
using ReadLoadedMods = const InstalledMods* (*)();
using FindItem = const uint8_t* (*)(const InstalledMods*, const NativeString*);
void *original_enter, *original_panel, *original_hint, *original_click, *original_submit;
void *original_validate_item, *original_replay_item;
AssignString assign_string;
AssignString set_edit_tool;
void *original_create_preview, *original_load_mesh, *original_copy_preview_model, *original_preview_bounds;
DrawPreview draw_static_preview;
ManagePreview manage_static_preview;
ReadLoadedMods read_loaded_mods;
FindItem find_item;
thread_local PreviewBuild* preview_build;

int& field(uintptr_t editor, uintptr_t offset) {
    return *reinterpret_cast<int*>(editor + offset);
}

void cancel_placement() {
    state.armed_id.clear();
    state.armed_label.clear();
}

bool stock_choice_active(uintptr_t editor) {
    return field(editor, vehicle_choice_offset) >= 0 || field(editor, attachment_choice_offset) >= 0;
}

framework::StationCatalog equipment_catalog() {
    framework::StationCatalog catalog{};
    read_catalog(&catalog);
    if (!catalog.rows || catalog.count <= stock_count || catalog.count > 4096) return {};
    return catalog;
}

const framework::StationRow* find_modded_vehicle(std::string_view id) {
    if (!framework::valid_station_item_id(id)) return nullptr;
    const auto catalog = equipment_catalog();
    for (size_t index = stock_count; index < catalog.count; ++index) {
        const auto& row = catalog.rows[index];
        if (row.kind == framework::station_vehicle_kind && row.name && id == row.name) return &row;
    }
    return nullptr;
}

WorkshopPreview find_workshop_preview(const NativeString& model) {
    namespace fs = std::filesystem;
    constexpr size_t path_limit = 32767;
    if (!find_modded_vehicle(model.view(framework::station_item_id_limit))) return {};
    const auto* mods = read_loaded_mods();
    if (!mods || !mods->first || !mods->count || mods->count > (UINTPTR_MAX - mods->first) / installed_mod_stride) return {};
    const auto* item = find_item(mods, &model);
    if (!item) return {};
    const auto* definition = *reinterpret_cast<const uint8_t* const*>(item + item_definition_offset);
    if (!definition) return {};
    const auto file = reinterpret_cast<const NativeString*>(definition + model_file_offset)->view(path_limit);
    if (file.empty()) return {};
    const auto relative = fs::u8path(file).lexically_normal();
    if (relative.empty() || relative.has_root_path() || *relative.begin() == "..") return {};

    const auto owner = reinterpret_cast<const NativeString*>(item + item_mod_id_offset)->view(path_limit);
    if (owner.empty()) return {};
    for (size_t i = 0; i < mods->count; ++i) {
        const auto mod = mods->first + i * installed_mod_stride;
        if (reinterpret_cast<const NativeString*>(mod)->view(path_limit) != owner) continue;
        const auto root = reinterpret_cast<const NativeString*>(mod + installed_mod_root_offset)->view(path_limit);
        const auto mesh = (fs::u8path(root) / relative).lexically_normal();
        std::error_code error;
        if (mesh.is_absolute() && fs::is_regular_file(mesh, error)) return {mesh.generic_u8string(), definition};
        break;
    }
    return {};
}

void create_item_preview(uintptr_t site, const uint8_t* definition, const NativeString* name) {
    PreviewBuild build;
    if (enabled && definition) build.item_id = reinterpret_cast<const NativeString*>(definition + placed_item_id_offset);
    auto* previous = preview_build;
    preview_build = &build;
    reinterpret_cast<CreatePreview>(original_create_preview)(site, definition, name);
    preview_build = previous;
}

int load_preview_mesh(uintptr_t site, const NativeString* stock_mesh) {
    const auto original = reinterpret_cast<LoadMesh>(original_load_mesh);
    if (!preview_build || !preview_build->item_id || stock_mesh->size) return original(site, stock_mesh);
    WorkshopPreview workshop;
    try {
        workshop = find_workshop_preview(*preview_build->item_id);
    } catch (const std::exception& error) {
        if (loader->Log) loader->Log(mod_id, "Could not resolve the editor preview mesh: %s", error.what());
    }
    if (workshop.mesh_path.empty()) return original(site, stock_mesh);
    const NativeString mesh{workshop.mesh_path.c_str(), workshop.mesh_path.size()};
    const int index = original(site, &mesh);
    if (index >= 0) preview_build->vehicle_definition = workshop.definition;
    return index;
}

void copy_preview_model(uint8_t* destination, uint8_t* source) {
    const auto copy = reinterpret_cast<CopyPreviewModel>(original_copy_preview_model);
    if (!preview_build || !preview_build->vehicle_definition) {
        copy(destination, source);
        return;
    }

    // The game owns both paint lists. Its copy constructor deep-copies the borrowed
    // Workshop palette into the preview. Restore the editor's temporary source.
    struct RestorePaint {
        uint8_t* address;
        PreviewPaint original;
        ~RestorePaint() { std::memcpy(address, &original, sizeof original); }
    };
    RestorePaint paint{source + preview_paint_offset, {}};
    std::memcpy(&paint.original, paint.address, sizeof paint.original);
    auto replacement = paint.original;
    const auto* vehicle = preview_build->vehicle_definition;
    std::memcpy(replacement.body_and_trim, vehicle + vehicle_paint_colors_offset, sizeof replacement.body_and_trim);
    std::memcpy(&replacement.named_colors, vehicle + vehicle_paint_list_offset, sizeof replacement.named_colors);
    std::memcpy(paint.address, &replacement, sizeof replacement);
    copy(destination, source);
}

Axes model_axis_order(const uint8_t* vehicle) {
    float basis[3][4];
    std::memcpy(basis, vehicle + model_axes_offset, sizeof basis);
    Axes order{};
    unsigned used = 0;
    for (size_t column = 0; column < 3; ++column) {
        for (unsigned component = 0; component < 3; ++component) {
            const float direction = basis[column][component];
            if (direction == 0.f) continue;
            const unsigned bit = 1u << component;
            if (order[column] || (used & bit) || (direction != 1.f && direction != -1.f)) return {};
            const int axis = static_cast<int>(component + 1);
            order[column] = static_cast<int8_t>(direction < 0.f ? -axis : axis);
            used |= bit;
        }
    }
    return used == 7 ? order : Axes{};
}

bool manage_oriented_preview(PreviewCapture* destination, const PreviewCapture* source, int operation) {
    constexpr int clone_capture = 2;
    const bool result = manage_static_preview(destination, source, operation);
    if (operation == clone_capture) destination->axes = source->axes;
    return result;
}

void draw_oriented_preview(const PreviewCapture* capture, const void* mesh, const int* index,
                           const DrawTransform* placement, void* output) {
    DrawTransform oriented;
    std::memcpy(&oriented, placement, sizeof oriented);
    // Compose the mesh basis with the placement so the editor retains its
    // saved heading and position in both the draw and bounds passes.
    for (size_t column = 0; column < 3; ++column) {
        const int axis = capture->axes[column];
        const int component = axis < 0 ? -axis - 1 : axis - 1;
        const float direction = axis < 0 ? -1.f : 1.f;
        for (size_t row = 0; row < 4; ++row) {
            oriented.axes[column][row] = placement->axes[component][row] * direction;
        }
    }
    draw_static_preview(capture, mesh, index, &oriented, output);
}

void build_preview_bounds(uintptr_t site, uint8_t* record) {
    if (preview_build && preview_build->vehicle_definition) {
        auto& draw = *reinterpret_cast<PreviewDraw*>(record + preview_draw_offset);
        if (draw.draw == draw_static_preview && draw.manage == manage_static_preview) {
            const auto axes = model_axis_order(preview_build->vehicle_definition);
            if (axes != Axes{} && axes != Axes{1, 2, 3}) {
                draw.capture.axes = axes;
                draw.manage = &manage_oriented_preview;
                draw.draw = &draw_oriented_preview;
            }
        }
    }
    reinterpret_cast<PreviewBounds>(original_preview_bounds)(site, record);
}

std::vector<editor_ui::SearchListItem> modded_vehicles() {
    const auto catalog = equipment_catalog();

    std::vector<editor_ui::SearchListItem> vehicles;
    for (size_t index = stock_count; index < catalog.count; ++index) {
        const auto& row = catalog.rows[index];
        if (row.kind != framework::station_vehicle_kind || !row.name) continue;
        const std::string_view id(row.name, strnlen_s(row.name, framework::station_item_id_limit + 1));
        if (!framework::valid_station_item_id(id)) continue;
        const auto* stock_end = catalog.rows + stock_count;
        if (std::any_of(catalog.rows, stock_end, [id](const framework::StationRow& stock) {
                return stock.name && id == stock.name;
            })) continue;
        if (std::any_of(vehicles.begin(), vehicles.end(), [id](const editor_ui::SearchListItem& vehicle) {
                return vehicle.id == id;
            })) continue;
        vehicles.push_back({id, row.label && *row.label ? row.label : row.name});
    }
    std::sort(vehicles.begin(), vehicles.end(), [](const auto& first, const auto& second) {
        const int order = ImStricmp(first.label.data(), second.label.data());
        return order ? order < 0 : first.id < second.id;
    });
    return vehicles;
}

void draw_picker() {
    if (stock_choice_active(state.editor) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) cancel_placement();
    if (ImGui::CollapsingHeader("Modded vehicles###editor_vehicles_picker")) {
        const auto vehicles = modded_vehicles();
        if (vehicles.empty()) {
            ImGui::TextUnformatted("No modded vehicles loaded.");
        } else if (const auto selected = editor_ui::searchable_list(
                       "editor_vehicles_models", "Search vehicles", state.query, sizeof state.query,
                       vehicles, state.armed_id, false, 5)) {
            const auto entry = std::find_if(vehicles.begin(), vehicles.end(), [selected](const auto& vehicle) {
                return vehicle.id == *selected;
            });
            if (entry != vehicles.end()) {
                state.armed_label = entry->label;
                state.armed_id = entry->id;
                field(state.editor, vehicle_choice_offset) = -1;
                field(state.editor, attachment_choice_offset) = -1;
            }
        }
    }
    if (!state.armed_id.empty()) {
        ImGui::TextUnformatted(state.armed_label.c_str());
        if (ImGui::Button("Cancel placement###editor_vehicles_cancel")) cancel_placement();
    }
}

void* enter_editor() {
    if (enabled) state = {};
    return reinterpret_cast<EnterEditor>(original_enter)();
}

void draw_tool_panel(uintptr_t site, uintptr_t settings, uintptr_t editor) {
    const auto original = reinterpret_cast<ToolPanel>(original_panel);
    if (!enabled) return original(site, settings, editor);
    if (state.site != site || state.editor != editor) {
        state = {};
        state.site = site;
        state.editor = editor;
    }
    state.picker_drawn = false;
    in_tool_panel = site && editor && field(editor, editor_tool_offset) == spawn_tool;
    original(site, settings, editor);
    in_tool_panel = false;
    if (!state.picker_drawn) cancel_placement();
}

const char* draw_before_spawn_hint(const char* text) {
    const auto original = reinterpret_cast<Translate>(original_hint);
    if (!enabled || !in_tool_panel) return original(text);

    const auto snapshot = gui::capture(*loader);
    const gui::FrameScope frame(snapshot);
    if (!frame.has_window()) return original(text);
    state.picker_drawn = true;
    try {
        draw_picker();
    } catch (const std::exception& error) {
        cancel_placement();
        loader->Log(mod_id, "Could not draw the vehicle picker: %s", error.what());
    }
    if (!state.armed_id.empty()) return "Click the ground to place the selected vehicle.";
    return original(text);
}

void submit_machine(uintptr_t site, uint8_t* edit) {
    if (click_model) {
        // This path builds Workshop items in the editor and gameplay using
        // the native placement coordinates and the camera heading.
        set_edit_tool(edit + edit_tool_name_offset, "attachment");
        assign_string(edit + edit_item_name_offset, click_model);
        submitted_vehicle = true;
    }
    reinterpret_cast<SubmitEdit>(original_submit)(site, edit);
}

bool is_placeable_item(const NativeString* item, const char* stock_id, CompareItem original) {
    return original(item, stock_id) ||
           (enabled && item->data && find_modded_vehicle({item->data, item->size}));
}

bool validate_item(const NativeString* item, const char* stock_id) {
    return is_placeable_item(item, stock_id, reinterpret_cast<CompareItem>(original_validate_item));
}

bool replay_item(const NativeString* item, const char* stock_id) {
    // Replay copies the record's actual ID into the definition used by the
    // Workshop item constructor after this membership check.
    return is_placeable_item(item, stock_id, reinterpret_cast<CompareItem>(original_replay_item));
}

void apply_ground_click(uintptr_t site, uintptr_t settings, uintptr_t editor, uintptr_t camera,
                        const void* hit, float scale) {
    const auto original = reinterpret_cast<ApplyTool>(original_click);
    if (!enabled || state.armed_id.empty() || state.site != site || state.editor != editor ||
        field(editor, editor_tool_offset) != spawn_tool || stock_choice_active(editor))
        return original(site, settings, editor, camera, hit, scale);

    if (!find_modded_vehicle(state.armed_id)) {
        loader->Log(mod_id, "Vehicle %s is no longer in the equipment catalog.", state.armed_id.c_str());
        cancel_placement();
        return;
    }

    // Use the original terrain hit, view heading and editor apply path. The
    // placeholder only takes us to the vehicle arm of the native spawn tool.
    auto& selection = field(editor, vehicle_choice_offset);
    selection = temporary_vehicle_choice;
    click_model = state.armed_id.c_str();
    submitted_vehicle = false;
    original(site, settings, editor, camera, hit, scale);
    click_model = nullptr;
    selection = -1;
    if (submitted_vehicle) cancel_placement();
}

struct Hook {
    uint32_t call, target;
    void* callback;
    void** original;
};

bool matches_call(const uint8_t* game, const Hook& hook) {
    int32_t displacement{};
    std::memcpy(&displacement, game + hook.call + 1, sizeof displacement);
    return game[hook.call] == 0xE8 && static_cast<int64_t>(hook.call) + 5 + displacement == hook.target;
}

bool initialize(const MLApi& api) {
    static_assert(IMGUI_VERSION_NUM == 19290);
    if (api.version < 3 || !api.game || !api.game_id || !api.HookCall ||
        std::strcmp(api.game_id, game_id) != 0) return false;

    read_catalog = framework::station_catalog_reader(api.game);
    stock_count = framework::station_stock_count(api.game);
    if (!read_catalog || !stock_count) return false;

    constexpr uint8_t assign_prologue[]{0x41, 0x56, 0x55, 0x57, 0x56, 0x53, 0x48, 0x83, 0xec, 0x40};
    constexpr uint8_t set_tool_prologue[]{0x41, 0x56, 0x41, 0x54, 0x55, 0x57, 0x56, 0x53, 0x48, 0x83, 0xec, 0x58};
    constexpr uint8_t loaded_mods_prologue[]{0x53, 0x48, 0x83, 0xec, 0x40, 0x0f, 0xb6, 0x05};
    constexpr uint8_t find_item_prologue[]{0x55, 0x57, 0x56, 0x53, 0x48, 0x83, 0xec, 0x28};
    if (std::memcmp(api.game + assign_string_rva, assign_prologue, sizeof assign_prologue) != 0 ||
        std::memcmp(api.game + set_edit_tool_rva, set_tool_prologue, sizeof set_tool_prologue) != 0 ||
        std::memcmp(api.game + loaded_mods_rva, loaded_mods_prologue, sizeof loaded_mods_prologue) != 0 ||
        std::memcmp(api.game + find_item_rva, find_item_prologue, sizeof find_item_prologue) != 0) return false;
    assign_string = reinterpret_cast<AssignString>(api.game + assign_string_rva);
    set_edit_tool = reinterpret_cast<AssignString>(api.game + set_edit_tool_rva);
    read_loaded_mods = reinterpret_cast<ReadLoadedMods>(api.game + loaded_mods_rva);
    find_item = reinterpret_cast<FindItem>(api.game + find_item_rva);
    draw_static_preview = reinterpret_cast<DrawPreview>(api.game + static_preview_draw_rva);
    manage_static_preview = reinterpret_cast<ManagePreview>(api.game + static_preview_manager_rva);

    const std::array<Hook, 11> hooks{{
        {enter_editor_call, enter_editor_target, reinterpret_cast<void*>(&enter_editor), &original_enter},
        {tool_panel_call, tool_panel_target, reinterpret_cast<void*>(&draw_tool_panel), &original_panel},
        {spawn_hint_call, spawn_hint_target, reinterpret_cast<void*>(&draw_before_spawn_hint), &original_hint},
        {ground_click_call, ground_click_target, reinterpret_cast<void*>(&apply_ground_click), &original_click},
        {submit_machine_call, submit_edit_target, reinterpret_cast<void*>(&submit_machine), &original_submit},
        {validate_item_call, compare_item_target, reinterpret_cast<void*>(&validate_item), &original_validate_item},
        {replay_item_call, compare_item_target, reinterpret_cast<void*>(&replay_item), &original_replay_item},
        {item_preview_call, item_preview_target, reinterpret_cast<void*>(&create_item_preview), &original_create_preview},
        {preview_mesh_call, preview_mesh_target, reinterpret_cast<void*>(&load_preview_mesh), &original_load_mesh},
        {copy_preview_model_call, copy_preview_model_target, reinterpret_cast<void*>(&copy_preview_model),
            &original_copy_preview_model},
        {preview_bounds_call, preview_bounds_target, reinterpret_cast<void*>(&build_preview_bounds),
            &original_preview_bounds},
    }};
    // The loader can chain an existing call hook, including the editor session
    // hook used by Land Ownership. Let it verify and register every call.
    for (const auto& hook : hooks)
        if (hook.call != enter_editor_call && !matches_call(api.game, hook)) return false;
    for (const auto& hook : hooks)
        if (!api.HookCall(mod_id, hook.call, hook.target, hook.callback, hook.original)) return false;
    return true;
}

} // namespace

BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(module);
        loader = MLBind();
        if (loader) {
            enabled = initialize(*loader);
            if (loader->Log) loader->Log(mod_id, "Editor Vehicles %s %s", version,
                                        enabled ? "ready" : "disabled (unsupported editor bindings)");
        }
    }
    return TRUE;
}
