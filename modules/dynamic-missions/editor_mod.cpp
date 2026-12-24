#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "native_site.hpp"
#include "builder_rules.hpp"
#include "land_ownership.hpp"
#include "player_offers.hpp"
#include "requirements_form.hpp"
#include "installed_sizes.hpp"
#ifndef DYNAMIC_MISSIONS_EDITOR_TEST
#include "../../shared-gui/editor.hpp"
#include "../../shared-gui/gui.hpp"
#include "../../shared-gui/searchable_list.hpp"
#include "../../shared-gui/site_position.hpp"
#endif

#include <algorithm>
#include <array>
#include <chrono>
#include <charconv>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <future>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <type_traits>
#include <unordered_map>
#include <utility>

namespace {

namespace fs = std::filesystem;
using namespace dynamic_missions;

constexpr char mod_id[] = "dynamic_missions";
constexpr char target_build[] = "8bc760ee0dcf";
constexpr char enable_reputation_label[] = "Enable reputation (map)##dynamic_missions";
constexpr char debug_offer_pacing_label[] = "10x offer pace (map debug)##dynamic_missions";
constexpr uint32_t editor_draw_call = 0x9F530B;
constexpr uint32_t editor_draw_function = 0xA531F0;
constexpr uint32_t editor_select_mission_rva = 0x105C360;
constexpr uintptr_t editor_site_cache_revision_offset = 0xFB0;
constexpr uintptr_t editor_task_search_buffer_offset = 0x19AE0;
constexpr uintptr_t editor_task_search_length_offset = 0x19AE8;
constexpr uintptr_t editor_task_to_place_offset = 0x1AB54;
constexpr uintptr_t editor_protection_tool_offset = 0x1AB60;
// Every normal Mission panel path joins here, after Tasks and Ride, before
// restoring the text wrap position and closing the native window.
constexpr uint32_t editor_footer_call = 0xA54ACC;
constexpr uint32_t pop_text_wrap_function = 0x1874170;
constexpr uint32_t editor_input_call = 0x9F33A9;
constexpr uint32_t editor_input_rva = 0x9A3A90;
constexpr uint32_t editor_terrain_pick_rva = 0x9A0F60;
constexpr uint32_t editor_imgui_context_rva = 0x22BA728;
using DrawEditor = void (*)(uintptr_t site, uintptr_t editor, uintptr_t context);
using SelectEditorMission = void (*)(uintptr_t site, int mission_id);
using PopTextWrap = void (*)();
struct alignas(32) GroundHit { double x, y, z, unused; };
using TerrainPick = bool (*)(uintptr_t site, uintptr_t camera, float mouse_x, float mouse_y,
                             float width, float height, GroundHit* hit, void*);

std::optional<std::array<float, 2>> pick_spawn_location(TerrainPick pick, uintptr_t site, uintptr_t camera,
                                                        float x, float y, float width, float height) {
    if (!pick || !site || !camera || !(x >= 0 && x < width && y >= 0 && y < height)) return std::nullopt;
    GroundHit hit{};
    if (!pick(site, camera, x, y, width, height, &hit, nullptr) ||
        !std::isfinite(hit.x) || !std::isfinite(hit.z) || std::abs(hit.x) > 10'000'000 || std::abs(hit.z) > 10'000'000)
        return std::nullopt;
    return std::array{static_cast<float>(hit.x), static_cast<float>(hit.z)};
}

const MLApi* api;
void* original_editor;
void* original_pop_text_wrap;
DrawEditorHeader draw_header;
DrawEditorCheckbox draw_checkbox;
SelectEditorMission select_editor_mission;

bool go_to_editor_mission(uintptr_t site, uintptr_t editor, int mission) {
    uintptr_t search_buffer = 0;
    if (!site || !editor || mission < 0 || !select_editor_mission ||
        !read_game(editor + editor_task_search_buffer_offset, search_buffer) || !search_buffer) return false;

    select_editor_mission(site, mission);
    // Mirror the stock job dropdown's editor reset after switching missions.
    *reinterpret_cast<int*>(editor + editor_site_cache_revision_offset) = -1;
    *reinterpret_cast<char*>(search_buffer) = '\0';
    *reinterpret_cast<size_t*>(editor + editor_task_search_length_offset) = 0;
    *reinterpret_cast<int*>(editor + editor_task_to_place_offset) = -1;
    *reinterpret_cast<int*>(editor + editor_protection_tool_offset) = 0;
    return true;
}

struct LoadedFlags {
    fs::path sidecar;
    OfferFile offers;
};

struct VehicleEditorData {
    VehicleSizes sizes;
    std::map<std::string, std::pair<VehicleCategory, double>> by_model;
    std::map<std::string, VehicleCategory, std::less<>> types;
};

struct VehiclePickerRow {
    std::string model;
    std::string label;
    VehicleCategory fallback_type;
};

struct OfferSettings {
    struct PenaltyDraft {
        std::optional<double> saved;
        JobPenaltyText text{};
        bool invalid = false;
    };
    struct IntegerDraft {
        std::optional<int> saved;
        std::array<char, 16> text{};
        bool invalid = false;
    };
    LoadedFlags flags;
    RequirementsFormState form;
    std::optional<int> vehicle_mission;
    MissionVehicle vehicle_draft;
    bool has_vehicle_location = false;
    std::array<char, 128> vehicle_search{};
    VehicleCategory vehicle_filter = VehicleCategory::none;
    std::vector<VehiclePickerRow> vehicle_picker_rows;
    std::set<int> parcel_choices;
    std::optional<LO_Result> parcel_choices_result;
    std::array<PenaltyDraft, job_penalty_settings.size()> penalty_drafts;
    std::optional<int> reputation_draft_mission;
    std::array<IntegerDraft, 2> reputation_drafts;
    std::array<IntegerDraft, 2> reputation_penalty_drafts;
    std::optional<int> cash_penalty_draft_mission;
    std::array<IntegerDraft, 2> cash_penalty_drafts;
    std::array<PenaltyDraft, mission_penalty_settings.size()> mission_penalty_drafts;
    double penalty_preview_volume = 1.0;
    MissionIds known_ids;
    std::future<LoadedFlags> loading;
    std::future<VehicleEditorData> measuring_vehicles;
    std::optional<VehicleEditorData> vehicle_data;
    std::shared_future<void> saving;
    bool loaded = false;
    bool map_settings_open = false;
    uintptr_t site = 0;
};

struct EditorFrame {
    OfferSettings* settings = nullptr;
    uintptr_t site = 0;
};

struct MissionEditorDraw {
    uintptr_t site;
    int goto_mission = -1;
};

// The editor owns its mission list. Copies of the offer settings are passed to workers for disk I/O.
std::unordered_map<fs::path, OfferSettings> site_settings;
thread_local MissionEditorDraw* current_editor_draw;
#ifndef DYNAMIC_MISSIONS_EDITOR_TEST
thread_local uintptr_t current_editor_camera;
TerrainPick terrain_pick;
void* original_editor_input;

struct LocationPicker {
    uintptr_t site = 0;
    int mission = -1;
    int armed_frame = -1;
    int last_frame = -1;
};
LocationPicker location_picker;
bool consume_pick_release;

struct EditorMouseEvent {
    uint32_t type;
    uint8_t header[20];
    uint8_t button;
};
static_assert(offsetof(EditorMouseEvent, button) == 0x18);

bool filter_location_click(EditorMouseEvent* event, uintptr_t window, uintptr_t third, uintptr_t fourth) noexcept {
    using EditorInput = bool (*)(EditorMouseEvent*, uintptr_t, uintptr_t, uintptr_t);
    const auto type = event ? event->type : 0;
    const auto handled = reinterpret_cast<EditorInput>(original_editor_input)(event, window, third, fourth);
    if (!event || (type != 0x401 && type != 0x402) || event->button != 1) return handled;
    // ImGui already received the click. Keep the pair out of the stock terrain tool.
    const auto* context = *reinterpret_cast<ImGuiContext* const*>(api->game + editor_imgui_context_rva);
    const bool picking = location_picker.site && context && location_picker.last_frame == context->FrameCount;
    if (type == 0x401) {
        consume_pick_release = picking;
        if (picking) event->type = 0;
    } else if (std::exchange(consume_pick_release, false) || picking) {
        event->type = 0;
    }
    return handled;
}

bool initialize_location_picker(const MLApi& loader) {
    if (!matches_native(loader.game, editor_terrain_pick_rva, {0x55,0x57,0x56,0x53,0x48,0x81,0xEC,0x68}) ||
        !matches_native(loader.game, 0x9F2895, {0x48, 0x8d, 0x86, 0x00, 0xac, 0x01, 0x00, 0x48, 0x89, 0x44, 0x24, 0x50}) ||
        !matches_native(loader.game, 0x9F5300, {0x4c, 0x8b, 0x44, 0x24, 0x50, 0x48, 0x89, 0xf2, 0x48, 0x89, 0xd9}) ||
        !matches_native(loader.game, 0x9F33DA, {0x80, 0xbc, 0x24, 0x38, 0x05, 0x00, 0x00, 0x01})) return false;
    if (!loader.HookCall(mod_id, editor_input_call, editor_input_rva,
                         reinterpret_cast<void*>(&filter_location_click), &original_editor_input)) return false;
    terrain_pick = reinterpret_cast<TerrainPick>(loader.game + editor_terrain_pick_rva);
    return true;
}
#endif

void queue_save(EditorFrame& frame) {
    auto& state = *frame.settings;
    // Record explicit regular choices, including those made through Mission Builder.
    auto& offers = state.flags.offers;
    offers.regular_ids.clear();
    for (const int id : state.known_ids)
        if (!offers.dynamic_ids.count(id)) offers.regular_ids.insert(id);
    const auto previous = state.saving;
    state.saving = run_on_worker([previous, path = state.flags.sidecar, offers = state.flags.offers] {
        if (previous.valid()) previous.wait();
        try {
            save_offer_file(path, offers);
        } catch (const std::exception& error) {
            api->Log(mod_id, "Unable to save Dynamic Missions settings: %s", error.what());
            api->Toast("Dynamic Missions settings could not be saved");
        }
    }).share();
}

void update_missions(EditorFrame& frame, MissionIds ids) {
    auto& state = *frame.settings;
    if (state.known_ids == ids) return;
    auto& offers = state.flags.offers;
    bool changed = false;
    MissionIds added;
    for (const int id : ids)
        if (!state.known_ids.count(id)) added.insert(id);
    add_default_contracts(offers, added);
    for (const int previous : state.known_ids) {
        if (ids.count(previous)) continue;
        changed |= offers.dynamic_ids.erase(previous) != 0;
        changed |= offers.regular_ids.erase(previous) != 0;
        changed |= offers.requirements.erase(previous) != 0;
        changed |= offers.api_unlock_ids.erase(previous) != 0;
        changed |= offers.scheduled_unlock_ids.erase(previous) != 0;
        changed |= offers.vehicles.erase(previous) != 0;
    }
    changed |= prune_unlock_rewards(offers, ids);
    state.known_ids = std::move(ids);
    if (changed) queue_save(frame);
}

EditorFrame prepare_editor(uintptr_t site) {
    const auto& root = local_sites_root();
    if (root.empty()) return {};
    const auto path = local_site_path(site, root);
    if (path.empty()) return {};
    auto ids = mission_ids(site);
    if (!ids) return {};

    auto& state = site_settings[path];
    if (state.site != site) {
        const auto previous_save = state.saving;
        state.loading = run_on_worker([path, root, previous_save] {
            if (previous_save.valid()) previous_save.wait();
            try {
                auto sidecar = checked_sidecar(path, root);
                return LoadedFlags{sidecar, load_offer_file(sidecar)};
            } catch (const std::exception& error) {
                api->Log(mod_id, "Unable to load Dynamic Missions settings: %s", error.what());
                api->Toast("Dynamic Missions settings could not be loaded");
                throw;
            }
        });
        state.loaded = false;
        state.map_settings_open = false;
        state.site = site;
        state.form = {};
        state.vehicle_mission.reset();
        state.has_vehicle_location = false;
        state.vehicle_picker_rows.clear();
        state.parcel_choices.clear();
        state.parcel_choices_result.reset();
        state.penalty_drafts = {};
        state.reputation_draft_mission.reset();
        state.reputation_penalty_drafts = {};
        state.cash_penalty_draft_mission.reset();
        state.vehicle_data.reset();
        state.measuring_vehicles = {};
        state.known_ids = *ids;
    }
    if (state.loading.valid() && state.loading.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        try {
            state.flags = state.loading.get();
            add_default_contracts(state.flags.offers, state.known_ids);
            state.loaded = true;
        } catch (const std::exception&) {
            return {};
        }
    }
    if (!state.loaded) return {};

    EditorFrame frame{&state, site};
    update_missions(frame, std::move(*ids));
    return frame;
}

#ifndef DYNAMIC_MISSIONS_EDITOR_TEST
bool draw_reputation_field(const char* label, const char* help, OfferSettings::IntegerDraft& draft, int& value,
                           const char* disabled_help = nullptr) {
    constexpr auto flags = ImGuiInputTextFlags_CharsDecimal | ImGuiInputTextFlags_EnterReturnsTrue |
                           ImGuiInputTextFlags_AutoSelectAll;
    if (draft.saved != value) {
        draft = {};
        draft.saved = value;
        std::to_chars(draft.text.data(), draft.text.data() + draft.text.size() - 1, value);
    }
    bool changed = false;
    ImGui::BeginDisabled(disabled_help != nullptr);
    const bool enter = ImGui::InputText(label, draft.text.data(), draft.text.size(), flags);
    const bool edited = ImGui::IsItemDeactivatedAfterEdit();
    ImGui::EndDisabled();
    if (!disabled_help && (enter || edited)) {
        int points = -1;
        const auto end = draft.text.data() + std::strlen(draft.text.data());
        const auto parsed = std::from_chars(draft.text.data(), end, points);
        draft.invalid = parsed.ec != std::errc{} || parsed.ptr != end || points < 0 ||
            points > max_mission_reputation;
        if (!draft.invalid) {
            changed = value != points;
            value = points;
            draft.saved.reset();
        }
    }
    if (!disabled_help) ImGui::SetItemTooltip("%s", help);
    else if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", disabled_help);
    if (!disabled_help && draft.invalid) ImGui::Text("Enter a whole number from 0 to %d.", max_mission_reputation);
    return changed;
}

bool draw_map_reputation_penalties(OfferSettings& state) {
    if (!ImGui::CollapsingHeader("Reputation penalties", ImGuiTreeNodeFlags_DefaultOpen)) return false;
    const char* disabled_help = state.flags.offers.reputation_enabled ? nullptr :
        "Enable reputation (map) in the Mission panel to edit these penalties.";
    auto& penalties = state.flags.offers.reputation_penalties;
    bool changed = draw_reputation_field("Abandoning a job", "Reputation lost when a player abandons a contract. Zero disables this penalty.",
                                         state.reputation_penalty_drafts[0], penalties.abandon, disabled_help);
    changed |= draw_reputation_field("Submitting with violations",
                                     "Reputation lost when a player confirms a submission with site violations. Zero disables this penalty.",
                                     state.reputation_penalty_drafts[1], penalties.violations, disabled_help);
    return changed;
}

bool draw_mission_reputation(EditorFrame& frame, int id) {
    auto& state = *frame.settings;
    auto& offers = state.flags.offers;
    if (!offers.reputation_enabled) return false;
    const framework::gui::FrameScope gui(framework::gui::capture(*api));
    if (!gui.has_window() || !ImGui::CollapsingHeader("Mission reputation##dynamic_missions")) return false;
    if (state.reputation_draft_mission != id) {
        state.reputation_draft_mission = id;
        state.reputation_drafts = {};
    }
    const auto found = offers.reputation.find(id);
    auto rules = found == offers.reputation.end() ? MissionReputation{} : found->second;
    bool changed = draw_reputation_field("Reputation required", "Minimum reputation needed to unlock this mission. Zero removes the requirement.",
                                         state.reputation_drafts[0], rules.required);
    changed |= draw_reputation_field("Reputation earned",
                                     "Reputation awarded once when this mission is completed or the contract is submitted.",
                                     state.reputation_drafts[1], rules.reward);
    if (changed) {
        if (rules.required == 0 && rules.reward == 1) offers.reputation.erase(id);
        else offers.reputation.insert_or_assign(id, rules);
    }
    return changed;
}

bool draw_mission_cash_field(const char* label, const char* hint, const char* help, const char* disabled_help,
                            OfferSettings::IntegerDraft& draft, std::optional<int>& value) {
    constexpr auto flags = ImGuiInputTextFlags_CharsDecimal | ImGuiInputTextFlags_EnterReturnsTrue |
                           ImGuiInputTextFlags_AutoSelectAll;
    if (draft.saved != value) {
        draft = {};
        draft.saved = value;
        if (value) std::to_chars(draft.text.data(), draft.text.data() + draft.text.size() - 1, *value);
    }
    ImGui::BeginDisabled(disabled_help != nullptr);
    const bool enter = ImGui::InputTextWithHint(label, hint, draft.text.data(), draft.text.size(), flags);
    const bool edited = ImGui::IsItemDeactivatedAfterEdit();
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("%s", disabled_help ? disabled_help : help);
    bool changed = false;
    if (!disabled_help && (enter || edited)) {
        const auto input = trim_penalty_setting(draft.text.data());
        const auto amount = parse_mission_cash_penalty(input);
        draft.invalid = !input.empty() && !amount;
        if (!draft.invalid) {
            changed = value != amount;
            value = amount;
        }
    }
    if (!disabled_help && draft.invalid)
        ImGui::Text("Enter a whole dollar amount from 0 to %d, or leave blank.", max_mission_cash_penalty);
    return changed;
}

bool draw_job_penalty_rate(const JobPenaltySetting& field, OfferSettings::PenaltyDraft& draft,
                           std::optional<double>& value, const char* hint, const char* disabled_help) {
    constexpr auto flags = ImGuiInputTextFlags_CharsScientific | ImGuiInputTextFlags_EnterReturnsTrue |
                           ImGuiInputTextFlags_AutoSelectAll;
    if (draft.saved != value) draft = {value, value ? job_penalty_text(*value) : JobPenaltyText{}, false};
    ImGui::BeginDisabled(disabled_help != nullptr);
    const bool enter = ImGui::InputTextWithHint(field.label, hint, draft.text.data(), draft.text.size(), flags);
    const bool edited = ImGui::IsItemDeactivatedAfterEdit();
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        if (disabled_help) ImGui::SetTooltip("%s", disabled_help);
        else if (*hint) ImGui::SetTooltip("%s\nLeave blank to use the map default.", field.help);
        else ImGui::SetTooltip("%s", field.help);
    }
    bool changed = false;
    if (!disabled_help && (enter || edited)) {
        const auto input = trim_penalty_setting(draft.text.data());
        const auto amount = parse_job_penalty_setting(input, field);
        draft.invalid = !amount && (!*hint || !input.empty());
        if (!draft.invalid) {
            changed = value != amount;
            value = amount;
            draft = {amount, amount ? job_penalty_text(*amount) : JobPenaltyText{}, false};
        }
    }
    if (!disabled_help && draft.invalid) ImGui::Text("Enter a value from %g to %g.", field.minimum, field.maximum);
    return changed;
}

void draw_job_penalty_preview(const JobPenaltyRates& rates, double& volume, const char* disabled_help) {
    if (!ImGui::TreeNode("Violation fine preview")) return;
    ImGui::BeginDisabled(disabled_help != nullptr);
    if (ImGui::InputDouble("Volume over allowance (m³)", &volume, 0, 0, "%.2f"))
        volume = std::isfinite(volume) ? std::clamp(volume, 0.01, 100'000.0) : 1.0;
    const auto total = job_penalty_at_volume(volume, rates);
    const auto next = job_penalty_at_volume(volume + 1.0, rates) - total;
    const bool hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled);
    ImGui::TextWrapped("Total $%lld   Average $%.2f/m³   Next 1 m³ adds $%lld",
        static_cast<long long>(total), static_cast<double>(total) / volume, static_cast<long long>(next));
    ImGui::EndDisabled();
    if (hovered && disabled_help) ImGui::SetTooltip("%s", disabled_help);
    ImGui::TreePop();
}

constexpr char job_penalty_dependency[] = "requires optional addon mod: Land Ownership 0.1.33 or later";

bool draw_mission_cash_penalties(EditorFrame& frame, int id, bool contract) {
    const framework::gui::FrameScope gui(framework::gui::capture(*api));
    if (!gui.has_window() || !ImGui::CollapsingHeader("Mission cash penalties##dynamic_missions")) return false;
    auto& state = *frame.settings;
    const auto& map_rates = state.flags.offers.job_penalties;
    auto& penalties = state.flags.offers.cash_penalties;
    if (state.cash_penalty_draft_mission != id) {
        state.cash_penalty_draft_mission = id;
        state.cash_penalty_drafts = {};
        state.mission_penalty_drafts = {};
    }
    const auto found = penalties.find(id);
    auto rules = found == penalties.end() ? MissionCashPenalties{} : found->second;
    ImGui::PushID(id);
    const char* disabled_help = land_priced_job_api() ? nullptr : job_penalty_dependency;
    bool changed = draw_mission_cash_field("Base violation fine ($)", "Use map base fine",
        "Starting fine for a small job-site violation. Leave blank to use the map base fine. Zero waives the charge.",
        disabled_help, state.cash_penalty_drafts[0], rules.violation_base);
    for (size_t index = 0; index < mission_penalty_settings.size(); ++index) {
        const auto& field = mission_penalty_settings[index];
        const auto inherited = job_penalty_text(map_rates.*field.rate.value);
        const auto hint = std::string("Map default (") + inherited.data() + ")";
        changed |= draw_job_penalty_rate(field.rate, state.mission_penalty_drafts[index], rules.*field.value,
                                         hint.c_str(), disabled_help);
    }
    draw_job_penalty_preview(submission_penalty_rates(map_rates, rules), state.penalty_preview_volume, disabled_help);
    auto abandon = rules.abandon > 0 ? std::optional{rules.abandon} : std::nullopt;
    changed |= draw_mission_cash_field("Abandon unfinished job ($)", "No charge",
        "Fixed charge for abandoning this contract before its objectives are complete. Zero or blank waives the charge.",
        contract ? nullptr : "Requires a contract-style mission.", state.cash_penalty_drafts[1], abandon);
    ImGui::PopID();
    rules.abandon = abandon.value_or(0);
    if (changed) {
        if (!rules.violation_base && !rules.tenfold_volume && !rules.maximum && rules.abandon == 0) penalties.erase(id);
        else penalties.insert_or_assign(id, rules);
    }
    return changed;
}

bool draw_map_job_penalties(OfferSettings& state) {
    if (!ImGui::CollapsingHeader("Job submission penalty", ImGuiTreeNodeFlags_DefaultOpen)) return false;
    auto& rates = state.flags.offers.job_penalties;
    const char* disabled_help = land_priced_job_api() ? nullptr : job_penalty_dependency;
    bool changed = false;
    for (size_t index = 0; index < job_penalty_settings.size(); ++index) {
        const auto& field = job_penalty_settings[index];
        auto& rate = rates.*field.value;
        auto amount = std::optional{rate};
        if (draw_job_penalty_rate(field, state.penalty_drafts[index], amount, "", disabled_help)) {
            rate = *amount;
            changed = true;
        }
    }
    return changed;
}

bool draw_map_settings_panel(OfferSettings& state, bool focus) {
    if (focus) state.map_settings_open = true;
    if (!state.map_settings_open) return false;
    namespace gui = framework::gui;
    const gui::FrameScope frame(gui::capture(*api));
    if (!frame.has_window()) return false;
    const auto origin = ImGui::GetMainViewport()->WorkPos;
    const auto mission_panel = ImGui::GetWindowPos();
    const float font_size = ImGui::GetFontSize();
    const gui::editor::PanelLayout layout{
        {(mission_panel.x + ImGui::GetWindowWidth() - origin.x) / font_size + 1.f,
         (mission_panel.y - origin.y) / font_size},
        {39.f, 16.f}, {30.f, 10.f}, true};
    if (focus) ImGui::SetNextWindowFocus();
    const gui::editor::FloatingPanel panel("Map-Wide Settings###dynamic_missions_map_settings",
        state.map_settings_open, layout, gui::editor::PanelAppearance::host);
    if (!panel) return false;
    bool changed = draw_map_reputation_penalties(state);
    changed |= draw_map_job_penalties(state);
    return changed;
}

bool draw_unlock_timing(OfferFile& offers, int id) {
    const framework::gui::FrameScope gui(framework::gui::capture(*api));
    if (!gui.has_window()) return false;
    const bool scheduled = offers.scheduled_unlock_ids.count(id) != 0;
    if (framework::gui::Dropdown dropdown("Offer when unlocked##dynamic_missions",
            scheduled ? "Trickle in" : "Immediately"); dropdown) {
        if (dropdown.option("Immediately", !scheduled)) return offers.scheduled_unlock_ids.erase(id) != 0;
        if (dropdown.option("Trickle in", scheduled)) return offers.scheduled_unlock_ids.insert(id).second;
    }
    return false;
}

bool draw_parcel_purchase_unlock(EditorFrame& frame, int id) {
    const framework::gui::FrameScope gui(framework::gui::capture(*api));
    if (!gui.has_window() || !ImGui::CollapsingHeader("Parcel purchase unlock##dynamic_missions")) return false;
    const auto* land = land_ownership_api();
    const bool available = land_purchase_api(land) != nullptr;
    auto& state = *frame.settings;
    auto& rules = state.flags.offers.parcel_purchase_unlocks;
    const auto rule = rules.find(id);
    const int selected = rule == rules.end() ? 0 : rule->second;
    const auto preview = selected ? "Parcel " + std::to_string(selected) : "None";
    constexpr char label[] = "Unlock on parcel purchase##dynamic_missions";

    if (!available) {
        ImGui::BeginDisabled();
        {
            const framework::gui::Dropdown disabled(label, preview.c_str());
        }
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("requires optional addon mod: Land Ownership");
        state.parcel_choices_result.reset();
        return false;
    }
    framework::gui::Dropdown dropdown_field(label, preview.c_str());
    if (!dropdown_field) {
        state.parcel_choices_result.reset();
        return false;
    }
    if (!state.parcel_choices_result || ImGui::IsWindowAppearing()) {
        state.parcel_choices.clear();
        const auto& root = local_sites_root();
        const auto path = local_site_path(frame.site, root);
        state.parcel_choices_result = land->base.enumerate_map_parcels(path.c_str(), root.c_str(),
            [](const LO_Parcel* parcel, void* user) {
                if (parcel && parcel->id > 0) static_cast<std::set<int>*>(user)->insert(parcel->id);
            }, &state.parcel_choices);
    }
    int chosen = selected;
    if (dropdown_field.option("None", selected == 0)) chosen = 0;
    if (state.parcel_choices_result != LO_OK) ImGui::TextDisabled("Could not read parcels for this map.");
    else if (state.parcel_choices.empty()) ImGui::TextDisabled("No parcels on this map.");
    else for (const int parcel : state.parcel_choices) {
        const auto name = "Parcel " + std::to_string(parcel);
        if (dropdown_field.option(parcel, name.c_str(), parcel == selected)) chosen = parcel;
    }
    if (chosen == selected) return false;
    if (chosen) rules.insert_or_assign(id, chosen);
    else rules.erase(id);
    return true;
}

bool draw_mission_sequence(EditorFrame& frame, int id, bool prerequisites) {
    const framework::gui::FrameScope gui(framework::gui::capture(*api));
    const char* heading = prerequisites ? "Sequential Mission - Prerequisites##dynamic_missions" :
                                          "Sequential Mission - Rewards##dynamic_missions";
    if (!gui.has_window() || !ImGui::CollapsingHeader(heading)) return false;
    ImTextInitClassifiers();
    const auto missions = native_range(frame.site + site_missions_offset, mission_stride);
    if (!missions) return false;

    auto& offers = frame.settings->flags.offers;
    const auto pair = [id, prerequisites](int other) {
        return prerequisites ? std::pair{id, other} : std::pair{other, id};
    };
    std::map<int, std::string> choices;
    std::map<std::string, size_t> counts;
    MissionIds selected;
    for (auto mission = missions->first; mission < missions->end(mission_stride); mission += mission_stride) {
        int other = -1;
        if (!read_game(mission + mission_id_offset, other) || !frame.settings->known_ids.count(other)) continue;
        const auto [target, source] = pair(other);
        const bool required = mission_prerequisites(offers, target).count(source) != 0;
        if (!required && !can_add_prerequisite(offers, target, source)) continue;
        if (required) selected.insert(other);
        struct Title { uintptr_t text; size_t size; } field{};
        std::string name;
        if (read_game(mission + mission_title_offset, field) && field.size && field.size <= 4096) {
            name.resize(field.size);
            if (!copy_from_game(field.text, name.data(), field.size)) name.clear();
        }
        if (name.empty()) name = "Mission " + std::to_string(other);
        ++counts[name];
        choices.emplace(other, std::move(name));
    }
    for (auto& [other, label] : choices)
        if (counts.at(label) > 1) label += " (" + std::to_string(other) + ")";

    const bool legacy_alternatives = std::any_of(selected.begin(), selected.end(), [&](int other) {
        const auto [target, source] = pair(other);
        return !offers.prerequisites.count(target) && mission_prerequisites(offers, target).size() > 1;
    });
    if (legacy_alternatives) ImGui::TextWrapped("This map uses alternative missions. Editing the list makes every listed mission required.");
    else ImGui::TextWrapped("%s", prerequisites ? "Complete all listed missions to unlock this mission." :
                            "Completing this mission counts toward unlocking each listed follow-up.");

    ImGui::PushID(heading);
    int remove = -1;
    for (const int other : selected) {
        ImGui::PushID(other);
        ImGui::BeginDisabled(!select_editor_mission);
        if (ImGui::SmallButton("Goto Mission")) {
            current_editor_draw->goto_mission = other;
            ImGui::SetScrollY(0.0f);
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::SmallButton("Remove")) remove = other;
        ImGui::SameLine();
        ImGui::TextWrapped("%s", choices.at(other).c_str());
        ImGui::PopID();
    }
    int add = -1;
    if (choices.size() > selected.size()) {
        if (framework::gui::Dropdown dropdown("##add_mission", prerequisites ? "Add prerequisite" : "Add follow-up"); dropdown) {
            for (const auto& [other, label] : choices) {
                if (!selected.count(other) && dropdown.option(other, label.c_str(), false)) add = other;
            }
        }
    }
    ImGui::PopID();
    if (remove < 0 && add < 0) return false;
    const auto [target, source] = pair(remove >= 0 ? remove : add);
    return set_mission_prerequisite(offers, target, source, remove < 0);
}

const VehicleEditorData* loaded_vehicle_data(OfferSettings& state) {
    if (state.vehicle_data) return &*state.vehicle_data;
    if (state.measuring_vehicles.valid()) {
        if (state.measuring_vehicles.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return nullptr;
        try {
            state.vehicle_data = state.measuring_vehicles.get();
        } catch (const std::exception& error) {
            api->Log(mod_id, "Unable to read vehicle sizes: %s", error.what());
            state.vehicle_data.emplace();
        }
        return &*state.vehicle_data;
    }

    framework::StationCatalog station{};
    if (const auto read_catalog = framework::station_catalog_reader(api->game)) read_catalog(&station);
    if (!station.rows || station.count == 0 || station.count > 4096) return nullptr;
    const auto stock_count = framework::station_stock_count(api->game);
    VehicleIds stock;
    VehicleIds mods;
    for (size_t i = 0; i < station.count; ++i) {
        const auto& row = station.rows[i];
        if (row.kind != framework::station_vehicle_kind || !row.name ||
            !framework::valid_station_item_id(row.name)) continue;
        (i < stock_count ? stock : mods).emplace(row.name);
    }
    // <profile>/sites/<site>/<site>.dynamic-missions.toml
    const auto mods_folder = state.flags.sidecar.parent_path().parent_path().parent_path() / L"mods";
    state.measuring_vehicles = run_on_worker([mods_folder, stock = std::move(stock), mods = std::move(mods)]() mutable {
        VehicleEditorData data;
        const auto add = [&](const std::string& id, const VehicleMeasurement& measurement) {
            const auto category = vehicle_category(measurement.category);
            const auto size = match_size(measurement.size);
            if (category != VehicleCategory::other) data.types.try_emplace(id, category);
            if (std::isfinite(size) && size > 0.0) {
                data.sizes[category].push_back(size);
                data.by_model.emplace(id,std::make_pair(category,size));
            }
        };
        for (const auto& id : stock) {
            if (const auto measurement = stock_vehicle_measurement(id)) add(id, *measurement);
        }
        for (const auto& vehicle : installed_sizes(mods_folder,std::move(mods))) {
            if (!stock.count(vehicle.first)) add(vehicle.first,vehicle.second);
        }
        return data;
    });
    return nullptr;
}

void draw_vehicle_picker(OfferSettings& state, const VehicleEditorData* data) {
    auto& catalog = state.vehicle_picker_rows;
    if (catalog.empty()) {
        framework::StationCatalog station{};
        if (const auto read = framework::station_catalog_reader(api->game)) read(&station);
        for (const auto& [model, label] : catalog_vehicles(station))
            catalog.push_back({model, label, vehicle_catalog_category(model, label)});
        std::sort(catalog.begin(), catalog.end(), [](const auto& a, const auto& b) {
            return a.label == b.label ? a.model < b.model : a.label < b.label;
        });
    }
    const auto selected = std::find_if(catalog.begin(), catalog.end(),
        [&](const auto& row) { return row.model == state.vehicle_draft.model; });
    if (selected != catalog.end()) ImGui::Text("Selected: %s", selected->label.c_str());
    else if (!state.vehicle_draft.model.empty()) ImGui::Text("Selected: %s", state.vehicle_draft.model.c_str());
    const auto type = std::find_if(vehicle_categories.begin(), vehicle_categories.end(),
        [&](const auto& category) { return category.category == state.vehicle_filter; });
    const auto previous_type = state.vehicle_filter;
    if (framework::gui::Dropdown types("Vehicle type", type == vehicle_categories.end() ? "All types" : type->label); types) {
        if (types.option("All types", state.vehicle_filter == VehicleCategory::none)) state.vehicle_filter = VehicleCategory::none;
        for (const auto& category : vehicle_categories)
            if (types.option(category.label, state.vehicle_filter == category.category)) state.vehicle_filter = category.category;
    }
    std::vector<framework::gui::editor::SearchListItem> rows;
    rows.reserve(catalog.size());
    for (const auto& item : catalog) {
        if (state.vehicle_filter != VehicleCategory::none) {
            auto category = item.fallback_type;
            if (data) {
                const auto known = data->types.find(item.model);
                if (known != data->types.end()) category = known->second;
            }
            if (category != state.vehicle_filter) continue;
        }
        rows.push_back({item.model, item.label});
    }
    if (const auto model = framework::gui::editor::searchable_list("mission_vehicles", "Search vehicles",
            state.vehicle_search.data(), state.vehicle_search.size(), rows, state.vehicle_draft.model,
            previous_type != state.vehicle_filter)) state.vehicle_draft.model = *model;
}

void draw_spawn_location(OfferSettings& state, int id) {
    const int frame = ImGui::GetFrameCount();
    if (location_picker.site != state.site || location_picker.mission != id || frame > location_picker.last_frame + 1)
        location_picker = {};
    auto& vehicle = state.vehicle_draft;
    const bool picking = location_picker.site != 0;
    if (framework::gui::editor::site_position_controls(picking, terrain_pick && current_editor_camera,
            state.has_vehicle_location, vehicle.x, vehicle.z, vehicle.yaw)) {
        location_picker = picking ? LocationPicker{} : LocationPicker{state.site, id, frame, frame};
    }
    if (!location_picker.site) return;
    location_picker.last_frame = frame;
    const auto& viewport = *ImGui::GetMainViewport();
    if (frame == location_picker.armed_frame || !ImGui::IsMouseClicked(ImGuiMouseButton_Left) ||
        !framework::gui::editor::viewport_accepts_pointer(viewport, false)) return;
    const auto& io = ImGui::GetIO();
    const auto hit = pick_spawn_location(terrain_pick, state.site, current_editor_camera,
        io.MousePos.x - viewport.Pos.x, io.MousePos.y - viewport.Pos.y, io.DisplaySize.x, io.DisplaySize.y);
    if (!hit) return;
    vehicle.x = (*hit)[0];
    vehicle.z = (*hit)[1];
    state.has_vehicle_location = true;
    location_picker = {};
}

bool draw_mission_vehicle(OfferSettings& state, int id, const VehicleEditorData* data) {
    const framework::gui::FrameScope frame(framework::gui::capture(*api));
    if (!frame.has_window()) return false;
    ImTextInitClassifiers();
    auto& vehicles = state.flags.offers.vehicles;
    const auto saved = vehicles.find(id);
    if (state.vehicle_mission != id) {
        state.vehicle_mission = id;
        state.vehicle_draft = saved == vehicles.end() ? MissionVehicle{} : saved->second;
        state.has_vehicle_location = saved != vehicles.end() && saved->second.spawn;
        location_picker = {};
    }
    if (!ImGui::CollapsingHeader("Vehicle on acceptance", ImGuiTreeNodeFlags_None)) {
        location_picker = {};
        return false;
    }
    ImGui::PushID(id);
    auto& vehicle = state.vehicle_draft;
    ImGui::Checkbox("Spawn vehicle", &vehicle.spawn);
    ImGui::Checkbox("Grant entry for this mission", &vehicle.grant_access);
    if (vehicle.spawn || vehicle.grant_access) draw_vehicle_picker(state, data);
    if (!vehicle.spawn) location_picker = {};
    if (vehicle.spawn) {
        draw_spawn_location(state, id);
    } else if (vehicle.grant_access) {
        char name[framework::station_item_id_limit + 1]{};
        vehicle.existing_name.copy(name, sizeof name - 1);
        if (ImGui::InputText("Placed vehicle name", name, sizeof name)) vehicle.existing_name = name;
        ImGui::TextWrapped("Use the machine's instance name from the map file.");
    }
    if (vehicle.grant_access) ImGui::TextWrapped("Granted vehicles can satisfy matching equipment requirements.");
    const bool valid = valid_mission_vehicle(vehicle) &&
                       (!vehicle.spawn || (state.has_vehicle_location && !location_picker.site));
    ImGui::BeginDisabled(!valid);
    const bool apply = ImGui::Button("Save mission vehicle");
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(saved == vehicles.end());
    const bool remove = ImGui::Button("Remove mission vehicle");
    ImGui::EndDisabled();
    ImGui::PopID();
    if (remove) {
        vehicles.erase(id);
        vehicle = {};
        state.has_vehicle_location = false;
        location_picker = {};
    } else if (apply) vehicles.insert_or_assign(id, vehicle);
    return apply || remove;
}

#endif

bool draw_map_toggles(OfferSettings& settings, [[maybe_unused]] bool& open_map_settings) {
    auto& offers = settings.flags.offers;
    bool reputation_changed = false;
    bool debug_changed = false;
#ifndef DYNAMIC_MISSIONS_EDITOR_TEST
    const framework::gui::FrameScope gui(framework::gui::capture(*api));
    if (gui.has_window()) {
        framework::gui::editor::FooterButton settings_button{"Map-Wide Settings##dynamic_missions"};
        const auto toggles = framework::gui::editor::footer_checkboxes(enable_reputation_label, offers.reputation_enabled,
            debug_offer_pacing_label, offers.debug_fast_offers, draw_checkbox, &settings_button);
        reputation_changed = toggles.left;
        debug_changed = toggles.right;
        open_map_settings = settings_button.pressed;
    } else
#endif
    {
        reputation_changed = draw_checkbox(enable_reputation_label, &offers.reputation_enabled);
        debug_changed = draw_checkbox(debug_offer_pacing_label, &offers.debug_fast_offers);
    }
    if (reputation_changed) {
        settings.reputation_draft_mission.reset();
        settings.reputation_penalty_drafts = {};
    }
    return reputation_changed || debug_changed;
}

bool draw_selected_mission(EditorFrame& frame) {
    auto& offers = frame.settings->flags.offers;
    int id = -1;
    if (!read_game(frame.site + selected_mission_offset, id) || !frame.settings->known_ids.count(id)) {
#ifndef DYNAMIC_MISSIONS_EDITOR_TEST
        location_picker = {};
#endif
        return false;
    }

    auto& flags = offers.dynamic_ids;
    bool enabled = flags.count(id) != 0;
    bool changed = draw_checkbox("Contract-style mission##dynamic_missions", &enabled);
    if (changed) {
        if (enabled) flags.insert(id);
        else {
            flags.erase(id);
            offers.scheduled_unlock_ids.erase(id);
        }
    }
    bool locked = offers.api_unlock_ids.count(id) != 0;
    if (draw_checkbox("Start locked (API)##dynamic_missions", &locked)) {
        if (locked) offers.api_unlock_ids.insert(id);
        else {
            offers.api_unlock_ids.erase(id);
            offers.scheduled_unlock_ids.erase(id);
        }
        changed = true;
    }
#ifndef DYNAMIC_MISSIONS_EDITOR_TEST
    if (enabled) {
        if (locked && !offers.prerequisites.count(id)) changed |= draw_unlock_timing(offers, id);
        const auto data = loaded_vehicle_data(*frame.settings);
        changed |= draw_requirements_form(api->game, frame.site, id, offers.requirements, frame.settings->form,
                                          data ? &data->sizes : nullptr);
        changed |= draw_mission_vehicle(*frame.settings, id, data);
    }
#endif
    if (changed) prune_unlock_rewards(offers, frame.settings->known_ids);
#ifndef DYNAMIC_MISSIONS_EDITOR_TEST
    if (!enabled) location_picker = {};
    changed |= draw_mission_sequence(frame, id, true);
    changed |= draw_mission_sequence(frame, id, false);
    changed |= draw_parcel_purchase_unlock(frame, id);
    changed |= draw_mission_reputation(frame, id);
    changed |= draw_mission_cash_penalties(frame, id, enabled);
#endif
    return changed;
}

void draw_offer_section(EditorFrame& frame) {
    bool changed = false;
    bool open_map_settings = false;
    if (draw_header("Dynamic Missions##dynamic_missions", 0)) {
        changed = draw_selected_mission(frame);
        changed |= draw_map_toggles(*frame.settings, open_map_settings);
    } else {
#ifndef DYNAMIC_MISSIONS_EDITOR_TEST
        location_picker = {};
#endif
    }
#ifndef DYNAMIC_MISSIONS_EDITOR_TEST
    changed |= draw_map_settings_panel(*frame.settings, open_map_settings);
#endif
    if (changed) queue_save(frame);
}

void draw_mission_footer() noexcept {
    try {
        if (current_editor_draw && current_editor_draw->site) {
            auto frame = prepare_editor(current_editor_draw->site);
            if (frame.settings) draw_offer_section(frame);
        }
    } catch (const std::exception& error) {
        api->Log(mod_id, "Dynamic Missions editor: %s", error.what());
    }
    reinterpret_cast<PopTextWrap>(original_pop_text_wrap)();
}

void draw_mission_editor(uintptr_t site, uintptr_t editor, uintptr_t context) noexcept {
    MissionEditorDraw draw{site};
    auto* previous = std::exchange(current_editor_draw, &draw);
#ifndef DYNAMIC_MISSIONS_EDITOR_TEST
    const auto camera = std::exchange(current_editor_camera, context);
#endif
    reinterpret_cast<DrawEditor>(original_editor)(site, editor, context);
    current_editor_draw = previous;
    const bool switched = go_to_editor_mission(site, editor, draw.goto_mission);
#ifndef DYNAMIC_MISSIONS_EDITOR_TEST
    if (switched) location_picker = {};
    current_editor_camera = camera;
#else
    (void)switched;
#endif
}

}

#ifndef DYNAMIC_MISSIONS_EDITOR_TEST
#include "builder_bridge.inl"
#endif

BOOL WINAPI DllMain(HINSTANCE, DWORD reason, LPVOID) {
    if (reason != DLL_PROCESS_ATTACH) return TRUE;
    api = MLBind();
    if (!api || api->version < 3 || !api->game || !api->game_id || !api->HookCall ||
        std::strcmp(api->game_id, target_build) != 0)
        return TRUE;

#ifndef DYNAMIC_MISSIONS_EDITOR_TEST
    if (!initialize_player_offers(*api))
        api->Log(mod_id, "Player offer hooks unavailable");
    if (!native_requirements_widgets_available(api->game)) {
        api->Log(mod_id, "Native mission editor widgets did not match the supported build");
        return TRUE;
    }
    if (!initialize_location_picker(*api)) api->Log(mod_id, "Mission spawn location picking unavailable");
#endif
    draw_header = reinterpret_cast<DrawEditorHeader>(api->game + editor_collapsing_header_rva);
    draw_checkbox = reinterpret_cast<DrawEditorCheckbox>(api->game + editor_checkbox_rva);
    if (matches_native(api->game, editor_select_mission_rva,
            {0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x55, 0x57, 0x56, 0x53, 0x48, 0x83, 0xec, 0x40}))
        select_editor_mission = reinterpret_cast<SelectEditorMission>(api->game + editor_select_mission_rva);
    if (api->HookCall(mod_id, editor_draw_call, editor_draw_function,
                      reinterpret_cast<void*>(&draw_mission_editor), &original_editor) &&
        api->HookCall(mod_id, editor_footer_call, pop_text_wrap_function,
                      reinterpret_cast<void*>(&draw_mission_footer), &original_pop_text_wrap))
        api->Log(mod_id, "Dynamic Missions 0.1.77 editor hooks installed for %s", target_build);
    else
        api->Log(mod_id, "Dynamic Missions editor hooks unavailable");
    return TRUE;
}
