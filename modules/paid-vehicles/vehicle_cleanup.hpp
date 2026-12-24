#pragma once

#include <cstdint>

struct MLApi;
bool initialize_vehicle_cleanup(const MLApi& api);
void track_vehicle_cleanup_frame(const MLApi& api, uintptr_t site);
bool remove_stale_linked_vehicle(uintptr_t site, uint32_t slot);

// Inspect the game's removal group before removing a live work tool.
enum class ToolRemoval { blocked, separate, with_vehicle, rotator };
ToolRemoval tool_removal(uintptr_t site, uint32_t tool, uint32_t vehicle);
bool remove_sale_tool(uintptr_t site, uint32_t tool);
