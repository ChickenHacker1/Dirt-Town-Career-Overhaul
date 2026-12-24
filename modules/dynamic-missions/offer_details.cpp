#include "offer_details.hpp"
#include "native_site.hpp"

#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace dynamic_missions {
namespace {

// Dirt Town 8bc760ee0dcf. These are the input constructor and the terrain
// sampler used by the stock evaluator, without the progress or payout update.
constexpr uint32_t make_job_inputs_rva = 0xE795E0;
constexpr uint32_t release_job_inputs_rva = 0x1A163A0;
constexpr uint32_t sample_level_rva = 0x41A3D0;
constexpr uint32_t format_objective_rva = 0x1308A30;
constexpr uint32_t release_string_rva = 0x1CB3910;
constexpr uintptr_t task_name_offset = 0x8;
constexpr uintptr_t task_sheet_offset = 0x28;

bool native_level_preview_available(const uint8_t* game) {
    return matches_native(game, make_job_inputs_rva, {0x41, 0x54, 0x55, 0x57, 0x56, 0x53, 0x48, 0x81, 0xec, 0x10, 0x01}) &&
           matches_native(game, release_job_inputs_rva, {0x53, 0x48, 0x83, 0xec, 0x20, 0x48, 0x8b, 0x81, 0x00, 0x02}) &&
           matches_native(game, sample_level_rva, {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x55, 0x57, 0x56, 0x53, 0x48, 0x81, 0xec, 0x18}) &&
           matches_native(game, format_objective_rva + 0x1c, {0x48, 0x89, 0xcb, 0x48, 0x89, 0xd6, 0x4c, 0x89, 0xc7, 0x44, 0x89, 0xcd}) &&
           matches_native(game, release_string_rva, {0x48, 0x8b, 0x01, 0x48, 0x83, 0xc1, 0x10, 0x48, 0x39, 0xc8});
}

using MakeJobInputs = void (*)(void*, uintptr_t);
using Release = void (*)(void*);
using SampleLevel = uint64_t (*)(uintptr_t, float, const void*, const void*);
using FormatObjective = void (*)(void*, uintptr_t, const void*, bool, const void*);

constexpr std::array<const char*, 24> task_labels{{
    "Reach", "Level", "Fill", "Jump", "Find", "Move rocks", "Clear", "Clear stones",
    "Strip", "Create an island", "Sell material", "Crush material", "Blast", "Build track",
    "Run laps", "Drop", "Placeholder", "Build a pile", "Remove material above target height",
    "Cross gap", "Drain", "Rescue", "Cover", "Clear vegetation",
}};

std::string task_string(uintptr_t address) {
    struct Text { uintptr_t data; size_t size; };
    Text native{};
    if (!read_game(address, native) || native.size == 0 || native.size > 4096) return {};
    std::string text(native.size, '\0');
    if (!copy_from_game(native.data, text.data(), text.size())) return {};
    return text;
}

struct LevelInputs {
    const uint8_t* game;
    uint8_t* inputs;

    LevelInputs(const uint8_t* game, uintptr_t site, uint8_t* inputs) : game(game), inputs(inputs) {
        reinterpret_cast<MakeJobInputs>(game + make_job_inputs_rva)(inputs, site);
    }
    ~LevelInputs() { reinterpret_cast<Release>(game + release_job_inputs_rva)(inputs); }

    std::optional<LevelPreview> sample(uintptr_t task, int mission_id, size_t task_index) const {
        float cell_size = 0.f;
        std::memcpy(&cell_size, inputs, sizeof cell_size);
        if (!std::isfinite(cell_size) || cell_size <= 0.f) return std::nullopt;
        const auto measured = reinterpret_cast<SampleLevel>(game + sample_level_rva)(
            task, cell_size, inputs + 8, inputs + 0x70);
        return LevelPreview{mission_id, task_index, static_cast<uint32_t>(measured), static_cast<uint32_t>(measured >> 32)};
    }

    std::string describe(uintptr_t task, const LevelPreview& preview) const {
        // The native evaluator writes the returned fraction and red-cell
        // count into these fields. The preview uses a private progress record.
        alignas(16) std::array<uint8_t, task_progress_stride> progress{};
        std::memcpy(progress.data() + task_level_fraction_offset, &preview.fraction_bits, sizeof preview.fraction_bits);
        std::memcpy(progress.data() + task_level_red_cells_offset, &preview.red_cells, sizeof preview.red_cells);

        alignas(16) std::array<uint8_t, 0x14> result{};
        const int no_completion_tick = -1;
        std::memcpy(result.data(), &no_completion_tick, sizeof no_completion_tick);
        struct GameString {
            Release release;
            alignas(8) std::array<uint8_t, 32> buffer{};
            ~GameString() { release(buffer.data()); }
        } formatted{reinterpret_cast<Release>(game + release_string_rva)};
        reinterpret_cast<FormatObjective>(game + format_objective_rva)(
            formatted.buffer.data(), task, progress.data(), false, result.data());
        return task_string(reinterpret_cast<uintptr_t>(formatted.buffer.data()));
    }
};

std::string authored_objective(uintptr_t task, TaskKind kind, std::string name) {
    if (const auto sheet = task_string(task + task_sheet_offset); !sheet.empty()) return sheet;
    const auto index = static_cast<size_t>(kind);
    const auto type = index < task_labels.size() ? task_labels[index] : "Objective";
    std::string line = type;
    if (!name.empty()) line += " · " + name;
    if (kind == TaskKind::fill || kind == TaskKind::sold || kind == TaskKind::crush) {
        float tonnes = 0.f;
        if (read_game(task + task_tonnes_offset, tonnes) && std::isfinite(tonnes) && tonnes > 0.f) {
            char quantity[48]{};
            std::snprintf(quantity, sizeof quantity, " (%.3g t)", static_cast<double>(tonnes));
            line += quantity;
        }
    }
    return line;
}

}

ObjectivePreviews preview_job_objectives(const uint8_t* game, uintptr_t site, const MissionIds& pending) {
    ObjectivePreviews descriptions;
    const auto missions = native_range(site + site_missions_offset, mission_stride);
    const auto tasks = native_range(site + gameplay_tasks_offset, task_stride);
    if (!missions || !tasks) return descriptions;

    std::vector<int> ids;
    for (auto mission = missions->first; mission < missions->end(mission_stride); mission += mission_stride) {
        int id = -1;
        if (!read_game(mission + mission_id_offset, id)) return {};
        ids.push_back(id);
        if (pending.count(id)) descriptions.expected_payouts.emplace(id, 0.0);
    }

    alignas(16) std::array<uint8_t, 0x210> level_storage{};
    std::optional<LevelInputs> level;
    const bool preview_levels = native_level_preview_available(game);
    for (auto task = tasks->first; task < tasks->end(task_stride); task += task_stride) {
        int index = -1;
        if (!read_game(task + task_mission_index_offset, index)) {
            descriptions.expected_payouts.clear();
            continue;
        }
        if (index < 0 || static_cast<size_t>(index) >= ids.size() || !pending.count(ids[index])) continue;
        const int mission_id = ids[index];
        int raw_kind = -1;
        if (!read_game(task, raw_kind)) {
            descriptions.expected_payouts.erase(mission_id);
            continue;
        }
        const auto kind = static_cast<TaskKind>(raw_kind);
        if (auto payout = descriptions.expected_payouts.find(mission_id);
            payout != descriptions.expected_payouts.end() && kind != TaskKind::todo) {
            float pay = 0.f;
            if (!read_game(task + task_pay_offset, pay) || !std::isfinite(pay))
                descriptions.expected_payouts.erase(payout);
            else if (pay > 0.f)
                payout->second += pay;
        }
        auto name = task_string(task + task_name_offset);
        std::string progress;
        if (kind == TaskKind::level && preview_levels) {
            if (!level) level.emplace(game, site, level_storage.data());
            if (const auto preview = level->sample(task, mission_id, (task - tasks->first) / task_stride)) {
                progress = level->describe(task, *preview);
                descriptions.levels.push_back(*preview);
            }
            if (!progress.empty()) {
                if (name.empty()) name = "Pad";
                else if (name.front() >= 'a' && name.front() <= 'z') name.front() -= 'a' - 'A';
            }
        }
        if (progress.empty()) name = authored_objective(task, kind, std::move(name));
        descriptions.lines[mission_id].push_back({std::move(name), std::move(progress)});
    }
    return descriptions;
}

}
