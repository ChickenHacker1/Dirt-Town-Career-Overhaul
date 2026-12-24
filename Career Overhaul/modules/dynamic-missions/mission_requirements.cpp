#include "mission_requirements.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <limits>
#include <string_view>

namespace dynamic_missions {
namespace {

struct TaskSuggestion {
    VehicleCategory vehicle;
    std::string_view site;
    bool review = false;
};

using Vehicle = VehicleCategory;
constexpr std::array<TaskSuggestion, 24> task_suggestions{{
    {Vehicle::none, "Access to the machine named in the reach task", true},
    {Vehicle::dozer, "", true},
    {Vehicle::loader, "Source of the specified material", true},
    {Vehicle::none, "Access to the machine named in the jump task", true},
    {Vehicle::none, "The machine named in the find task"},
    {Vehicle::none, "Suitable rock and a route to the target area", true},
    {Vehicle::none, "A place for removed material", true},
    {Vehicle::none, "A place for cleared stones", true},
    {Vehicle::dozer, "A place for spoil", true},
    {Vehicle::none, "Suitable terrain and water access", true},
    {Vehicle::none, "Source of the specified material and a selling point", true},
    {Vehicle::loader, "Access to a crusher", true},
    {Vehicle::none, "Access to the game's blasting tools"},
    {Vehicle::none, "Track flags"},
    {Vehicle::none, "A suitable race course and access to a vehicle", true},
    {Vehicle::none, "Access to a suitable machine and drop location", true},
    {Vehicle::none, "", true},
    {Vehicle::loader, "Source of the specified material", true},
    {Vehicle::none, "Access to the equipment or tools needed to remove the material", true},
    {Vehicle::none, "Access to the machine named in the gap task", true},
    {Vehicle::none, "A viable outlet or drainage route", true},
    {Vehicle::none, "The machine named in the rescue task and a route out", true},
    {Vehicle::loader, "Source of the specified material", true},
    {Vehicle::none, "", true},
}};

std::string join(const std::vector<std::string_view>& lines) {
    std::string result;
    for (const auto line : lines) {
        if (!result.empty()) result += '\n';
        result += line;
    }
    return result;
}

void append_unique(std::vector<std::string_view>& lines, std::string_view line) {
    if (!line.empty() && std::find(lines.begin(), lines.end(), line) == lines.end()) lines.push_back(line);
}

bool positive(double value) {
    return std::isfinite(value) && value > 0.0;
}

double target_volume(const TaskParameters& task) {
    switch (task.kind) {
    case TaskKind::fill:
    case TaskKind::sold:
    case TaskKind::crush:
        // Planning density for loose material, in tonnes per cubic meter.
        return positive(task.tonnes) ? task.tonnes / 1.6 : 0.0;
    case TaskKind::cover:
        if (positive(task.size_x) && positive(task.size_z) && positive(task.depth) &&
            positive(task.share) && task.share <= 1.0f)
            return static_cast<double>(task.size_x) * task.size_z * task.depth * task.share;
        return 0.0;
    default:
        return 0.0;
    }
}

VehicleSizeRange volume_range(double volume, double most_loads, double fewest_loads, double smallest_capacity) {
    const double minimum = std::max(smallest_capacity, std::floor(volume / most_loads * 10.0) / 10.0);
    const double maximum = std::max(minimum, std::ceil(volume / fewest_loads * 10.0) / 10.0);
    return {minimum, maximum};
}

}

RequirementSuggestions suggest_requirements(const std::vector<TaskParameters>& tasks) {
    RequirementSuggestions result;
    std::vector<std::string_view> resources;
    double narrowest_width = std::numeric_limits<double>::infinity();
    double largest_volume = 0.0;
    for (const auto& task : tasks) {
        const auto index = static_cast<size_t>(task.kind);
        if (index >= task_suggestions.size()) {
            result.needs_review = true;
            continue;
        }
        const auto& suggestion = task_suggestions[index];
        if (suggestion.vehicle != Vehicle::none) result.vehicle_categories.try_emplace(suggestion.vehicle);
        append_unique(resources, suggestion.site);
        result.needs_review |= suggestion.review;
        result.incomplete_objective |= task.kind == TaskKind::todo;
        if ((task.kind == TaskKind::level || task.kind == TaskKind::strip || task.kind == TaskKind::cover) &&
            positive(task.size_x) && positive(task.size_z)) {
            narrowest_width = std::min(narrowest_width, static_cast<double>(std::min(task.size_x, task.size_z)));
        }
        largest_volume = std::max(largest_volume, target_volume(task));
    }
    if (std::isfinite(narrowest_width) && narrowest_width >= 0.5) {
        // Start from about five passes, cap the minimum at 4 m, and leave room
        // to maneuver beside the blade in the narrowest part of the work.
        const double minimum = std::clamp(std::floor(narrowest_width / 5.0 * 4.0) / 4.0, 0.25, 4.0);
        const double maximum = std::max(minimum, std::floor(narrowest_width * 0.6 * 4.0) / 4.0);
        result.size_estimates.emplace(Vehicle::dozer, VehicleSizeRange{minimum, maximum});
    }
    if (largest_volume > 0.0) {
        // Size against the largest target so overlapping tasks don't count the
        // same material twice. Loads and scoops are planning allowances.
        result.size_estimates.emplace(Vehicle::hauler, volume_range(largest_volume, 8.0, 2.0, 0.5));
        result.size_estimates.emplace(Vehicle::loader, volume_range(largest_volume, 30.0, 6.0, 0.1));
        result.size_estimates.emplace(Vehicle::excavator, volume_range(largest_volume, 40.0, 8.0, 0.1));
    }
    result.site_resources = join(resources);
    return result;
}

bool VehicleSizeRange::valid() const {
    const auto valid_bound = [](const std::optional<double>& bound) {
        return !bound || positive(*bound);
    };
    return valid_bound(minimum) && valid_bound(maximum) && (!minimum || !maximum || *minimum <= *maximum);
}

bool parse_size_bound(std::string_view input, std::optional<double>& value) {
    if (input.empty()) {
        value.reset();
        return true;
    }
    double number = 0;
    const auto end = input.data() + input.size();
    const auto parsed = std::from_chars(input.data(), end, number);
    if (parsed.ec != std::errc{} || parsed.ptr != end || !positive(number))
        return false;
    value = number;
    return true;
}

std::optional<VehicleSizeRange> constrain_vehicle_range(const VehicleSizeRange& proposed,
                                                       const std::vector<double>& measured) {
    VehicleSizeRange matched;
    for (const auto size : measured) {
        if (!positive(size) || (proposed.minimum && size < *proposed.minimum) ||
            (proposed.maximum && size > *proposed.maximum)) continue;
        if (!matched.minimum || size < *matched.minimum) matched.minimum = size;
        if (!matched.maximum || size > *matched.maximum) matched.maximum = size;
    }
    if (!matched.minimum) return std::nullopt;
    return matched;
}

VehicleCatalog catalog_vehicles(framework::StationCatalog station) {
    VehicleCatalog vehicles;
    if (!station.rows || station.count > 4096) return vehicles;
    for (size_t i = 0; i < station.count; ++i) {
        const auto& row = station.rows[i];
        if (row.kind != framework::station_vehicle_kind || !row.name ||
            !framework::valid_station_item_id(row.name)) continue;
        vehicles.try_emplace(row.name, row.label && *row.label ? row.label : row.name);
    }
    return vehicles;
}

VehicleCategory vehicle_category(std::string_view key) {
    const auto spec = std::find_if(vehicle_categories.begin(), vehicle_categories.end(),
                                    [&](const auto& candidate) { return candidate.key == key; });
    return spec == vehicle_categories.end() ? VehicleCategory::other : spec->category;
}

VehicleCategory vehicle_catalog_category(std::string_view id, std::string_view label) {
    // Fall back to common names when a loaded definition has no measured type.
    std::string name(id);
    name += ' ';
    name += label;
    for (auto& ch : name) {
        if (ch == '_' || ch == '-') ch = ' ';
        else if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
    }
    const auto contains = [&](std::string_view term) { return name.find(term) != name.npos; };
    if (contains("excavator")) return VehicleCategory::excavator;
    if (contains("dozer")) return VehicleCategory::dozer;
    if (contains("hauler") || contains("dump truck")) return VehicleCategory::hauler;
    if (contains("loader") || contains("skid steer")) return VehicleCategory::loader;
    if (contains("roller") || contains("compactor")) return VehicleCategory::roller;
    if (id == "truck" || id == "hooklift" || id == "bandvagn" || contains("carrier")) return VehicleCategory::carrier;
    return VehicleCategory::other;
}

}
