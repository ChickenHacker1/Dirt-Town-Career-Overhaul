#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>

namespace native_machines {
inline constexpr uintptr_t physics_world_offset = 0x4A40;
inline constexpr uintptr_t world_machines_offset = 0x15760;
inline constexpr uintptr_t world_machines_count_offset = 0x15768;
inline constexpr uintptr_t world_model_data_offset = 0x15778;
inline constexpr uintptr_t world_model_data_count_offset = 0x15780;
// The game now resolves both excavator interfaces through the machine vtable.
inline constexpr uintptr_t excavator_virtual_offset = 0x60;
inline constexpr uintptr_t excavator_tool_virtual_offset = 0x318;
inline uintptr_t excavator_coupler(uintptr_t machine) {
    using Get = uintptr_t (*)(uintptr_t);
    const auto table = *reinterpret_cast<const uintptr_t*>(machine);
    return (*reinterpret_cast<const Get*>(table + excavator_virtual_offset))(machine);
}
inline constexpr uintptr_t hitch_holder_virtual_offset = 0x50;
inline constexpr uintptr_t placed_attachment_choice_offset = 0x130;
inline constexpr uintptr_t placed_attachment_model_offset = 0x150;
inline constexpr uintptr_t placed_owned_offset = 0x1E9;
// The active load-out has one track feeder and a row per truck. Truck
// and tipper slots change as trucks leave the site and return.
inline constexpr uintptr_t loadout_active_offset = 0x15990;
inline constexpr uintptr_t loadout_feeder_offset = 0x15998;
inline constexpr uintptr_t loadout_rows_offset = 0x159A0;
inline constexpr uintptr_t loadout_count_offset = 0x159A8;
inline constexpr size_t loadout_stride = 0xF0;
inline constexpr size_t loadout_truck_offset = 0x40;
inline constexpr size_t loadout_tipper_offset = 0x44;
inline constexpr uintptr_t order_pending_offset = 0x11458;
inline constexpr uintptr_t dispatch_pending_offset = 0x15AD0;
inline constexpr uintptr_t dispatch_targets_offset = 0x15AE8;
inline constexpr uintptr_t dispatch_effect_offset = 0x15AF0;
inline constexpr uintptr_t local_player_offset = 0x15C14;
inline constexpr uint32_t placed_model_rva = 0xD521B0;
inline constexpr uint8_t placed_model_prologue[]{0x57,0x56,0x53,0x48,0x83,0xec,0x20,0x4c,0x8b,0x81,0x68,0x57,0x01,0x00};
inline constexpr uint32_t remove_vehicle_rva = 0x10B9670;
inline constexpr uint8_t remove_vehicle_prologue[]{0x41,0x56,0x55,0x57,0x56,0x53,0x48,0x83,0xec,0x40,0x89,0xd6,0x48,0x89,0xcb};

inline uint32_t local_player(uintptr_t site) {
    return *reinterpret_cast<const uint32_t*>(site + local_player_offset);
}

inline bool station_dispatch_active(uintptr_t site) {
    constexpr uint64_t target_signs = 0x8000000080000000ull;
    return *reinterpret_cast<const uint8_t*>(site + order_pending_offset) ||
           *reinterpret_cast<const uintptr_t*>(site + dispatch_pending_offset) ||
           (*reinterpret_cast<const uint64_t*>(site + dispatch_targets_offset) & target_signs) != target_signs ||
           *reinterpret_cast<const uint8_t*>(site + dispatch_effect_offset);
}

struct Slots {
    uintptr_t first, count;

    bool valid() const { return !count || (first && count <= (UINTPTR_MAX - first) / sizeof(uintptr_t)); }
    size_t size() const { return valid() ? count : 0; }
    uintptr_t at(size_t index) const { return index < size() ? reinterpret_cast<const uintptr_t*>(first)[index] : 0; }
};

inline Slots read_slots(uintptr_t site, uintptr_t first, uintptr_t count) {
    return {*reinterpret_cast<const uintptr_t*>(site + first), *reinterpret_cast<const uintptr_t*>(site + count)};
}

inline Slots roster(uintptr_t site) { return read_slots(site, world_machines_offset, world_machines_count_offset); }
inline Slots models(uintptr_t site) { return read_slots(site, world_model_data_offset, world_model_data_count_offset); }

inline bool loadout_machine(uintptr_t site, size_t slot) {
    if (!site || slot > INT32_MAX) return false;
    // An inactive controller clears the feeder index to zero, a valid slot.
    if (*reinterpret_cast<const uint8_t*>(site + loadout_active_offset) &&
        *reinterpret_cast<const size_t*>(site + loadout_feeder_offset) == slot) return true;
    const auto rows = read_slots(site, loadout_rows_offset, loadout_count_offset);
    if (!rows.count) return false;
    if (!rows.first || rows.count > 65536 || rows.count > (UINTPTR_MAX - rows.first) / loadout_stride)
        return true; // An invalid list cannot establish that the machine is safe to sell.
    for (size_t i = 0; i < rows.count; ++i) {
        const auto row = rows.first + i * loadout_stride;
        if (*reinterpret_cast<const int32_t*>(row + loadout_truck_offset) == static_cast<int32_t>(slot) ||
            *reinterpret_cast<const int32_t*>(row + loadout_tipper_offset) == static_cast<int32_t>(slot)) return true;
    }
    return false;
}

inline bool starts_owned(uintptr_t metadata) {
    return metadata && *reinterpret_cast<const uint8_t*>(metadata + placed_owned_offset);
}

struct ModelId { const char* data; size_t size; };

inline std::string_view model_id(uintptr_t metadata, size_t maximum) {
    if (!metadata) return {};
    // The placed model record starts with the registry ID. The simulation
    // object's own name belongs to one instance of that model.
    ModelId model{};
    std::memcpy(&model, reinterpret_cast<const void*>(metadata), sizeof model);
    return model.data && model.size <= maximum ? std::string_view(model.data, model.size) : std::string_view{};
}
} // namespace native_machines
