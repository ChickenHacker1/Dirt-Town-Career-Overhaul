#pragma once

#include "editor_flags.hpp"

#include <cstdint>
#include <cstddef>
#include <map>
#include <string>
#include <vector>

namespace dynamic_missions {
struct LevelPreview {
    int mission_id;
    size_t task_index;
    uint32_t fraction_bits;
    uint32_t red_cells;
};

struct ObjectiveLine {
    std::string label;
    std::string progress;
};

struct ObjectivePreviews {
    std::map<int, std::vector<ObjectiveLine>> lines;
    std::vector<LevelPreview> levels;
    std::map<int, double> expected_payouts;
};

ObjectivePreviews preview_job_objectives(const uint8_t* game, uintptr_t site, const MissionIds& pending);
}
