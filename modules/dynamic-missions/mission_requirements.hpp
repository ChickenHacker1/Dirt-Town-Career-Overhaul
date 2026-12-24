#pragma once

#include "../paid-vehicles/framework/station_catalog.hpp"

#include <array>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace dynamic_missions {

// Native task enum on Dirt Town 5c25db8fe242.
enum class TaskKind {
    reach, level, fill, jump, find, rock, clear, stones, strip, island, sold, crush,
    blast, track, laps, drop, todo, pile, blown, gap, drain, rescue, cover, scrub
};

struct TaskParameters {
    TaskKind kind;
    float size_x = 0.0f;
    float size_z = 0.0f;
    float share = 0.0f;
    float tonnes = 0.0f;
    float depth = 0.0f;
};

inline constexpr size_t requirement_text_limit = 4095;

using VehicleIds = std::set<std::string, std::less<>>;
using VehicleCatalog = std::map<std::string, std::string, std::less<>>;

enum class VehicleCategory { none, hauler, dozer, loader, excavator, roller, carrier, other };

struct VehicleCategorySpec {
    VehicleCategory category;
    std::string_view key;
    const char* label;
    const char* size_label;
};

inline constexpr std::array<VehicleCategorySpec, 7> vehicle_categories{{
    {VehicleCategory::hauler, "hauler", "Hauler", "Bed volume (m\xC2\xB3)"},
    {VehicleCategory::dozer, "dozer", "Dozer", "Blade width (m)"},
    {VehicleCategory::loader, "loader", "Loader", "Bucket volume (m\xC2\xB3)"},
    {VehicleCategory::excavator, "excavator", "Excavator", "Bucket volume (m\xC2\xB3)"},
    {VehicleCategory::roller, "roller", "Roller", nullptr},
    {VehicleCategory::carrier, "carrier", "Carrier", nullptr},
    {VehicleCategory::other, "vehicle", "Other vehicle", nullptr},
}};

struct VehicleSizeRange {
    std::optional<double> minimum;
    std::optional<double> maximum;
    bool valid() const;
    bool operator==(const VehicleSizeRange& other) const {
        return minimum == other.minimum && maximum == other.maximum;
    }
};

// An absent override follows the task estimate. A present range can have
// either or both limits intentionally left blank.
using VehicleRequirements = std::map<VehicleCategory, std::optional<VehicleSizeRange>>;
using VehicleSizes = std::map<VehicleCategory, std::vector<double>>;

struct RequirementOverrides {
    std::optional<VehicleIds> required_vehicles;
    std::optional<std::string> site_resources;
    std::optional<std::string> legacy_equipment_note;
    std::optional<VehicleRequirements> vehicle_categories;
};

struct RequirementSuggestions {
    VehicleRequirements vehicle_categories;
    std::map<VehicleCategory, VehicleSizeRange> size_estimates;
    std::string site_resources;
    bool needs_review = false;
    bool incomplete_objective = false;
};

RequirementSuggestions suggest_requirements(const std::vector<TaskParameters>& tasks);
VehicleCatalog catalog_vehicles(framework::StationCatalog station);
VehicleCategory vehicle_category(std::string_view key);
VehicleCategory vehicle_catalog_category(std::string_view id, std::string_view label);
bool parse_size_bound(std::string_view input, std::optional<double>& value);
std::optional<VehicleSizeRange> constrain_vehicle_range(const VehicleSizeRange& proposed,
                                                       const std::vector<double>& measured);

}
