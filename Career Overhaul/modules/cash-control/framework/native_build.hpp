#pragma once

#include "modloader.h"
#include <cstdint>
#include <cstring>

namespace native_build {
inline constexpr char game_id[] = "8bc760ee0dcf";
inline constexpr uintptr_t online_offset = 0x163B8;
// Network setup assigns these after the terrain has loaded. The host
// flag is meaningful only while online. Neither field is a profile ID.
inline constexpr uintptr_t host_offset = 0x15B39;

inline bool online(uintptr_t site) {
    return site && *reinterpret_cast<const uint8_t*>(site + online_offset);
}

inline bool guest(uintptr_t site) {
    return online(site) && !*reinterpret_cast<const uint8_t*>(site + host_offset);
}

inline constexpr uintptr_t editor_mode_offset = 0x10740;
inline constexpr uintptr_t read_only_world_offset = 0x163BA;

inline bool supported(const MLApi& api) {
    return api.version >= 3 && api.game && api.game_id && api.HookCall &&
           std::strcmp(api.game_id, game_id) == 0;
}
}
