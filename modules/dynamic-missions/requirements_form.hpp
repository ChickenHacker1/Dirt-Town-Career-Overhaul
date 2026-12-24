#pragma once

#include "mission_requirements.hpp"

#include <cstdint>
#include <map>

namespace dynamic_missions {
// Native ImGui widgets on Dirt Town 8bc760ee0dcf.
inline constexpr uint32_t editor_collapsing_header_rva = 0x18EC770;
inline constexpr uint32_t editor_checkbox_rva = 0x18E9C20;
using DrawEditorHeader = bool (*)(const char* label, int flags);
using DrawEditorCheckbox = bool (*)(const char* label, bool* value);

struct VehicleSizeDraft {
    std::array<char, 32> minimum{}, maximum{};
    VehicleSizeRange displayed;
    bool invalid = false;
};

struct RequirementsFormState {
    int mission_id = -1;
    std::map<VehicleCategory, VehicleSizeDraft> size_drafts;
};

bool native_requirements_widgets_available(const uint8_t* game);
bool draw_requirements_form(const uint8_t* game, uintptr_t site, int id,
                            std::map<int, RequirementOverrides>& saved, RequirementsFormState& form,
                            const VehicleSizes* loaded_sizes);
}
