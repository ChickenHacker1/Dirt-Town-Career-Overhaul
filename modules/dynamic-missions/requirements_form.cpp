#include "requirements_form.hpp"
#include "native_site.hpp"

#include <imgui.h>

#include <array>
#include <cfloat>
#include <charconv>
#include <cstdio>
#include <utility>

namespace dynamic_missions {
namespace {

// Dirt Town 8bc760ee0dcf. Use the same native widgets as the surrounding
// mission form while its editor window is current. ML_FRAME is for the HUD.
constexpr uint32_t text_unformatted_rva = 0x18D32F0;
constexpr uint32_t input_text_multiline_rva = 0x18E40B0;
constexpr uint32_t input_text_with_hint_rva = 0x18E40F0;
constexpr uint32_t text_line_height_with_spacing_rva = 0x1849F80;
constexpr uint32_t same_line_rva = 0x18493C0;
constexpr uint32_t next_item_width_rva = 0x1849730;
constexpr uint32_t button_rva = 0x18D5B70;
using TextUnformatted = void (*)(const char*, const char*);
using InputTextMultiline = bool (*)(const char*, char*, size_t, const ImVec2&,
                                    ImGuiInputTextFlags, ImGuiInputTextCallback, void*);
using InputTextWithHint = bool (*)(const char*, const char*, char*, size_t,
                                   ImGuiInputTextFlags, ImGuiInputTextCallback, void*);
using TextLineHeight = float (*)();
using SameLine = void (*)(float, float);
using NextItemWidth = void (*)(float);
using Button = bool (*)(const char*, const ImVec2&);

bool draw_exact_model_requirements(const uint8_t* game, const VehicleIds& ids) {
    const auto text = reinterpret_cast<TextUnformatted>(game + text_unformatted_rva);
    const auto header = reinterpret_cast<DrawEditorHeader>(game + editor_collapsing_header_rva);
    if (!header("Review previously selected models##dynamic_legacy_models", 0)) return false;
    framework::StationCatalog station{};
    if (const auto read_catalog = framework::station_catalog_reader(game)) read_catalog(&station);
    const auto catalog = catalog_vehicles(station);
    for (const auto& id : ids) {
        const auto model = catalog.find(id);
        const auto label = model == catalog.end() ? id : model->second + " (" + id + ")";
        text(label.c_str(), nullptr);
    }
    const auto button = reinterpret_cast<Button>(game + button_rva);
    return button("Replace with suggested categories", ImVec2{});
}

bool edit_vehicle_size(const uint8_t* game, const VehicleCategorySpec& spec, const std::string& id,
                        const VehicleSizeRange& estimate, std::optional<VehicleSizeRange>& override,
                        RequirementsFormState& form) {
    const auto range = override.value_or(estimate);
    auto& draft = form.size_drafts[spec.category];
    auto& minimum = draft.minimum;
    auto& maximum = draft.maximum;
    if (!draft.invalid && !(draft.displayed == range)) {
        minimum.fill('\0');
        maximum.fill('\0');
        if (range.minimum) std::to_chars(minimum.data(), minimum.data() + minimum.size() - 1, *range.minimum);
        if (range.maximum) std::to_chars(maximum.data(), maximum.data() + maximum.size() - 1, *range.maximum);
        draft.displayed = range;
    }
    const auto width = reinterpret_cast<TextLineHeight>(game + text_line_height_with_spacing_rva)() * 4.0f;
    const auto same_line = reinterpret_cast<SameLine>(game + same_line_rva);
    const auto next_width = reinterpret_cast<NextItemWidth>(game + next_item_width_rva);
    const auto input = reinterpret_cast<InputTextWithHint>(game + input_text_with_hint_rva);
    const auto text = reinterpret_cast<TextUnformatted>(game + text_unformatted_rva);
    same_line(width * 2.0f, -1.0f);
    next_width(width);
    const auto minimum_label = "min###dynamic_vehicle_min_" + id;
    bool edited = input(minimum_label.c_str(), "Any", minimum.data(), minimum.size(),
                        ImGuiInputTextFlags_CharsScientific, nullptr, nullptr);
    same_line(0.0f, -1.0f);
    next_width(width);
    const auto maximum_label = "max###dynamic_vehicle_max_" + id;
    edited |= input(maximum_label.c_str(), "Any", maximum.data(), maximum.size(),
                    ImGuiInputTextFlags_CharsScientific, nullptr, nullptr);
    same_line(0.0f, -1.0f);
    text(spec.size_label, nullptr);

    VehicleSizeRange entered;
    draft.invalid = !parse_size_bound(minimum.data(), entered.minimum) ||
                    !parse_size_bound(maximum.data(), entered.maximum) || !entered.valid();
    if (draft.invalid) {
        text("Use positive limits with min at most max. Last valid limits kept.", nullptr);
        return false;
    }
    if (!edited || range == entered) return false;
    override = entered;
    draft.displayed = entered;
    return true;
}

bool draw_vehicle_categories(const uint8_t* game, int mission_id, VehicleRequirements& selected,
                             const RequirementSuggestions& suggestions, RequirementsFormState& form,
                             const VehicleSizes* loaded_sizes) {
    const auto text = reinterpret_cast<TextUnformatted>(game + text_unformatted_rva);
    text("Each checked category needs one matching vehicle.", nullptr);
    const auto checkbox = reinterpret_cast<DrawEditorCheckbox>(game + editor_checkbox_rva);
    bool changed = false;
    for (const auto& spec : vehicle_categories) {
        const auto id = std::to_string(mission_id) + "_" + std::string(spec.key);
        const auto label = std::string(spec.label) + "###dynamic_vehicle_category_" + id;
        bool checked = selected.count(spec.category) != 0;
        if (checkbox(label.c_str(), &checked)) {
            if (checked) selected.try_emplace(spec.category);
            else {
                selected.erase(spec.category);
                form.size_drafts.erase(spec.category);
            }
            changed = true;
        }
        if (checked && spec.size_label) {
            auto& override = selected.at(spec.category);
            VehicleSizeRange range;
            const char* status = nullptr;
            const auto estimate = suggestions.size_estimates.find(spec.category);
            if (!override && estimate != suggestions.size_estimates.end()) {
                if (!loaded_sizes) {
                    status = "Checking loaded vehicle sizes.";
                } else if (const auto sizes = loaded_sizes->find(spec.category); sizes != loaded_sizes->end()) {
                    if (const auto match = constrain_vehicle_range(estimate->second, sizes->second)) range = *match;
                    else status = "No measured vehicle fits the task estimate. Review the size limits.";
                } else {
                    status = "No size measurements for loaded vehicles in this category.";
                }
            }
            changed |= edit_vehicle_size(game, spec, id, range, override, form);
            if (status && !override) text(status, nullptr);
        }
    }
    return changed;
}

bool edit_field(const uint8_t* game, int mission_id, const char* label, const char* key,
                const std::string& suggested, std::optional<std::string>& edited) {
    const auto& text = edited ? *edited : suggested;
    std::array<char, requirement_text_limit + 1> buffer{};
    text.copy(buffer.data(), buffer.size() - 1);
    char id[80]{};
    std::snprintf(id, sizeof id, "##dynamic_missions_%s_%d", key, mission_id);
    reinterpret_cast<TextUnformatted>(game + text_unformatted_rva)(label, nullptr);
    const auto line_height = reinterpret_cast<TextLineHeight>(game + text_line_height_with_spacing_rva);
    const auto input = reinterpret_cast<InputTextMultiline>(game + input_text_multiline_rva);
    const ImVec2 size(-FLT_MIN, line_height() * 2.5f);
    if (!input(id, buffer.data(), buffer.size(), size, ImGuiInputTextFlags_None, nullptr, nullptr)) return false;
    edited = buffer.data();
    return true;
}

}

bool native_requirements_widgets_available(const uint8_t* game) {
    return matches_native(game, editor_collapsing_header_rva, {0x48, 0x83, 0xec, 0x38, 0x48, 0x8b, 0x05, 0x15, 0x9f, 0x62, 0x00}) &&
           matches_native(game, editor_checkbox_rva, {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x55, 0x57, 0x56, 0x53, 0x48, 0x81, 0xec, 0xe8}) &&
           matches_native(game, text_unformatted_rva, {0x41, 0xb8, 0x01, 0, 0, 0, 0xe9, 0xd5, 0xf9, 0xff, 0xff}) &&
           matches_native(game, input_text_multiline_rva, {0x48, 0x83, 0xec, 0x48, 0x48, 0x8b, 0x84, 0x24, 0x80}) &&
           matches_native(game, input_text_with_hint_rva, {0x48, 0x83, 0xec, 0x58, 0x48, 0x8b, 0x84, 0x24, 0x90}) &&
           matches_native(game, text_line_height_with_spacing_rva, {0x48, 0x8b, 0x05, 0xa1, 0x07, 0xa7, 0x00}) &&
           matches_native(game, same_line_rva, {0x48, 0x8b, 0x15, 0x61, 0x13, 0xa7, 0x00}) &&
           matches_native(game, next_item_width_rva, {0x48, 0x8b, 0x05, 0xf1, 0x0f, 0xa7, 0x00}) &&
           matches_native(game, button_rva, {0x41, 0x57, 0x41, 0x56, 0x57, 0x56, 0x53, 0x48, 0x81, 0xec, 0x90});
}

bool draw_requirements_form(const uint8_t* game, uintptr_t site, int id,
                            std::map<int, RequirementOverrides>& saved, RequirementsFormState& form,
                            const VehicleSizes* loaded_sizes) {
    const auto header = reinterpret_cast<DrawEditorHeader>(game + editor_collapsing_header_rva);
    if (!header("Equipment requirements##dynamic_missions", 0)) return false;
    if (form.mission_id != id) {
        form.mission_id = id;
        form.size_drafts.clear();
    }
    const auto text = reinterpret_cast<TextUnformatted>(game + text_unformatted_rva);
    const auto tasks = mission_tasks(site, id);
    const auto suggestions = tasks ? suggest_requirements(*tasks) : RequirementSuggestions{};
    const auto saved_fields = saved.find(id);
    RequirementOverrides fields = saved_fields == saved.end() ? RequirementOverrides{} : saved_fields->second;
    bool changed = false;
    const bool exact_models = fields.required_vehicles && !fields.required_vehicles->empty();
    if (exact_models) {
        if (draw_exact_model_requirements(game, *fields.required_vehicles)) {
            fields.required_vehicles.reset();
            fields.vehicle_categories.reset();
            form.size_drafts.clear();
            changed = true;
        }
    } else {
        auto selected = fields.vehicle_categories.value_or(
            fields.required_vehicles ? VehicleRequirements{} : suggestions.vehicle_categories);
        if (draw_vehicle_categories(game, id, selected, suggestions, form, loaded_sizes)) {
            fields.vehicle_categories = std::move(selected);
            fields.required_vehicles.reset();
            changed = true;
        }
    }
    changed |= edit_field(game, id, "Site resources", "site_resources", suggestions.site_resources,
                          fields.site_resources);

    if (fields.legacy_equipment_note && !fields.legacy_equipment_note->empty() &&
        !fields.required_vehicles && !fields.vehicle_categories) {
        text("Previous equipment note. Review the vehicle selections.", nullptr);
        text(fields.legacy_equipment_note->c_str(), nullptr);
    }
    if (!tasks) {
        text("Task suggestions unavailable", nullptr);
    } else if (suggestions.incomplete_objective) {
        text("Replace the todo task with a playable objective.", nullptr);
    } else if (suggestions.needs_review) {
        text("Review these requirements for this site.", nullptr);
    }
    const auto button = reinterpret_cast<Button>(game + button_rva);
    const bool resettable = fields.site_resources ||
        (!exact_models && (fields.required_vehicles || fields.vehicle_categories));
    if (resettable && button("Restore automatic suggestions", ImVec2{})) {
        if (!exact_models) {
            fields.required_vehicles.reset();
            fields.vehicle_categories.reset();
            form.size_drafts.clear();
        }
        fields.site_resources.reset();
        changed = true;
    }
    if (changed) {
        if (fields.required_vehicles || fields.vehicle_categories || fields.site_resources || fields.legacy_equipment_note)
            saved[id] = std::move(fields);
        else saved.erase(id);
    }
    return changed;
}

}
