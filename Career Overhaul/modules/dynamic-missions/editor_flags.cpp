#include "editor_flags.hpp"
#include <cmath>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <toml.hpp>

#include <algorithm>
#include <charconv>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <system_error>

namespace dynamic_missions {
namespace fs = std::filesystem;

bool is_local_site(const fs::path& site, const fs::path& sites_root) {
    if (!site.is_absolute() || !sites_root.is_absolute() ||
        _wcsicmp(site.extension().c_str(), L".toml") != 0)
        return false;

    const auto path = site.lexically_normal();
    const auto root = sites_root.lexically_normal();
    auto part = path.begin();
    for (const auto& component : root) {
        if (part == path.end() || _wcsicmp(part->c_str(), component.c_str()) != 0)
            return false;
        ++part;
    }
    // The native player site path is Dirt Town/<profile>/sites/<site>/<site>.toml.
    if (part == path.end()) return false;
    ++part;
    if (part == path.end() || _wcsicmp(part->c_str(), L"sites") != 0) return false;
    ++part;
    if (part == path.end()) return false;
    ++part;
    if (part == path.end()) return false;
    return ++part == path.end() && _wcsicmp(path.stem().c_str(), path.parent_path().filename().c_str()) == 0;
}

fs::path offer_flags_path(const fs::path& site) {
    auto path = site;
    return path.replace_extension(L".dynamic-missions.toml");
}

bool valid_mission_vehicle(const MissionVehicle& vehicle) {
    if (!framework::valid_station_item_id(vehicle.model)) return false;
    if (!vehicle.spawn) return vehicle.grant_access && framework::valid_station_item_id(vehicle.existing_name);
    return std::isfinite(vehicle.x) && std::isfinite(vehicle.z) && std::isfinite(vehicle.yaw) &&
           std::abs(vehicle.x) <= 10'000'000.f && std::abs(vehicle.z) <= 10'000'000.f &&
           std::abs(vehicle.yaw) <= 360.f;
}

MissionIds mission_prerequisites(const OfferFile& offers, int target) {
    if (const auto entry = offers.prerequisites.find(target); entry != offers.prerequisites.end())
        return entry->second;
    MissionIds sources;
    for (const auto& [source, follow_up] : offers.unlock_rewards) {
        if (follow_up == target) sources.insert(source);
    }
    return sources;
}

bool can_add_prerequisite(const OfferFile& offers, int target, int source) {
    if (source < 0 || target < 0 || source == target) return false;
    MissionIds visited;
    std::vector<int> pending{source};
    while (!pending.empty()) {
        const int current = pending.back();
        pending.pop_back();
        if (current == target) return false;
        if (!visited.insert(current).second) continue;
        const auto sources = mission_prerequisites(offers, current);
        pending.insert(pending.end(), sources.begin(), sources.end());
    }
    return true;
}

bool set_mission_prerequisite(OfferFile& offers, int target, int source, bool required) {
    auto sources = mission_prerequisites(offers, target);
    if (required ? (sources.count(source) || !can_add_prerequisite(offers, target, source)) : !sources.count(source))
        return false;
    if (required) sources.insert(source);
    else sources.erase(source);

    const bool legacy = offers.prerequisites.count(target) == 0 && std::any_of(offers.unlock_rewards.begin(),
        offers.unlock_rewards.end(), [target](const auto& reward) { return reward.second == target; });
    for (auto reward = offers.unlock_rewards.begin(); reward != offers.unlock_rewards.end();) {
        if (reward->second == target) reward = offers.unlock_rewards.erase(reward);
        else ++reward;
    }
    if (legacy) {
        offers.api_unlock_ids.erase(target);
        offers.scheduled_unlock_ids.erase(target);
    }
    if (sources.empty()) offers.prerequisites.erase(target);
    else offers.prerequisites.insert_or_assign(target, std::move(sources));
    return true;
}

bool can_set_unlock_reward(const OfferFile& offers, int source, int target) {
    return offers.api_unlock_ids.count(target) && !offers.prerequisites.count(target) &&
        can_add_prerequisite(offers, target, source);
}

bool prune_unlock_rewards(OfferFile& offers, const MissionIds& mission_ids) {
    bool changed = false;
    for (auto reward = offers.unlock_rewards.begin(); reward != offers.unlock_rewards.end();) {
        if (!mission_ids.count(reward->first) || !mission_ids.count(reward->second) ||
            !offers.api_unlock_ids.count(reward->second)) {
            reward = offers.unlock_rewards.erase(reward);
            changed = true;
        } else ++reward;
    }
    for (auto entry = offers.prerequisites.begin(); entry != offers.prerequisites.end();) {
        if (!mission_ids.count(entry->first)) {
            entry = offers.prerequisites.erase(entry);
            changed = true;
            continue;
        }
        auto& sources = entry->second;
        for (auto source = sources.begin(); source != sources.end();) {
            if (!mission_ids.count(*source)) {
                source = sources.erase(source);
                changed = true;
            } else ++source;
        }
        if (sources.empty()) entry = offers.prerequisites.erase(entry);
        else ++entry;
    }
    for (auto entry = offers.parcel_purchase_unlocks.begin(); entry != offers.parcel_purchase_unlocks.end();) {
        if (!mission_ids.count(entry->first)) {
            entry = offers.parcel_purchase_unlocks.erase(entry);
            changed = true;
        } else ++entry;
    }
    for (auto entry = offers.reputation.begin(); entry != offers.reputation.end();) {
        if (!mission_ids.count(entry->first)) {
            entry = offers.reputation.erase(entry);
            changed = true;
        } else ++entry;
    }
    for (auto entry = offers.cash_penalties.begin(); entry != offers.cash_penalties.end();) {
        if (!mission_ids.count(entry->first)) {
            entry = offers.cash_penalties.erase(entry);
            changed = true;
        } else ++entry;
    }
    return changed;
}

MissionIds add_default_contracts(OfferFile& offers, const MissionIds& ids) {
    MissionIds added;
    for (const int id : ids) {
        if (offers.regular_ids.count(id) || offers.dynamic_ids.count(id)) continue;
        offers.dynamic_ids.insert(id);
        // Empty is intentional. An absent checklist enables task-derived requirements.
        auto& fields = offers.requirements[id];
        if (!fields.vehicle_categories && !fields.required_vehicles) fields.vehicle_categories.emplace();
        added.insert(id);
    }
    return added;
}

OfferFile load_offer_file(const fs::path& path) {
    const auto status = fs::symlink_status(path);
    if (!fs::exists(status)) return {};
    if (!fs::is_regular_file(status)) throw std::runtime_error("Offer settings must be a regular file");

    std::ifstream stream(path, std::ios::binary);
    if (!stream) throw std::runtime_error("Cannot open offer settings");
    const auto document = toml::parse(stream, path.u8string());
    if (document["format"].value_exact<int64_t>().value_or(0) != 1)
        throw std::runtime_error("Unsupported Dynamic Missions settings format");
    const toml::array empty_ids;
    const auto* ids = document.contains("dynamic_mission_ids") ? document["dynamic_mission_ids"].as_array() : &empty_ids;
    if (!ids) throw std::runtime_error("Invalid dynamic_mission_ids");

    OfferFile offers;
    if (const auto value = document["reputation_enabled"]; value) {
        const auto enabled = value.value_exact<bool>();
        if (!enabled) throw std::runtime_error("Invalid reputation_enabled setting");
        offers.reputation_enabled = *enabled;
    }
    if (const auto value = document["reputation_penalties"]; value) {
        const auto* row = value.as_table();
        if (!row) throw std::runtime_error("Invalid reputation_penalties section");
        for (const auto& [field, points] : {std::pair{"abandon", &offers.reputation_penalties.abandon},
                                           {"violations", &offers.reputation_penalties.violations}}) {
            if (const auto* entry = row->get(field)) {
                const auto amount = entry->value_exact<int64_t>();
                if (!amount || *amount < 0 || *amount > max_mission_reputation)
                    throw std::runtime_error("Invalid map reputation penalty");
                *points = static_cast<int>(*amount);
            }
        }
    }
    if (const auto value = document["mission_reputation"]; value) {
        const auto* entries = value.as_table();
        if (!entries) throw std::runtime_error("Invalid mission_reputation section");
        for (const auto& [key, node] : *entries) {
            int mission = -1;
            const auto name = key.str();
            const auto end = name.data() + name.size();
            const auto parsed = std::from_chars(name.data(), end, mission);
            const auto* row = node.as_table();
            if (parsed.ec != std::errc{} || parsed.ptr != end || mission < 0 || !row)
                throw std::runtime_error("Invalid mission reputation entry");
            MissionReputation rules;
            for (const auto& [field, points] : {std::pair{"required", &rules.required}, {"reward", &rules.reward}}) {
                if (const auto* entry = row->get(field)) {
                    const auto amount = entry->value_exact<int64_t>();
                    if (!amount || *amount < 0 || *amount > max_mission_reputation)
                        throw std::runtime_error("Invalid mission reputation points");
                    *points = static_cast<int>(*amount);
                }
            }
            if (!offers.reputation.emplace(mission, rules).second)
                throw std::runtime_error("Duplicate mission reputation entry");
        }
    }
    if (const auto value = document["mission_cash_penalties"]; value) {
        const auto* entries = value.as_table();
        if (!entries) throw std::runtime_error("Invalid mission_cash_penalties section");
        for (const auto& [key, node] : *entries) {
            int mission = -1;
            const auto name = key.str();
            const auto end = name.data() + name.size();
            const auto parsed = std::from_chars(name.data(), end, mission);
            const auto* row = node.as_table();
            if (parsed.ec != std::errc{} || parsed.ptr != end || mission < 0 || !row)
                throw std::runtime_error("Invalid mission cash penalty entry");
            MissionCashPenalties rules;
            const auto amount = [row](const char* field) -> std::optional<int> {
                const auto* entry = row->get(field);
                if (!entry) return {};
                const auto value = entry->value_exact<int64_t>();
                if (!value || !valid_mission_cash_penalty(*value))
                    throw std::runtime_error("Invalid mission cash penalty amount");
                return static_cast<int>(*value);
            };
            rules.violation_base = amount("violations");
            rules.abandon = amount("abandon").value_or(0);
            for (const auto& field : mission_penalty_settings) {
                if (const auto* entry = row->get(field.rate.key)) {
                    const auto rate = entry->value<double>();
                    if (!rate || !valid_job_penalty_rate(*rate, field.rate))
                        throw std::runtime_error("Invalid mission job submission penalty rate");
                    rules.*field.value = *rate;
                }
            }
            if (!offers.cash_penalties.emplace(mission, rules).second)
                throw std::runtime_error("Duplicate mission cash penalty entry");
        }
    }
    if (const auto value = document["job_submission_penalty"]; value) {
        const auto* fields = value.as_table();
        if (!fields) throw std::runtime_error("Invalid job_submission_penalty section");
        if (!fields->contains("base")) {
            if (const auto* entry = fields->get("minimum")) {
                const auto amount = entry->value<double>();
                if (!amount || !valid_job_penalty_rate(*amount, job_penalty_settings.front()))
                    throw std::runtime_error("Invalid legacy job submission minimum");
                offers.job_penalties.base = *amount;
            }
        }
        for (const auto& field : job_penalty_settings) {
            if (const auto* entry = fields->get(field.key)) {
                const auto amount = entry->value<double>();
                if (!amount || !valid_job_penalty_rate(*amount, field))
                    throw std::runtime_error("Invalid job submission penalty rate");
                offers.job_penalties.*field.value = *amount;
            }
        }
    }
    if (const auto debug = document["debug_fast_offers"]; debug) {
        const auto enabled = debug.value_exact<bool>();
        if (!enabled) throw std::runtime_error("Invalid debug_fast_offers setting");
        offers.debug_fast_offers = *enabled;
    }
    for (const auto& entry : *ids) {
        const auto id = entry.value_exact<int64_t>();
        if (!id || *id < 0 || *id > std::numeric_limits<int>::max() ||
            !offers.dynamic_ids.insert(static_cast<int>(*id)).second)
            throw std::runtime_error("Invalid or duplicate dynamic mission ID");
    }
    MissionIds explicit_contracts;
    if (const auto value = document["missions"]; value) {
        const auto* entries = value.as_table();
        if (!entries) throw std::runtime_error("Invalid missions section");
        for (const auto& [key, node] : *entries) {
            const auto name = key.str();
            int id = -1;
            const auto end = name.data() + name.size();
            const auto parsed = std::from_chars(name.data(), end, id);
            const auto* row = node.as_table();
            if (!row || parsed.ec != std::errc{} || parsed.ptr != end || id < 0)
                throw std::runtime_error("Invalid mission entry");
            const auto field = (*row)["contract"];
            if (!field) continue;
            const auto flag = field.value_exact<bool>();
            const auto text = field.value_exact<std::string_view>().value_or("");
            if (!flag && text != "yes" && text != "no")
                throw std::runtime_error("Invalid contract setting");
            if (flag.value_or(text == "yes")) {
                explicit_contracts.insert(id);
            } else {
                offers.dynamic_ids.erase(id);
                offers.regular_ids.insert(id);
            }
        }
    }
    if (const auto value = document["api_unlock_mission_ids"]; value) {
        const auto* locked = value.as_array();
        if (!locked) throw std::runtime_error("Invalid api_unlock_mission_ids list");
        for (const auto& entry : *locked) {
            const auto id = entry.value_exact<int64_t>();
            if (!id || *id < 0 || *id > std::numeric_limits<int>::max() ||
                !offers.api_unlock_ids.insert(static_cast<int>(*id)).second)
                throw std::runtime_error("Invalid or duplicate locked mission ID");
        }
    }
    if (const auto value = document["scheduled_unlock_mission_ids"]; value) {
        const auto* scheduled = value.as_array();
        if (!scheduled) throw std::runtime_error("Invalid scheduled_unlock_mission_ids list");
        for (const auto& entry : *scheduled) {
            const auto id = entry.value_exact<int64_t>();
            if (!id || *id < 0 || *id > std::numeric_limits<int>::max() ||
                !offers.api_unlock_ids.count(static_cast<int>(*id)) ||
                !offers.scheduled_unlock_ids.insert(static_cast<int>(*id)).second)
                throw std::runtime_error("Invalid or duplicate scheduled unlock mission ID");
        }
    }
    if (const auto rewards = document["unlock_rewards"]; rewards) {
        const auto* entries = rewards.as_table();
        if (!entries) throw std::runtime_error("Invalid unlock_rewards section");
        for (const auto& [key, node] : *entries) {
            const auto name = key.str();
            int source = -1;
            const auto parsed = std::from_chars(name.data(), name.data() + name.size(), source);
            const auto target = node.value_exact<int64_t>();
            if (parsed.ec != std::errc{} || parsed.ptr != name.data() + name.size() ||
                !target || *target < 0 || *target > std::numeric_limits<int>::max() ||
                !can_set_unlock_reward(offers, source, static_cast<int>(*target)) ||
                !offers.unlock_rewards.emplace(source, static_cast<int>(*target)).second)
                throw std::runtime_error("Invalid or circular mission unlock reward");
        }
    }
    if (const auto value = document["mission_prerequisites"]; value) {
        const auto* entries = value.as_table();
        if (!entries) throw std::runtime_error("Invalid mission_prerequisites section");
        for (const auto& [key, node] : *entries) {
            const auto name = key.str();
            int target = -1;
            const auto parsed = std::from_chars(name.data(), name.data() + name.size(), target);
            const auto* list = node.as_array();
            if (parsed.ec != std::errc{} || parsed.ptr != name.data() + name.size() || target < 0 ||
                !list || list->empty() || !mission_prerequisites(offers, target).empty())
                throw std::runtime_error("Invalid or duplicate sequential mission ID");
            auto& sources = offers.prerequisites[target];
            for (const auto& entry : *list) {
                const auto source = entry.value_exact<int64_t>();
                if (!source || *source < 0 || *source > std::numeric_limits<int>::max() ||
                    !can_add_prerequisite(offers, target, static_cast<int>(*source)) ||
                    !sources.insert(static_cast<int>(*source)).second)
                    throw std::runtime_error("Invalid, duplicate, or circular mission prerequisite");
            }
        }
    }
    if (const auto value = document["parcel_purchase_unlocks"]; value) {
        const auto* entries = value.as_table();
        if (!entries) throw std::runtime_error("Invalid parcel_purchase_unlocks section");
        for (const auto& [key, node] : *entries) {
            const auto name = key.str();
            int mission = -1;
            const auto parsed = std::from_chars(name.data(), name.data() + name.size(), mission);
            const auto parcel = node.value_exact<int64_t>();
            if (parsed.ec != std::errc{} || parsed.ptr != name.data() + name.size() ||
                mission < 0 || !parcel || *parcel <= 0 || *parcel > std::numeric_limits<int>::max() ||
                !offers.parcel_purchase_unlocks.emplace(mission, static_cast<int>(*parcel)).second)
                throw std::runtime_error("Invalid or duplicate mission parcel purchase requirement");
        }
    }
    if (const auto overrides = document["requirements"]; overrides) {
        const auto* entries = overrides.as_table();
        if (!entries) throw std::runtime_error("Invalid requirements section");
        for (const auto& [key, node] : *entries) {
            int id = -1;
            const auto name = key.str();
            const auto parsed = std::from_chars(name.data(), name.data() + name.size(), id);
            const auto* row = node.as_table();
            if (parsed.ec != std::errc{} || parsed.ptr != name.data() + name.size() || id < 0 ||
                !row || offers.requirements.count(id))
                throw std::runtime_error("Invalid requirement mission ID or table");

            auto read_text = [&](std::string_view field) -> std::optional<std::string> {
                const auto value = (*row)[field];
                if (!value) return std::nullopt;
                auto text = value.value_exact<std::string>();
                if (!text || text->size() > requirement_text_limit || text->find('\0') != std::string::npos)
                    throw std::runtime_error("Invalid requirement text");
                return text;
            };
            RequirementOverrides fields;
            fields.site_resources = read_text("site_resources");
            fields.legacy_equipment_note = read_text("player_equipment");
            if (const auto value = (*row)["required_vehicles"]; value) {
                const auto* vehicles = value.as_array();
                if (!vehicles) throw std::runtime_error("Invalid required_vehicles list");
                fields.required_vehicles.emplace();
                for (const auto& entry : *vehicles) {
                    const auto vehicle_id = entry.value_exact<std::string>();
                    if (!vehicle_id || !framework::valid_station_item_id(*vehicle_id) ||
                        !fields.required_vehicles->insert(*vehicle_id).second)
                        throw std::runtime_error("Invalid or duplicate required vehicle ID");
                }
            }
            if (const auto value = (*row)["vehicle_categories"]; value) {
                const auto* categories = value.as_array();
                if (!categories) throw std::runtime_error("Invalid vehicle_categories list");
                fields.vehicle_categories.emplace();
                for (const auto& entry : *categories) {
                    const auto* category = entry.as_table();
                    if (!category) throw std::runtime_error("Invalid vehicle category entry");
                    const auto category_key = (*category)["category"].value_exact<std::string_view>().value_or("");
                    const auto spec = std::find_if(vehicle_categories.begin(), vehicle_categories.end(),
                        [category_key](const VehicleCategorySpec& candidate) { return candidate.key == category_key; });
                    const auto read_bound = [&](std::string_view field) -> std::optional<double> {
                        const auto bound = (*category)[field];
                        if (!bound) return std::nullopt;
                        if (const auto integer = bound.value_exact<int64_t>()) return static_cast<double>(*integer);
                        if (const auto number = bound.value_exact<double>()) return number;
                        throw std::runtime_error("Vehicle size bounds must be numeric");
                    };
                    const VehicleSizeRange range{read_bound("min"), read_bound("max")};
                    const auto automatic = (*category)["automatic_size"];
                    const auto use_estimate = automatic.value_exact<bool>();
                    const bool estimated = use_estimate.value_or(false);
                    if (spec == vehicle_categories.end() || !range.valid() ||
                        (automatic && !use_estimate) ||
                        (estimated && (range.minimum || range.maximum)) ||
                        (!spec->size_label && (range.minimum || range.maximum)) ||
                        !fields.vehicle_categories->emplace(
                            spec->category, estimated ? std::nullopt : std::optional{range}).second)
                        throw std::runtime_error("Invalid or duplicate vehicle category requirement");
                }
            }
            offers.requirements.emplace(id, std::move(fields));
        }
    }
    if (const auto delivery = document["mission_vehicles"]; delivery) {
        const auto* entries = delivery.as_table();
        if (!entries) throw std::runtime_error("Invalid mission_vehicles section");
        for (const auto& [key, node] : *entries) {
            const auto name = key.str();
            int id = -1;
            const auto parsed = std::from_chars(name.data(), name.data() + name.size(), id);
            const auto* row = node.as_table();
            if (parsed.ec != std::errc{} || parsed.ptr != name.data() + name.size() || id < 0 || !row)
                throw std::runtime_error("Invalid mission vehicle ID or table");
            const auto spawn = (*row)["spawn"].value_exact<bool>();
            const auto access = (*row)["grant_access"].value_exact<bool>();
            if (!spawn || !access) throw std::runtime_error("Missing mission vehicle action");
            MissionVehicle vehicle;
            vehicle.model = (*row)["model"].value_exact<std::string>().value_or("");
            vehicle.spawn = *spawn;
            vehicle.grant_access = *access;
            if (*spawn) {
                const auto number = [&](std::string_view field) {
                    if (const auto value = (*row)[field].value<double>()) return static_cast<float>(*value);
                    throw std::runtime_error("Missing mission vehicle coordinate");
                };
                vehicle.x = number("x");
                vehicle.z = number("z");
                vehicle.yaw = (*row)["yaw"] ? number("yaw") : 0.f;
            } else {
                vehicle.existing_name = (*row)["name"].value_exact<std::string>().value_or("");
            }
            if (!valid_mission_vehicle(vehicle) || !offers.vehicles.emplace(id, std::move(vehicle)).second)
                throw std::runtime_error("Invalid or duplicate mission vehicle");
        }
    }
    // A positive per-mission flag is authored even without a legacy list entry.
    // Wait for requirement tables before supplying an empty equipment list.
    add_default_contracts(offers, explicit_contracts);
    return offers;
}

void save_offer_file(const fs::path& path, const OfferFile& offers) {
    toml::array ids;
    for (const auto id : offers.dynamic_ids) ids.push_back(id);
    toml::table document{{"format", 1}, {"dynamic_mission_ids", std::move(ids)}};
    toml::table missions;
    for (const int id : offers.regular_ids)
        if (!offers.dynamic_ids.count(id)) missions.insert(std::to_string(id), toml::table{{"contract", false}});
    if (!missions.empty()) document.insert("missions", std::move(missions));
    if (offers.reputation_enabled) document.insert("reputation_enabled", true);
    toml::table reputation_penalties;
    for (const auto& [field, points] : {std::pair{"abandon", offers.reputation_penalties.abandon},
                                       {"violations", offers.reputation_penalties.violations}}) {
        if (points < 0 || points > max_mission_reputation) throw std::runtime_error("Invalid map reputation penalty");
        if (points > 0) reputation_penalties.insert(field, points);
    }
    if (!reputation_penalties.empty()) document.insert("reputation_penalties", std::move(reputation_penalties));
    toml::table reputation;
    for (const auto& [mission, rules] : offers.reputation) {
        if (mission < 0 || rules.required < 0 || rules.required > max_mission_reputation ||
            rules.reward < 0 || rules.reward > max_mission_reputation)
            throw std::runtime_error("Invalid mission reputation points");
        toml::table row;
        if (rules.required != MissionReputation{}.required) row.insert("required", rules.required);
        if (rules.reward != MissionReputation{}.reward) row.insert("reward", rules.reward);
        if (!row.empty()) reputation.insert(std::to_string(mission), std::move(row));
    }
    if (!reputation.empty()) document.insert("mission_reputation", std::move(reputation));
    toml::table cash_penalties;
    for (const auto& [mission, rules] : offers.cash_penalties) {
        if (mission < 0 || !valid_mission_cash_penalty(rules.abandon) ||
            (rules.violation_base && !valid_mission_cash_penalty(*rules.violation_base)))
            throw std::runtime_error("Invalid mission cash penalty amount");
        toml::table row;
        if (rules.violation_base) row.insert("violations", *rules.violation_base);
        if (rules.abandon > 0) row.insert("abandon", rules.abandon);
        for (const auto& field : mission_penalty_settings) {
            if (const auto rate = rules.*field.value) {
                if (!valid_job_penalty_rate(*rate, field.rate))
                    throw std::runtime_error("Invalid mission job submission penalty rate");
                row.insert(field.rate.key, *rate);
            }
        }
        if (!row.empty()) cash_penalties.insert(std::to_string(mission), std::move(row));
    }
    if (!cash_penalties.empty()) document.insert("mission_cash_penalties", std::move(cash_penalties));
    toml::table job_penalties;
    for (const auto& field : job_penalty_settings) {
        const double rate = offers.job_penalties.*field.value;
        if (!valid_job_penalty_rate(rate, field)) throw std::runtime_error("Invalid job submission penalty rate");
        if (rate != JobPenaltyRates{}.*field.value) job_penalties.insert(field.key, rate);
    }
    if (!job_penalties.empty()) document.insert("job_submission_penalty", std::move(job_penalties));
    if (offers.debug_fast_offers) document.insert("debug_fast_offers", true);
    if (!offers.api_unlock_ids.empty()) {
        toml::array locked;
        for (const auto id : offers.api_unlock_ids) locked.push_back(id);
        document.insert("api_unlock_mission_ids", std::move(locked));
    }
    if (!offers.scheduled_unlock_ids.empty()) {
        toml::array scheduled;
        for (const auto id : offers.scheduled_unlock_ids) {
            if (!offers.api_unlock_ids.count(id)) throw std::runtime_error("Scheduled unlock requires a locked mission");
            scheduled.push_back(id);
        }
        document.insert("scheduled_unlock_mission_ids", std::move(scheduled));
    }
    toml::table rewards;
    for (const auto& [source, target] : offers.unlock_rewards) {
        if (!can_set_unlock_reward(offers, source, target))
            throw std::runtime_error("Invalid or circular mission unlock reward");
        rewards.insert(std::to_string(source), target);
    }
    if (!rewards.empty()) document.insert("unlock_rewards", std::move(rewards));
    toml::table prerequisites;
    for (const auto& [target, sources] : offers.prerequisites) {
        toml::array list;
        for (const int source : sources) {
            if (!can_add_prerequisite(offers, target, source)) throw std::runtime_error("Invalid or circular mission prerequisite");
            list.push_back(source);
        }
        if (!list.empty()) prerequisites.insert(std::to_string(target), std::move(list));
    }
    if (!prerequisites.empty()) document.insert("mission_prerequisites", std::move(prerequisites));
    toml::table parcel_purchase_unlocks;
    for (const auto& [mission, parcel] : offers.parcel_purchase_unlocks) {
        if (mission < 0 || parcel <= 0) throw std::runtime_error("Invalid mission parcel purchase requirement");
        parcel_purchase_unlocks.insert(std::to_string(mission), parcel);
    }
    if (!parcel_purchase_unlocks.empty()) document.insert("parcel_purchase_unlocks", std::move(parcel_purchase_unlocks));
    toml::table requirements;
    for (const auto& [id, fields] : offers.requirements) {
        toml::table row;
        if (fields.required_vehicles) {
            toml::array vehicles;
            for (const auto& vehicle_id : *fields.required_vehicles) vehicles.push_back(vehicle_id);
            row.insert("required_vehicles", std::move(vehicles));
        }
        if (fields.vehicle_categories) {
            toml::array categories;
            for (const auto& spec : vehicle_categories) {
                const auto match = fields.vehicle_categories->find(spec.category);
                if (match == fields.vehicle_categories->end()) continue;
                const auto& range = match->second;
                toml::table category{{"category", spec.key}};
                category.is_inline(true);
                if (!range) {
                    category.insert("automatic_size", true);
                } else {
                    if (range->minimum) category.insert("min", *range->minimum);
                    if (range->maximum) category.insert("max", *range->maximum);
                }
                categories.push_back(std::move(category));
            }
            row.insert("vehicle_categories", std::move(categories));
        }
        if (fields.site_resources) row.insert("site_resources", *fields.site_resources);
        if (fields.legacy_equipment_note) row.insert("player_equipment", *fields.legacy_equipment_note);
        if (!row.empty()) requirements.insert(std::to_string(id), std::move(row));
    }
    if (!requirements.empty()) document.insert("requirements", std::move(requirements));

    toml::table vehicles;
    for (const auto& [id, vehicle] : offers.vehicles) {
        if (!valid_mission_vehicle(vehicle)) throw std::runtime_error("Invalid mission vehicle");
        toml::table row{{"model", vehicle.model}, {"spawn", vehicle.spawn}, {"grant_access", vehicle.grant_access}};
        if (vehicle.spawn) {
            row.insert("x", vehicle.x);
            row.insert("z", vehicle.z);
            row.insert("yaw", vehicle.yaw);
        } else row.insert("name", vehicle.existing_name);
        vehicles.insert(std::to_string(id), std::move(row));
    }
    if (!vehicles.empty()) document.insert("mission_vehicles", std::move(vehicles));

    auto temp = path;
    temp += L"." + std::to_wstring(GetCurrentProcessId()) + L".tmp";
    try {
        {
            std::ofstream stream;
            stream.exceptions(std::ios::badbit | std::ios::failbit);
            stream.open(temp, std::ios::binary | std::ios::trunc);
            stream << document << '\n';
            stream.close();
        }
        if (!MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "Cannot replace offer settings");
    } catch (...) {
        std::error_code ignored;
        fs::remove(temp, ignored);
        throw;
    }
}

}
