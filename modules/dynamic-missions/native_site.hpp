#pragma once

#include "editor_flags.hpp"
#include "modloader.h"

#include <future>
#include <initializer_list>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>

namespace dynamic_missions {
namespace fs = std::filesystem;

inline constexpr uintptr_t site_filename_offset = 0x5D20;
inline constexpr uintptr_t site_missions_offset = 0x5F78;
inline constexpr uintptr_t selected_mission_offset = 0x5F90;
inline constexpr uintptr_t mission_title_offset = 0x0;
inline constexpr uintptr_t mission_brief_offset = 0x20;
inline constexpr uintptr_t mission_id_offset = 0xC8;
inline constexpr uintptr_t mission_stride = 0xD0;
inline constexpr uintptr_t mission_tasks_offset = 0x90;
inline constexpr uintptr_t gameplay_tasks_offset = 0x5F38;
inline constexpr uintptr_t gameplay_tick_offset = 0x174BC;
inline constexpr uintptr_t task_stride = 0x1E0;
inline constexpr uintptr_t task_mission_index_offset = 0x1D8;
inline constexpr uintptr_t task_progress_stride = 0xA0;
inline constexpr uintptr_t task_level_fraction_offset = 0x4;
inline constexpr uintptr_t task_level_red_cells_offset = 0x10;
// Offsets from the task kind field in the native Mission editor's task copy.
inline constexpr uintptr_t task_machine_name_offset = 0x68;
inline constexpr uintptr_t task_center_x_offset = 0x140;
inline constexpr uintptr_t task_center_z_offset = 0x144;
inline constexpr uintptr_t task_radius_offset = 0x148;
inline constexpr uintptr_t task_size_x_offset = 0x14C;
inline constexpr uintptr_t task_size_z_offset = 0x150;
inline constexpr uintptr_t task_yaw_offset = 0x154;
inline constexpr uintptr_t task_share_offset = 0x160;
inline constexpr uintptr_t task_tonnes_offset = 0x198;
inline constexpr uintptr_t task_depth_offset = 0x1A4;
// The native task credit routine pays this amount when it is positive.
inline constexpr uintptr_t task_pay_offset = 0x1D4;
inline constexpr size_t max_editor_missions = 4096;

// Build 27535554 stores element counts, including for borrowed arrays.
struct NativeRange {
    uintptr_t first;
    size_t count;
    size_t capacity;

    uintptr_t end(size_t stride) const { return first + count * stride; }
};
static_assert(sizeof(NativeRange) == 0x18);

inline thread_local MLImGui game_frame_gui{};

inline bool matches_native(const uint8_t* game, uint32_t rva, std::initializer_list<uint8_t> bytes) {
    return game && std::memcmp(game + rva, bytes.begin(), bytes.size()) == 0;
}

template<class Work>
auto run_on_worker(Work work) {
    // The returned future can be discarded without blocking the game's render thread.
    std::packaged_task<std::invoke_result_t<Work>()> task(std::move(work));
    auto result = task.get_future();
    std::thread(std::move(task)).detach();
    return result;
}

inline bool copy_from_game(uintptr_t address, void* data, size_t size) {
    SIZE_T copied = 0;
    return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address), data, size, &copied) &&
           copied == size;
}

template<class T>
bool read_game(uintptr_t address, T& value) {
    return copy_from_game(address, &value, sizeof(value));
}

inline fs::path local_site_path(uintptr_t site, const fs::path& root) {
    struct NativeString { uintptr_t data; size_t size; };
    NativeString filename{};
    if (!read_game(site + site_filename_offset, filename) || filename.size == 0 || filename.size > 32767)
        return {};

    std::string bytes(filename.size, '\0');
    if (!copy_from_game(filename.data, bytes.data(), bytes.size()) || bytes.find('\0') != std::string::npos)
        return {};
    const auto path = fs::u8path(bytes).lexically_normal();
    return dynamic_missions::is_local_site(path, root) ? path : fs::path{};
}

inline std::optional<NativeRange> native_range(uintptr_t address, size_t stride) {
    NativeRange range{};
    if (!read_game(address, range) || !stride || (!range.first && range.capacity) ||
        range.count > range.capacity || range.count > max_editor_missions ||
        range.capacity > (UINTPTR_MAX - range.first) / stride)
        return std::nullopt;
    return range;
}

inline std::optional<MissionIds> mission_ids(uintptr_t site) {
    const auto missions = native_range(site + site_missions_offset, mission_stride);
    if (!missions) return std::nullopt;
    MissionIds ids;
    for (auto mission = missions->first; mission < missions->end(mission_stride); mission += mission_stride) {
        int id = -1;
        if (!read_game(mission + mission_id_offset, id) || id < 0 || !ids.insert(id).second)
            return std::nullopt;
    }
    return ids;
}

inline std::optional<std::vector<TaskParameters>> mission_tasks(uintptr_t site, int mission_id) {
    const auto missions = native_range(site + site_missions_offset, mission_stride);
    if (!missions) return std::nullopt;
    for (auto mission = missions->first; mission < missions->end(mission_stride); mission += mission_stride) {
        int id = -1;
        if (!read_game(mission + mission_id_offset, id)) return std::nullopt;
        if (id != mission_id) continue;

        const auto tasks = native_range(mission + mission_tasks_offset, task_stride);
        if (!tasks) return std::nullopt;
        std::vector<TaskParameters> parameters;
        parameters.reserve(tasks->count);
        for (auto task = tasks->first; task < tasks->end(task_stride); task += task_stride) {
            int kind = -1;
            if (!read_game(task, kind)) return std::nullopt;
            TaskParameters data{static_cast<TaskKind>(kind)};
            if (data.kind == TaskKind::level || data.kind == TaskKind::strip || data.kind == TaskKind::cover) {
                if (!read_game(task + task_size_x_offset, data.size_x) ||
                    !read_game(task + task_size_z_offset, data.size_z)) return std::nullopt;
            }
            if (data.kind == TaskKind::cover) {
                if (!read_game(task + task_share_offset, data.share) ||
                    !read_game(task + task_depth_offset, data.depth)) return std::nullopt;
            }
            if (data.kind == TaskKind::fill || data.kind == TaskKind::sold || data.kind == TaskKind::crush) {
                if (!read_game(task + task_tonnes_offset, data.tonnes)) return std::nullopt;
            }
            parameters.push_back(data);
        }
        return parameters;
    }
    return std::nullopt;
}

// Resolve the parent on the worker before opening a sidecar reached through a junction.
inline fs::path checked_sidecar(const fs::path& site, const fs::path& root) {
    const auto resolved_site = fs::canonical(site.parent_path()) / site.filename();
    if (!dynamic_missions::is_local_site(resolved_site, fs::canonical(root)))
        throw std::runtime_error("Site directory resolves outside the local player sites");
    return dynamic_missions::offer_flags_path(resolved_site);
}

inline const fs::path& local_sites_root() {
    static const auto root = [] {
        wchar_t app_data[MAX_PATH]{};
        const DWORD size = GetEnvironmentVariableW(L"APPDATA", app_data, MAX_PATH);
        return size && size < MAX_PATH ? fs::path(app_data) / L"Dirt Town" : fs::path{};
    }();
    return root;
}

}
