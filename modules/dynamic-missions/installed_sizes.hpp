#pragma once
#include "mission_requirements.hpp"
#include "../paid-vehicles/catalog.hpp"
#include <windows.h>
#include <cmath>

namespace dynamic_missions {
inline std::filesystem::path workshop_directory() {
    wchar_t path[32768];
    const auto n=GetModuleFileNameW(nullptr,path,static_cast<DWORD>(std::size(path)));
    if(!n || n>=std::size(path))return {};
    return std::filesystem::path(path).parent_path().parent_path().parent_path() / "workshop/content/5275590";
}

// The same loaded models and two-decimal precision must be used by both
// the editor and Jobs. Local definitions take precedence over Workshop copies.
inline auto installed_sizes(const std::filesystem::path& mods, VehicleIds ids,
                            const std::filesystem::path& workshop=workshop_directory()) {
    auto result=read_vehicle_measurements(mods,ids);
    for(const auto& pair:result)ids.erase(pair.first);
    if(!ids.empty()&&!workshop.empty())result.merge(read_vehicle_measurements(workshop,ids));
    return result;
}
inline double match_size(double value){return std::round(value*100.)/100.;}
}
