#include <windows.h>
#include "modloader.h"
#include "ownership.hpp"
#include "../save-manager/package/save_manager/save_manager_api.h"
#include <memory>
#include "new_save.hpp"
#include "linked_runs.hpp"
#include "framework/release_features.hpp"
#include "station.hpp"
#include "vehicle_entry.hpp"
#include "vehicle_cleanup.hpp"
#include "package/paid_vehicles/paid_vehicles_api.h"
#include "framework/cash_control_api.h"
#include "framework/session_log.hpp"
#include "native_build.hpp"
#include "native_machines.hpp"
#include "native_site.hpp"
#include <array>
#include <atomic>
#include <charconv>
#include <cmath>
#include <cstring>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

static bool set_units(uintptr_t, std::string_view, unsigned);

namespace {
using framework::LogLevel;
using native_build::online_offset;
constexpr char mod_id[] = "paid_vehicles";
constexpr uintptr_t native_owned_offset = 0x11470;
constexpr uintptr_t money_offset = 0x114D0;
constexpr uint32_t find_rva = 0xD01150;
constexpr uint32_t insert_rva = 0xD06990;
constexpr uint32_t destroy_string_rva = 0x1CB3910;
constexpr uint32_t delete_rva = 0x1CFA990;
constexpr uint32_t fitted_slot_rva = 0xD50D70;
constexpr uint8_t fitted_slot_prologue[]{0x48,0x83,0xec,0x38,0x49,0x89,0xc9,0x85,0xd2,0x0f,0x88,0x10,0x01,0x00,0x00,0x89,0xd2};
int32_t (*fitted_slot)(uintptr_t, int32_t);
constexpr uint32_t excavator_body_rva = 0xD0E8E0;
constexpr uint8_t excavator_body_prologue[]{0x57,0x56,0x53,0x48,0x8b,0x81,0xb0,0x1d,0x01,0x00,0x4c,0x8b,0x48,0x08};
uintptr_t (*excavator_body)(uintptr_t, uintptr_t);
constexpr uint32_t rotator_rva = 0x2F0D70;
constexpr uint8_t rotator_prologue[]{0x31,0xc0,0x80,0xb9,0xa9,0x15,0x00,0x00,0x00,0x74,0x07,0x48,0x8b,0x81,0xb0,0x15,0x00,0x00,0xc3};
uintptr_t (*rotator)(uintptr_t);
constexpr uint32_t rotator_refusal_rva = 0xD2EFA0;
constexpr uint8_t rotator_refusal_prologue[]{0x48,0x83,0xec,0x38,0xc5,0xfa,0x10,0x82,0xdc,0x06,0x00,0x00};
const char* (*rotator_refusal)(uintptr_t, uintptr_t);
constexpr uint32_t set_rotator_rva = 0x2F1820;
constexpr uint8_t set_rotator_prologue[]{0x41,0x56,0x55,0x57,0x56,0x53,0x48,0x81,0xec,0x80,0x01,0x00,0x00};
void (*set_rotator)(uintptr_t, uintptr_t, bool);
constexpr uint32_t station_return_refusal_rva = 0x109D710;
constexpr uint8_t station_return_refusal_prologue[]{0x53,0x48,0x83,0xec,0x30,0x89,0xd3,0x45,0x89,0xc1,0x4c,0x3b,0x89,0x68,0x57,0x01,0x00};
constexpr uint32_t saved_spawn_rva = 0x109CAF0;
constexpr uint8_t saved_spawn_prologue[]{0x48,0x8b,0x81,0x40,0x62,0x01,0x00,0x48,0x81,0xc1,0x38,0x62,0x01,0x00};
constexpr uintptr_t owner_type_offset = 0x15EB0;
constexpr uint32_t owner_root_rva = 0xD49AD0;
constexpr uint8_t owner_root_prologue[]{0x57,0x56,0x53,0x48,0x83,0xec,0x40,0x48,0x89,0xcb,0x48,0x89,0xd6};
constexpr uint32_t vehicle_player_rva = 0xD49D50;
constexpr uint8_t vehicle_player_prologue[]{0x55,0x57,0x56,0x53,0x48,0x83,0xec,0x48,0x48,0x89,0xce,0x48,0x89,0xd7};
constexpr uintptr_t tree_header_offset = 0x08;
constexpr uintptr_t tree_first_offset = 0x18;
constexpr uintptr_t tree_last_offset = 0x20;
constexpr uintptr_t tree_size_offset = 0x28;
constexpr uintptr_t node_string_offset = 0x20;
constexpr size_t class_node_size = 0x40;
constexpr std::string_view prefix = "paid_vehicles:1:";
constexpr std::string_view map_prefix = "paid_vehicles:2:";
constexpr std::string_view profile_prefix = "paid_vehicles:profile1:";
constexpr std::string_view group_prefix = "paid_vehicles:group1:";
constexpr std::string_view deployment_prefix = "paid_vehicles:deploy1:";
constexpr std::string_view sale_prefix = "paid_vehicles:sold1:";
constexpr std::string_view placement_prefix = "paid_vehicles:placed1:";
constexpr std::string_view snapshot_prefix = "paid_vehicles:deployed1:";
// This fleet lives in the terrain record. A separate key keeps it independent of
// the map path and distinct from the profile/map keys used by older saves.
constexpr char save_ownership_scope[] = "73617665";
constexpr size_t max_id = PV_ITEM_ID_MAX;

struct NativeString {
    const char* data;
    size_t size;
    char storage[16];
};
static_assert(sizeof(NativeString) == 0x20);

// The station delivers one of these to the local requester. A general
// removal broadcast (including F10 cleanup) bypasses both receipt calls.
struct StationReceipt {
    uint8_t kind;
    NativeString model;
    int32_t slot;
    NativeString error;
};
static_assert(offsetof(StationReceipt, model) == 0x08 && offsetof(StationReceipt, slot) == 0x28 &&
              offsetof(StationReceipt, error) == 0x30 && sizeof(StationReceipt) == 0x50);
void* original_receipt[2]{};
bool receipt_ready[2]{};
bool sale_polling{};

using FindOwned = uintptr_t (*)(uintptr_t, const char*, size_t);
using InsertString = void (*)(uintptr_t, const NativeString*);
using DestroyString = void (*)(uintptr_t);
using DeleteAllocation = void (*)(uintptr_t, size_t);
using TreeNeighbor = uintptr_t (*)(uintptr_t);
using UnlinkNode = uintptr_t (*)(uintptr_t, uintptr_t);

FindOwned find_native;
InsertString insert_native;
DestroyString destroy_native_string;
DeleteAllocation delete_native;
TreeNeighbor next_node, previous_node;
UnlinkNode unlink_node;
const char* (*station_return_refusal)(uintptr_t, uint32_t, uint32_t);
bool (*remove_sold_vehicle)(uintptr_t, uint32_t);
uintptr_t (*read_deployed_model)(uintptr_t, size_t);
bool (*is_saved_spawn)(uintptr_t, size_t);
size_t (*owner_root)(uintptr_t, size_t);
int32_t (*vehicle_player)(uintptr_t, size_t);
std::atomic<bool> save_ready{false}, ready{false};

struct Deployment {
    uint64_t revision = 0;
    std::string map;
    std::string record;
    bool sold = false;
};

struct ObservedVehicle {
    uintptr_t machine;
    std::string model;
    bool stale;
};

enum class ReturnState { requested, submitted, confirmed, rejected };

struct PendingSale {
    std::string model;
    uint32_t slot, player;
    uintptr_t machine;
    unsigned owned, deployed;
    int price;
    int64_t cents;
    uint64_t deadline;
    ReturnState state = ReturnState::requested;
};

using ProfileFleet = std::map<std::string, unsigned, std::less<>>;
const SMApi* save_api = nullptr;
const SMApiWithLaunch* launch_api = nullptr;
decltype(SMApiWithWallet::wallet_scope) wallet_scope = nullptr;
decltype(SMApiWithSite::fail_site) report_fleet_failure = nullptr;
decltype(MLApi::Toast) fleet_toast = nullptr;
struct Session {
    std::string manager_id;
    uint32_t role = SM_UNKNOWN;
    bool suspended = false, opened = false, initializing = false;
    std::optional<ProfileFleet> inventory;
    bool isolated_ledger = false;
    uint64_t revision = 0;
    std::optional<PendingSale> sale;
    std::map<std::string, std::map<std::string, unsigned, std::less<>>, std::less<>> owned;
    std::optional<std::string> scope;
    std::filesystem::path map;
    std::string group;
    std::optional<linked_runs::Run> run;
    // A model entitlement alone cannot identify a discovered map vehicle.
    std::map<uint32_t, std::string> placements;
    bool placements_known = false;
    bool native_launch = false;
    bool resumed = false;
    bool profile_loaded = false;
    bool guest_profile = false;
    bool profile_fleet_initialized = false;
    bool group_initialized = false;
    bool deployments_loaded = false;
    bool roster_observed = false;
    uint64_t next_cleanup_attempt = 0;
    std::map<std::string, Deployment, std::less<>> deployments;
    std::map<std::string, uint64_t, std::less<>> saved_deployments;
    std::vector<std::string> deferred_linked_records;
    std::map<size_t, ObservedVehicle> observed;
    bool scope_unavailable = false;
    uintptr_t site = 0;
    bool restore_failed = false;
    bool starting_fleet_initialized = false;
    bool fresh_settings = false;
    std::optional<SaveVehicleSettings> save_settings;
    std::map<std::string, bool, std::less<>> starting_equipment;
    int resale_percentage = default_resale_percentage;
    VehicleEntrySession entry;
    uintptr_t gameplay_site = 0;
    bool gameplay_online = false;
    uint64_t token = 0;
};
thread_local Session* session;
thread_local uint64_t next_gameplay_token;

bool valid_id(std::string_view id) {
    return !id.empty() && id.size() <= max_id &&
           id.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") == id.npos;
}

bool single_player(uintptr_t site) {
    return site && !*reinterpret_cast<const uint8_t*>(site + online_offset);
}

const std::string& fleet_scope() {
    return session->run ? session->run->id : session->group;
}

bool map_key(std::string_view key) {
    return !key.empty() && key.size() % 2 == 0 && key.find_first_not_of("0123456789abcdef") == key.npos;
}

std::string_view take_field(std::string_view& record) {
    const auto separator = record.find(':');
    if (separator == record.npos) return {};
    const auto field = record.substr(0, separator);
    record.remove_prefix(separator + 1);
    return field;
}

bool deployment_revision(std::string_view field, uint64_t& revision) {
    if (field.empty()) return false;
    const auto end = field.data() + field.size();
    const auto result = std::from_chars(field.data(), end, revision);
    return result.ec == std::errc{} && result.ptr == end && revision != 0;
}

bool restore_entitlement(Session& target, std::string_view text) {
    std::string_view scope;
    if (text.substr(0, map_prefix.size()) == map_prefix) {
        text.remove_prefix(map_prefix.size());
        const auto separator = text.find(':');
        if (separator == text.npos) return false;
        scope = text.substr(0, separator);
        if (!map_key(scope)) return false;
        text.remove_prefix(separator + 1);
    } else {
        text.remove_prefix(prefix.size());
    }
    // A legacy entitlement without a quantity represents exactly one unit.
    unsigned units = 1;
    if (const auto pos = text.find(':'); pos != text.npos) {
        if (scope.empty()) return false;
        const auto end = text.data() + text.size();
        const auto parsed = std::from_chars(text.data() + pos + 1, end, units);
        if (parsed.ec != std::errc{} || parsed.ptr != end || units > max_vehicle_units) return false;
        text = text.substr(0, pos);
    }
    if (!valid_id(text)) return false;
    const auto entry = target.owned[std::string(scope)].emplace(text, units);
    return entry.second || entry.first->second == units;
}

std::string map_ownership_scope(const std::filesystem::path& map) {
    // Use the canonical profile and map directory names. Encode the key so
    // save records support Unicode names and have an unambiguous delimiter.
    const auto directory = map.parent_path();
    const auto key = (directory.parent_path().parent_path().filename() / directory.filename()).generic_u8string();
    constexpr char hex[] = "0123456789abcdef";
    std::string scope;
    scope.reserve(2 * key.size());
    for (const unsigned char byte : key) {
        scope.push_back(hex[byte >> 4]);
        scope.push_back(hex[byte & 0xf]);
    }
    return scope;
}

bool prepare_ownership_scope(uintptr_t site) {
    if (session->scope_unavailable) return false;
    if (session->scope) return true;
    try {
        const auto filename = pricing_site::native_filename(site);
        const auto map = pricing_site::local_map(filename, pricing_site::local_root());
        const auto& settings = session->save_settings;
        MapPricing pricing;
        std::vector<std::string> warnings;
        if (!settings || !settings->resale_percentage) {
            const auto path = map.empty() ? pricing_site::site_pricing_path(filename) : map_pricing_path(map);
            pricing = read_map_pricing(path, warnings);
        }
        session->resale_percentage = settings && settings->resale_percentage
            ? *settings->resale_percentage : pricing.resale_percentage;
        if (settings) {
            session->scope = settings->isolate ? save_ownership_scope : "";
            session->map = map;
            session->entry.restrict_unowned = !settings->allow_unowned;
            session->site = site;
            return true;
        }
        if (!map.empty() && !pricing.editable) throw std::runtime_error(warnings.front());
        session->scope = !map.empty() && pricing.map_only_ownership ? map_ownership_scope(map) : std::string{};
        session->map = map;
        session->entry.restrict_unowned = !map.empty() && pricing.restrict_unowned_vehicle_access;
        if constexpr (framework::release_features::linked_maps) {
            if (!map.empty()) session->group = pricing.ownership_group;
            if (session->run && session->run->group != session->group) session->run.reset();
        }
        session->site = site;
        return true;
    } catch (const std::exception& error) {
        session->scope_unavailable = true;
        framework::log(LogLevel::error, "ownership", "Unable to read the map's ownership setting: %s", error.what());
        return false;
    }
}

bool restore_placement(Session& target, std::string_view field) {
    target.placements_known = true;
    if (field == "-") return true;
    const auto sep = field.find(':');
    if (sep == field.npos || !valid_id(field.substr(sep + 1))) return false;
    uint32_t slot;
    const auto end = field.data() + sep;
    const auto result = std::from_chars(field.data(), end, slot);
    return result.ec == std::errc{} && result.ptr == end && slot <= INT32_MAX &&
           target.placements.emplace(slot, field.substr(sep + 1)).second;
}

#include "fleet_checkpoint.inl"

uintptr_t class_node(uintptr_t set, const char* text, size_t size) {
    const auto found = find_native(set, text, size);
    return found == set + tree_header_offset ? 0 : found;
}

bool ensure_class(uintptr_t set, std::string_view key) {
    if (class_node(set, key.data(), key.size())) return true;
    const NativeString row{key.data(), key.size(), {}};
    insert_native(set, &row);
    return class_node(set, key.data(), key.size()) != 0;
}

enum class ProfileOwnership { missing, unowned, owned, invalid };

// Legacy profile keys encode 0..20 in one character.
constexpr std::string_view quantity_digits = "0123456789ABCDEFGHIJK";
static_assert(quantity_digits.size() == max_vehicle_units + 1);
void remove_class(uintptr_t set, uintptr_t node);
#include "profile_fleet.inl"

void remove_class(uintptr_t set, uintptr_t node) {
    const auto removed = unlink_node(node, set + tree_header_offset);
    destroy_native_string(removed + node_string_offset);
    delete_native(removed, class_node_size);
    --*reinterpret_cast<size_t*>(set + tree_size_offset);
}

bool load_group_deployments(uintptr_t site) {
    if (session->deployments_loaded) return true;
    if (!next_node || !unlink_node || !session->profile_loaded) return false;

    const auto set = site + native_owned_offset;
    const auto first = *reinterpret_cast<const uintptr_t*>(set + tree_first_offset);
    const auto last = *reinterpret_cast<const uintptr_t*>(set + tree_last_offset);
    const auto header = set + tree_header_offset;
    const auto group_key = std::string(deployment_prefix) + fleet_scope() + ':';
    const auto sale_key = std::string(sale_prefix) + fleet_scope() + ':';
    decltype(session->deployments) records;
    size_t visited = 0;
    for (auto node = first; node && node != header; node = next_node(node)) {
        if (++visited > 65'536) return false;
        const auto& key = *reinterpret_cast<const NativeString*>(node + node_string_offset);
        const std::string_view record(key.data, key.size);
        if (record.substr(0, sale_key.size()) == sale_key) {
            const auto id = record.substr(sale_key.size());
            if (!valid_id(id)) return false;
            records[std::string(id)].sold = true;
        } else if (record.substr(0, group_key.size()) == group_key) {
            auto fields = record.substr(group_key.size());
            const auto id = take_field(fields);
            const auto generation = take_field(fields);
            uint64_t revision;
            if (!valid_id(id) || !deployment_revision(generation, revision) ||
                (fields != "-" && !map_key(fields))) return false;
            auto& deployment = records[std::string(id)];
            if (deployment.revision) return false;
            deployment.revision = revision;
            if (fields != "-") deployment.map = fields;
            deployment.record = record;
        }
        if (node == last) break;
    }
    session->deployments.swap(records);
    session->deployments_loaded = true;
    return true;
}

bool record_group_deployment(uintptr_t site, std::string_view id, std::string_view map, bool sale = false) {
    if (!load_group_deployments(site)) return false;
    auto& previous = session->deployments.try_emplace(std::string(id)).first->second;
    if (previous.revision == UINT64_MAX) return false;
    const auto revision = previous.revision + 1;
    auto scope_and_id = fleet_scope() + ':' + std::string(id);
    Deployment updated{revision, std::string(map), std::string(deployment_prefix) + scope_and_id + ':' +
        std::to_string(revision) + ':' + (map.empty() ? "-" : std::string(map)), previous.sold || sale};
    // Keep the sale marker when a later dispatch replaces the deployment record.
    const auto sale_record = sale && !previous.sold ? std::string(sale_prefix) + scope_and_id : std::string{};
    // Allocate the terrain receipt before changing the profile. An obsolete receipt
    // never supersedes the profile's revision when an older terrain save is opened.
    auto receipt = map.empty() ? session->saved_deployments.end() :
        session->saved_deployments.try_emplace(std::move(scope_and_id), 0).first;
    const auto set = site + native_owned_offset;
    const auto old_node = previous.record.empty() ? 0 : class_node(set, previous.record.data(), previous.record.size());
    if (!ensure_class(set, updated.record)) {
        if (receipt != session->saved_deployments.end() && !receipt->second) session->saved_deployments.erase(receipt);
        return false;
    }
    if (sale && ((!sale_record.empty() && !ensure_class(set, sale_record)) || !set_vehicle_owned(site, id, false))) {
        if (!sale_record.empty()) {
            if (const auto node = class_node(set, sale_record.data(), sale_record.size())) remove_class(set, node);
        }
        remove_class(set, class_node(set, updated.record.data(), updated.record.size()));
        return false;
    }
    if (old_node) remove_class(set, old_node);
    previous = std::move(updated);
    if (receipt != session->saved_deployments.end()) receipt->second = revision;
    return true;
}

bool local_saved_vehicle(uintptr_t site, size_t slot) {
    return is_saved_spawn && vehicle_player && is_saved_spawn(site, slot) &&
           vehicle_player(site, slot) == static_cast<int32_t>(native_machines::local_player(site));
}

bool authored_starter(uintptr_t site, size_t slot, uintptr_t metadata) {
    return native_machines::starts_owned(metadata) && !is_saved_spawn(site, slot);
}

void reconcile_group_vehicles(uintptr_t site) {
    const auto roster = native_machines::roster(site);
    const auto models = native_machines::models(site);
    if (!roster.valid() || !models.valid() || roster.size() > INT32_MAX) return;
    auto& observed = session->observed;
    std::set<std::string, std::less<>> departed, deployed_here;
    for (auto it = observed.begin(); it != observed.end();) {
        auto& vehicle = it->second;
        if (roster.at(it->first) != vehicle.machine ||
            native_machines::model_id(models.at(it->first), max_id) != vehicle.model) {
            if (!vehicle.stale) departed.insert(vehicle.model);
            it = observed.erase(it);
            continue;
        }
        if (!vehicle.stale) deployed_here.insert(vehicle.model);
        ++it;
    }

    for (size_t slot = 0; slot < roster.size(); ++slot) {
        const auto machine = roster.at(slot);
        if (!machine || observed.count(slot)) continue;
        const auto metadata = models.at(slot);
        const bool starter = authored_starter(site, slot, metadata);
        if (!starter && !local_saved_vehicle(site, slot)) continue;
        const auto id = native_machines::model_id(metadata, max_id);
        if (starter) {
            const auto sale = session->deployments.find(id);
            if (sale != session->deployments.end() && sale->second.sold &&
                station_equipment_kind(id) == EquipmentKind::vehicle)
                observed.emplace(slot, ObservedVehicle{machine, std::string(id), true});
            continue;
        }
        if (!valid_id(id) || station_equipment_kind(id) != EquipmentKind::vehicle) continue;
        const auto ownership = profile_ownership(site, id);
        if (ownership != ProfileOwnership::owned && ownership != ProfileOwnership::unowned) continue;
        const auto previous = session->deployments.find(id);
        const auto receipt_key = fleet_scope() + ':' + std::string(id);
        const auto receipt = session->saved_deployments.find(receipt_key);
        // The first visit can import a vehicle from a terrain save that predates receipts.
        const bool first_revision = previous != session->deployments.end() && previous->second.revision == 1 &&
                                    receipt == session->saved_deployments.end();
        const bool current = previous != session->deployments.end() && previous->second.map == *session->scope &&
            (first_revision || (receipt != session->saved_deployments.end() && receipt->second == previous->second.revision));
        bool stale = ownership == ProfileOwnership::unowned || deployed_here.count(id);
        if (!stale && !current) {
            const bool new_delivery = session->roster_observed;
            const bool legacy = previous == session->deployments.end() || !previous->second.revision;
            if (new_delivery || legacy) {
                if (!record_group_deployment(site, id, *session->scope))
                    throw std::runtime_error("Unable to record linked vehicle deployment");
                framework::log(LogLevel::info, "ownership", "Recorded linked vehicle %.*s on the active map",
                               static_cast<int>(id.size()), id.data());
            } else {
                stale = true;
            }
        }
        if (!stale && current && first_revision) session->saved_deployments.emplace(receipt_key, 1);
        observed.emplace(slot, ObservedVehicle{machine, std::string(id), stale});
        if (!stale) deployed_here.emplace(id);
    }
    session->roster_observed = true;

    for (const auto& id : departed) {
        const auto previous = session->deployments.find(id);
        if (!deployed_here.count(id) && previous != session->deployments.end() &&
            previous->second.map == *session->scope && !record_group_deployment(site, id, {}))
            framework::log(LogLevel::warning, "ownership", "Unable to record the return of %s", id.c_str());
    }

    const auto now = GetTickCount64();
    if (now < session->next_cleanup_attempt) return;
    session->next_cleanup_attempt = now + 1000;
    for (const auto& [slot, vehicle] : observed) {
        if (!vehicle.stale || native_machines::roster(site).at(slot) != vehicle.machine ||
            (!local_saved_vehicle(site, slot) && !authored_starter(site, slot, models.at(slot)))) continue;
        if (remove_stale_linked_vehicle(site, static_cast<uint32_t>(slot)))
            framework::log(LogLevel::info, "ownership", "Removed stale linked vehicle %s", vehicle.model.c_str());
    }
}

bool grant_starting_item(uintptr_t site, std::string_view id) {
    if (session->scope->empty() || !session->group.empty()) {
        const auto status = profile_ownership(site, id);
        if (status != ProfileOwnership::missing) return status == ProfileOwnership::owned;
    } else if (owns_vehicle(site, id)) {
        return true;
    }
    if (!set_vehicle_owned(site, id, true)) {
        framework::log(LogLevel::error, "ownership", "Unable to grant starting equipment %.*s",
                       static_cast<int>(id.size()), id.data());
        return false;
    }
    framework::log(LogLevel::info, "ownership", "Granted starting equipment %.*s",
                   static_cast<int>(id.size()), id.data());
    return true;
}

void grant_starter_loadout(uintptr_t site, std::string_view model, std::string_view attachment) {
    if (!valid_id(model) || station_equipment_kind(model) != EquipmentKind::vehicle ||
        !grant_starting_item(site, model)) return;
    if (valid_id(attachment) && station_equipment_kind(attachment) == EquipmentKind::attachment)
        grant_starting_item(site, attachment);
}

void grant_starting_fleet(uintptr_t site) {
    if (session->fresh_settings) return;
    if (session->starting_fleet_initialized) {
        // Old saves did not identify discoveries. Only adopt explicit map
        // starters with an existing entitlement. Never grant on resume.
        if (!session->native_launch || !session->resumed || session->placements_known) return;
        session->placements_known = true;
        const auto roster = native_machines::roster(site);
        const auto models = native_machines::models(site);
        for (uint32_t slot = 0; slot < roster.size() && slot <= INT32_MAX; ++slot) {
            const auto metadata = models.at(slot);
            if (!roster.at(slot) || native_machines::loadout_machine(site, slot) || !native_machines::starts_owned(metadata) ||
                (is_saved_spawn && is_saved_spawn(site, slot))) continue;
            const auto id = native_machines::model_id(metadata, max_id);
            if (station_equipment_kind(id) == EquipmentKind::vehicle && owns_vehicle(site, id))
                session->placements.emplace(slot, id);
        }
        return;
    }
    session->placements_known = true;
    std::map<std::string, unsigned, std::less<>> starters;
    session->starting_fleet_initialized = true;

    const auto& selections = session->starting_equipment;
    const auto omitted = [&](std::string_view id) {
        const auto selected = selections.find(id);
        return selected != selections.end() && !selected->second;
    };
    const auto placed = native_machines::roster(site);
    const auto models = native_machines::models(site);
    for (size_t slot = 0; slot < placed.size(); ++slot) {
        const auto metadata = models.at(slot);
        if (!placed.at(slot) || native_machines::loadout_machine(site, slot) ||
            !native_machines::starts_owned(metadata)) continue;
        const auto id = native_machines::model_id(metadata, max_id);
        if (omitted(id) || !valid_id(id) || station_equipment_kind(id) != EquipmentKind::vehicle) continue;
        // Only issue duplicate starter grants to a new fleet. Starting another
        // site on a shared profile must not replace previously sold copies.
        auto [starter, inserted] = starters.try_emplace(std::string(id), 0);
        if (inserted && owns_vehicle(site, id)) starter->second = max_vehicle_units;
        const auto choice = native_machines::model_id(metadata + native_machines::placed_attachment_choice_offset, max_id);
        const auto fitted = native_machines::model_id(metadata + native_machines::placed_attachment_model_offset, max_id);
        const auto attachment = fitted.empty() ? authored_vehicle_attachment(id, choice) : fitted;
        grant_starter_loadout(site, id, omitted(attachment) ? std::string_view{} : attachment);
        if (!owns_vehicle(site, id)) continue;
        session->placements.emplace(static_cast<uint32_t>(slot), id);
        if (starter->second >= max_vehicle_units) continue;
        const auto quantity = ++starter->second;
        if (quantity > 1 && session->group.empty() &&
            !set_units(site, id, quantity))
            framework::log(LogLevel::warning, "ownership", "Could not record duplicate starter vehicle");
    }
    for (const auto& [id, start_owned] : selections) {
        if (!start_owned || station_equipment_kind(id) == EquipmentKind::none ||
            !station_equipment_dispatchable(id) || owns_vehicle(site, id)) continue;
        if (!set_vehicle_owned(site, id, true))
            framework::log(LogLevel::error, "ownership", "Unable to grant selected starting equipment %s", id.c_str());
    }
    session->starting_equipment.clear();
}

void grant_linked_starters(uintptr_t site) {
    namespace fs = std::filesystem;
    const auto sites = session->map.parent_path().parent_path();
    const auto root = pricing_site::local_root();
    std::error_code error;
    for (fs::directory_iterator entry(sites, error), end; !error && entry != end; entry.increment(error)) {
        try {
            auto filename = entry->path() / entry->path().filename();
            filename += L".toml";
            const auto map = pricing_site::local_map(filename, root);
            if (map.empty() || map.parent_path().parent_path() != sites) continue;
            std::vector<std::string> warnings;
            const auto pricing = read_map_pricing(map_pricing_path(map), warnings);
            if (!pricing.editable || !pricing.map_only_ownership || pricing.ownership_group != session->group) continue;
            for (const auto& starter : read_authored_starters(map)) {
                const auto model = authored_vehicle_model(starter.machine);
                grant_starter_loadout(site, model, authored_vehicle_attachment(model, starter.attachment));
            }
        } catch (const std::exception& error) {
            framework::log(LogLevel::warning, "ownership", "Unable to read a linked starter loadout: %s", error.what());
        }
    }
}

void initialize_group_fleet(uintptr_t site) {
    if (session->group_initialized) return;
    session->group_initialized = true;
    const auto fleet = session->owned.find(*session->scope);
    if (!session->run && fleet != session->owned.end()) {
        for (const auto& [id, units] : fleet->second) {
            if (!units) continue;
            if (profile_ownership(site, id) != ProfileOwnership::missing) continue;
            if (!set_vehicle_owned(site, id, true))
                framework::log(LogLevel::error, "ownership", "Unable to import map-owned vehicle %s into its group", id.c_str());
        }
    }
    grant_starting_fleet(site);
    grant_linked_starters(site);
}

void initialize_ordinary_fleet(uintptr_t site) {
    if (session->profile_fleet_initialized) return;
    session->profile_fleet_initialized = true;
    grant_starting_fleet(site);
}

template<bool guest>
void station_receipt(uintptr_t site, const StationReceipt* receipt) {
    if (session && session->site == site && fleet_session_active(site) && session->sale && receipt && receipt->kind == 1 &&
        native_build::online(site) && native_build::guest(site) == guest && session->guest_profile == guest) {
        auto& sale = *session->sale;
        if (sale.state == ReturnState::submitted && sale.player == native_machines::local_player(site)) {
            const bool matched = GetTickCount64() < sale.deadline && !receipt->error.size &&
                receipt->slot >= 0 && static_cast<uint32_t>(receipt->slot) == sale.slot &&
                receipt->model.data && std::string_view(receipt->model.data, receipt->model.size) == sale.model;
            sale.state = matched ? ReturnState::confirmed : ReturnState::rejected;
        }
    }
    reinterpret_cast<void (*)(uintptr_t, const StationReceipt*)>(original_receipt[guest])(site, receipt);
}

double* active_balance(uintptr_t site) {
    if (!ownership_active(site)) return nullptr;
    auto module = GetModuleHandleW(L"cash_control.dll");
    if (!module) module = GetModuleHandleW(L"cash_control.1.dll");
    if (module) {
        const auto get_api = reinterpret_cast<CCGetCashApiFn>(GetProcAddress(module, "CCGetCashApi"));
        const auto* cash = get_api ? get_api(CC_CASH_API_V1) : nullptr;
        if (cash && cash->version == CC_CASH_API_V1 && cash->size >= sizeof(CCCashApi) && cash->balance_slot) {
            double* amount = nullptr;
            const auto result = cash->balance_slot(site, &amount);
            if (result != CC_CASH_UNMANAGED)
                return result == CC_CASH_ACTIVE && amount && std::isfinite(*amount) ? amount : nullptr;
        }
    }
    auto* amount = reinterpret_cast<double*>(site + money_offset);
    return std::isfinite(*amount) ? amount : nullptr;
}
} // namespace

bool initialize_ownership(const MLApi& api) {
    if (!native_build::supported(api)) return false;
    fleet_toast = api.Toast;
    constexpr uint8_t find_prologue[]{0x41,0x55,0x41,0x54,0x55,0x57,0x56,0x53,0x48,0x83,0xEC,0x28};
    constexpr uint8_t insert_prologue[]{0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x55,0x57,0x56,0x53,0x48,0x83,0xEC,0x28};
    constexpr uint8_t destroy_prologue[]{0x48,0x8b,0x01,0x48,0x83,0xc1,0x10,0x48,0x39,0xc8,0x74,0x0c};
    constexpr uint8_t delete_prologue[]{0xe9,0xdb,0xff,0xff,0xff};
    if (std::memcmp(api.game + find_rva, find_prologue, sizeof find_prologue) != 0 ||
        std::memcmp(api.game + insert_rva, insert_prologue, sizeof insert_prologue) != 0 ||
        std::memcmp(api.game + destroy_string_rva, destroy_prologue, sizeof destroy_prologue) != 0 ||
        std::memcmp(api.game + delete_rva, delete_prologue, sizeof delete_prologue) != 0) {
        framework::log(LogLevel::error, "ownership", "Native save ownership signature changed");
        return false;
    }
    find_native = reinterpret_cast<FindOwned>(api.game + find_rva);
    insert_native = reinterpret_cast<InsertString>(api.game + insert_rva);
    destroy_native_string = reinterpret_cast<DestroyString>(api.game + destroy_string_rva);
    delete_native = reinterpret_cast<DeleteAllocation>(api.game + delete_rva);
    using native_machines::placed_model_rva;
    using native_machines::placed_model_prologue;
    if (std::memcmp(api.game + placed_model_rva, placed_model_prologue, sizeof placed_model_prologue) == 0)
        read_deployed_model = reinterpret_cast<decltype(read_deployed_model)>(api.game + placed_model_rva);
    else framework::log(LogLevel::error, "ownership", "Native deployed equipment model signature changed");
    using native_machines::remove_vehicle_rva;
    using native_machines::remove_vehicle_prologue;
    if (std::memcmp(api.game + station_return_refusal_rva, station_return_refusal_prologue,
                    sizeof station_return_refusal_prologue) == 0 &&
        std::memcmp(api.game + remove_vehicle_rva, remove_vehicle_prologue, sizeof remove_vehicle_prologue) == 0) {
        station_return_refusal = reinterpret_cast<decltype(station_return_refusal)>(api.game + station_return_refusal_rva);
        remove_sold_vehicle = reinterpret_cast<decltype(remove_sold_vehicle)>(api.game + remove_vehicle_rva);
    } else {
        framework::log(LogLevel::error, "ownership", "Native Station return signature changed");
    }
    if (std::memcmp(api.game + saved_spawn_rva, saved_spawn_prologue, sizeof saved_spawn_prologue) ||
        std::memcmp(api.game + fitted_slot_rva, fitted_slot_prologue, sizeof fitted_slot_prologue) ||
        std::memcmp(api.game + excavator_body_rva, excavator_body_prologue, sizeof excavator_body_prologue) ||
        std::memcmp(api.game + rotator_rva, rotator_prologue, sizeof rotator_prologue) ||
        std::memcmp(api.game + rotator_refusal_rva, rotator_refusal_prologue, sizeof rotator_refusal_prologue) ||
        std::memcmp(api.game + set_rotator_rva, set_rotator_prologue, sizeof set_rotator_prologue) ||
        std::memcmp(api.game + owner_root_rva, owner_root_prologue, sizeof owner_root_prologue) ||
        std::memcmp(api.game + vehicle_player_rva, vehicle_player_prologue, sizeof vehicle_player_prologue)) {
        framework::log(LogLevel::error, "ownership", "Station ownership or attachment bindings changed");
        return false;
    }
    fitted_slot = reinterpret_cast<decltype(fitted_slot)>(api.game + fitted_slot_rva);
    excavator_body = reinterpret_cast<decltype(excavator_body)>(api.game + excavator_body_rva);
    rotator = reinterpret_cast<decltype(rotator)>(api.game + rotator_rva);
    rotator_refusal = reinterpret_cast<decltype(rotator_refusal)>(api.game + rotator_refusal_rva);
    set_rotator = reinterpret_cast<decltype(set_rotator)>(api.game + set_rotator_rva);
    owner_root = reinterpret_cast<decltype(owner_root)>(api.game + owner_root_rva);
    vehicle_player = reinterpret_cast<decltype(vehicle_player)>(api.game + vehicle_player_rva);
    is_saved_spawn = reinterpret_cast<decltype(is_saved_spawn)>(api.game + saved_spawn_rva);
    constexpr uint8_t next_node_prologue[]{0x48,0x8B,0x41,0x18,0x48,0x85,0xC0,0x74};
    constexpr uint8_t previous_node_prologue[]{0x8B,0x01,0x85,0xC0,0x75,0x0A,0x48,0x8B};
    constexpr uint8_t unlink_prologue[]{0x53,0x4C,0x8B,0x51,0x10,0x4C,0x8B,0x49,0x18,0x49,0x89,0xCB};
    constexpr uint32_t next_node_rva = 0x1CE8170;
    constexpr uint32_t previous_node_rva = 0x1CE80C0;
    constexpr uint32_t unlink_node_rva = 0x1CECF50;
    if (std::memcmp(api.game + next_node_rva, next_node_prologue, sizeof next_node_prologue) == 0 &&
        std::memcmp(api.game + previous_node_rva, previous_node_prologue, sizeof previous_node_prologue) == 0 &&
        std::memcmp(api.game + unlink_node_rva, unlink_prologue, sizeof unlink_prologue) == 0) {
        next_node = reinterpret_cast<TreeNeighbor>(api.game + next_node_rva);
        previous_node = reinterpret_cast<TreeNeighbor>(api.game + previous_node_rva);
        unlink_node = reinterpret_cast<UnlinkNode>(api.game + unlink_node_rva);
        save_ready = true;
    } else {
        framework::log(LogLevel::error, "ownership", "Equipment profile signatures changed");
    }
    return save_ready;
}

void set_sale_polling(bool available) { sale_polling = available; }

void enable_ownership(const MLApi& api) {
    receipt_ready[0] = api.HookCall(mod_id, 0x10A3572, 0xD553B0, reinterpret_cast<void*>(&station_receipt<false>), &original_receipt[0]);
    receipt_ready[1] = api.HookCall(mod_id, 0xC26B81, 0xD553B0, reinterpret_cast<void*>(&station_receipt<true>), &original_receipt[1]);
    if (!receipt_ready[0] || !receipt_ready[1])
        framework::log(LogLevel::error, "ownership", "Deployed sales need station receipts (host=%d guest=%d)",
                       receipt_ready[0], receipt_ready[1]);
    ready = true;
}

bool ownership_enabled() { return ready && managed_launch; }

bool vehicle_save_settings_available() { return ready && save_ready; }

const PriceTuning* saved_price_tuning(uintptr_t site) {
    return session && session->site == site && fleet_session_active(site) && session->save_settings && !native_build::guest(site)
        ? &session->save_settings->tuning : nullptr;
}

bool ownership_active(uintptr_t site) {
    if (!ready || !session || !site || !fleet_session_active(site) || (session->site && session->site != site) ||
        *reinterpret_cast<const uint8_t*>(site + native_build::editor_mode_offset) ||
        *reinterpret_cast<const uint8_t*>(site + native_build::read_only_world_offset) ||
        (session->native_launch && !session->profile_loaded) ||
        (native_build::online(site) && !session->profile_loaded) ||
        session->guest_profile != native_build::guest(site) || !prepare_ownership_scope(site)) return false;
    if (session->initializing) return true;
    const bool shared = session->scope->empty();
    if ((shared && !session->profile_loaded) || !load_inventory(site)) return false;
    session->initializing = true;
    struct Reset { ~Reset() { session->initializing = false; } } reset;
    if (shared) initialize_ordinary_fleet(site);
    else if (session->native_launch) grant_starting_fleet(site);
    return !session->restore_failed;
}

void observe_vehicle_entry_site(uintptr_t site) {
    if (session && session->native_launch && site && !ownership_active(site)) return;
    // F10 cleanup runs on the host. Vehicle entry overrides remain offline only.
    if (session && site && !session->restore_failed && (!session->site || session->site == site) &&
        !native_build::guest(site) && (!session->gameplay_site || session->gameplay_online != native_build::online(site))) {
        session->gameplay_site = site;
        session->gameplay_online = native_build::online(site);
        session->token = ++next_gameplay_token;
    }
    if (session && !session->entry.site && single_player(site) && ownership_active(site)) session->entry.site = site;
}

uint64_t gameplay_session_token(uintptr_t site) {
    return session && site && session->gameplay_site == site && fleet_session_active(site) &&
        !native_build::guest(site) && session->gameplay_online == native_build::online(site)
        ? session->token : 0;
}

bool vehicle_sale_pending(uintptr_t site) {
    return session && session->site == site && session->sale.has_value();
}

VehicleEntrySession* vehicle_entry_session(uintptr_t site) {
    return session && site && session->entry.site == site && single_player(site) && ownership_active(site) ? &session->entry : nullptr;
}

unsigned owned_units(uintptr_t site, std::string_view id) {
    if (!ownership_active(site) || !valid_id(id)) return 0;
    const auto entry = session->inventory->find(id);
    return entry == session->inventory->end() ? 0 : entry->second;
}

bool claimed_placement(uintptr_t site, uint32_t slot, std::string_view id) {
    if (!session || site != session->site || native_build::guest(site) ||
        native_machines::loadout_machine(site, slot)) return false;
    const auto found = session->placements.find(slot);
    return found != session->placements.end() && found->second == id &&
           deployed_equipment_model(site, slot) == id && (!is_saved_spawn || !is_saved_spawn(site, slot)) &&
           owns_vehicle(site, id);
}

bool owns_vehicle(uintptr_t site, std::string_view id) {
    return owned_units(site, id) != 0;
}

void track_linked_vehicles(uintptr_t site) noexcept {
    try {
        if (!is_saved_spawn || !vehicle_player || !ownership_active(site) || session->group.empty() ||
            native_machines::station_dispatch_active(site) || !load_group_deployments(site)) return;
        reconcile_group_vehicles(site);
    } catch (const std::exception& error) {
        framework::log(LogLevel::error, "ownership", "Unable to track linked vehicles: %s", error.what());
    }
}

bool stale_linked_vehicle(uintptr_t site, size_t slot) {
    if (!session || session->site != site || session->group.empty()) return false;
    const auto found = session->observed.find(slot);
    return found != session->observed.end() && found->second.stale &&
           native_machines::roster(site).at(slot) == found->second.machine;
}

static bool set_units(uintptr_t site, std::string_view id, unsigned units) {
    if (!ownership_active(site) || !valid_id(id) || units > max_vehicle_units) return false;
    try { return update_inventory(site, id, units); }
    catch (...) { return false; }
}

bool set_vehicle_owned(uintptr_t site, std::string_view id, bool owned) {
    // Existing grants and the v1 API are idempotent, including for a fleet of several.
    return (owned && owns_vehicle(site, id)) || set_units(site, id, owned ? 1 : 0);
}

std::optional<double> vehicle_balance(uintptr_t site) {
    if (const auto* balance = active_balance(site)) return *balance;
    return {};
}

bool fleet_needs_checkpoint(uintptr_t site) {
    // The inventory and the money can belong to different accounts. Either
    // side of a paid trade can become unreachable if the first save fails.
    if (!fleet_session_active(site) || session->site != site || !session->scope) return true;
    SMContext ctx{sizeof(SMContext)};
    if (!save_api || !save_api->context || save_api->context(&ctx) != SM_OK || !ctx.ready ||
        ctx.session != session->manager_id || ctx.role != session->role) return true;
    if (ctx.checkpoint[0]) return false;
    uint32_t cash{};
    return account_scope() != SM_PROFILE || !wallet_scope ||
           wallet_scope(ctx.session, &cash) != SM_OK || cash != SM_PROFILE;
}

int vehicle_resale_percentage(uintptr_t site) {
    return site && session && session->site == site ? session->resale_percentage : default_resale_percentage;
}

std::string_view deployed_equipment_model(uintptr_t site, size_t slot) {
    if (!site || !native_machines::roster(site).at(slot)) return {};
    const auto metadata = native_machines::models(site).at(slot);
    if (!metadata) return {};
    if (read_deployed_model) {
        const auto model = native_machines::model_id(read_deployed_model(site, slot), max_id);
        if (!model.empty()) return model;
    }
    return native_machines::model_id(metadata, max_id);
}

PurchaseResult buy_vehicle(uintptr_t site, std::string_view id, int price) {
    auto* balance = active_balance(site);
    if (!balance || !valid_id(id) || price < 0) return PurchaseResult::unavailable;
    if (price && fleet_needs_checkpoint(site)) return PurchaseResult::unavailable;
    const auto units = owned_units(site, id);
    if (units && (station_equipment_kind(id) != EquipmentKind::vehicle ||
                  !session->group.empty() || units >= max_vehicle_units)) return PurchaseResult::owned;
    if (!station_equipment_dispatchable(id)) return PurchaseResult::unavailable;
    if (!can_afford_vehicle(*balance, price)) return PurchaseResult::insufficient_funds;

    if (!update_inventory(site, id, units + 1, balance, -100LL * price)) {
        framework::log(LogLevel::error, "ownership", "Unable to record purchase of %.*s",
                       static_cast<int>(id.size()), id.data());
        return PurchaseResult::unavailable;
    }
    framework::log(LogLevel::info, "ownership", "Purchased %.*s for %d (%u owned)",
                   static_cast<int>(id.size()), id.data(), price, units + 1);
    return PurchaseResult::bought;
}

namespace {
struct Deployments {
    unsigned count = 0;
    uint32_t first = UINT32_MAX;
    bool selected = false;
};

// Match the On Site row builder. Type zero is "the site's", even if the
// game's single-player owner lookup also returns player zero for that slot.
std::optional<bool> local_deployment(uintptr_t site, uint32_t slot, std::string_view model) {
    if (native_machines::loadout_machine(site, slot)) return false;
    if (!native_build::online(site) && claimed_placement(site, slot, model)) return true;
    const auto* types = *reinterpret_cast<const uint8_t* const*>(site + owner_type_offset);
    if (!owner_root || !vehicle_player || !types) return {};
    const auto root = owner_root(site, slot);
    if (root >= native_machines::roster(site).size()) return {};
    if (!types[root]) return claimed_placement(site, slot, model);
    const auto owner = vehicle_player(site, slot);
    return owner >= 0 && static_cast<uint32_t>(owner) == native_machines::local_player(site);
}

std::optional<Deployments> deployments_for(uintptr_t site, std::string_view id, uint32_t selected) {
    const auto roster = native_machines::roster(site);
    const auto models = native_machines::models(site);
    if (!roster.valid() || !models.valid() || roster.size() > INT32_MAX || models.size() < roster.size()) return {};
    Deployments result;
    for (uint32_t slot = 0; slot < roster.size(); ++slot) {
        if (!roster.at(slot)) continue;
        const auto model = deployed_equipment_model(site, slot);
        if (model != id) continue;
        const auto local = local_deployment(site, slot, model);
        if (!local) return {};
        if (!*local) continue;
        if (!result.count) result.first = slot;
        ++result.count;
        if (slot == selected) result.selected = true;
    }
    return result;
}
} // namespace

bool multiplayer_station(uintptr_t site) {
    return ownership_enabled() && native_build::online(site);
}

// Use the same owner root and player lookup as Dirt Town's On Site list.
// Do not infer ownership from the driver, the model or the host's inventory.
// Network callbacks may run without the local UI thread's Session.
bool can_return_machine(uintptr_t site, uint32_t player, uint32_t slot) {
    if (native_machines::loadout_machine(site, slot)) return false;
    if (!multiplayer_station(site)) return true;
    const auto live = native_machines::roster(site);
    if (!live.at(slot) || player > INT32_MAX || !owner_root || !vehicle_player) return false;
    const auto* types = *reinterpret_cast<const uint8_t* const*>(site + owner_type_offset);
    const auto root = owner_root(site, slot);
    if (!types || root >= live.size() || !live.at(root)) return false;
    if (types[root]) return vehicle_player(site, slot) == static_cast<int32_t>(player);
    // Map-owned equipment stays on site unless a saved starter belongs
    // to the host. A guest can never claim the host's starter by driving it.
    return !native_build::guest(site) && player == native_machines::local_player(site) &&
           claimed_placement(site, slot, deployed_equipment_model(site, slot));
}

std::optional<unsigned> deployed_units(uintptr_t site, std::string_view id) {
    if (!ownership_active(site) || !valid_id(id)) return {};
    if (const auto placements = deployments_for(site, id, UINT32_MAX)) return placements->count;
    return {};
}

namespace {
// A single attachment entitlement can be in use on several machines. For
// a standalone sale collect its local deployments and pay for the model once.
EquipmentSaleResult plan_tool_sale(uintptr_t site, std::string_view id, SaleQuote& quote) {
    const auto live = native_machines::roster(site);
    std::set<uint32_t> fitted, protected_tools;
    for (uint32_t host = 0; host < live.size(); ++host) {
        if (!live.at(host)) continue;
        const auto model = deployed_equipment_model(site, host);
        if (station_equipment_kind(model) != EquipmentKind::vehicle) continue;
        const auto tool = fitted_slot(site, host);
        const auto body = id == "tiltrotator" ? excavator_body(site, live.at(host)) : 0;
        if (!body && (tool < 0 || deployed_equipment_model(site, tool) != id)) continue;
        const auto here = local_deployment(site, host, model);
        if (!here) return EquipmentSaleResult::unavailable;
        if (tool >= 0) (*here ? fitted : protected_tools).insert(tool);
        if (body && *here && rotator(body)) {
            if (rotator_refusal(site, body)) return EquipmentSaleResult::tool_blocked;
            quote.tools.push_back({std::string(id), host, body, ToolRemoval::rotator, 0});
        }
    }
    for (uint32_t slot = 0; slot < live.size(); ++slot) {
        if (!live.at(slot) || deployed_equipment_model(site, slot) != id || protected_tools.count(slot) ||
            native_machines::loadout_machine(site, slot)) continue;
        if (!fitted.count(slot)) {
            // Leave a map's unclaimed tools alone, even if the player owns
            // another copy with the same catalog ID.
            const auto local = local_deployment(site, slot, id);
            if (!local) return EquipmentSaleResult::unavailable;
            if (!*local) continue;
        }
        const auto mode = tool_removal(site, slot, UINT32_MAX);
        if (mode != ToolRemoval::separate) return EquipmentSaleResult::tool_blocked;
        quote.tools.push_back({std::string(id), slot, live.at(slot), mode, 0});
    }
    return EquipmentSaleResult::ready;
}
} // namespace

static EquipmentSaleResult plan_sale(uintptr_t site, std::string_view id, int price, uint32_t selected,
                                     const std::vector<EquipmentOffer>& offers, SaleQuote& quote) {
    auto& slot_to_remove = quote.vehicle_slot;
    slot_to_remove = selected;
    const auto kind = station_equipment_kind(id);
    if (!vehicle_balance(site) || !valid_id(id) || price < 0 ||
        *reinterpret_cast<const uint8_t*>(site + native_build::editor_mode_offset) ||
        *reinterpret_cast<const uint8_t*>(site + native_build::read_only_world_offset) ||
        kind == EquipmentKind::none) return EquipmentSaleResult::unavailable;
    if (!owns_vehicle(site, id)) return EquipmentSaleResult::unowned;
    if (native_machines::station_dispatch_active(site)) return EquipmentSaleResult::station_busy;

    const auto placed = native_machines::roster(site);
    const auto models = native_machines::models(site);
    if (!placed.valid() || !models.valid() || placed.size() > INT32_MAX) return EquipmentSaleResult::unavailable;
    const auto rate = vehicle_resale_percentage(site);
    quote.cents = vehicle_sale_cents(price, rate);
    if (kind != EquipmentKind::vehicle) {
        if (placed.size() && (!read_deployed_model || models.size() < placed.size()))
            return EquipmentSaleResult::unavailable;
        slot_to_remove = UINT32_MAX;
        if (kind == EquipmentKind::attachment) {
            const auto status = plan_tool_sale(site, id, quote);
            if (native_build::online(site) && !quote.tools.empty()) return EquipmentSaleResult::return_required;
            return status;
        }
        for (uint32_t slot = 0; slot < placed.size(); ++slot) {
            if (deployed_equipment_model(site, slot) != id) continue;
            if (native_build::online(site)) {
                const auto local = local_deployment(site, slot, id);
                if (!local) return EquipmentSaleResult::unavailable;
                if (!*local) continue;
            }
            return EquipmentSaleResult::return_required;
        }
        return EquipmentSaleResult::ready;
    }

    const auto deployed = deployments_for(site, id, slot_to_remove);
    if (!deployed) return EquipmentSaleResult::unavailable;
    const auto owned = owned_units(site, id);
    if (deployed->count > owned) return EquipmentSaleResult::excess;
    if (native_build::online(site) && session->sale) return EquipmentSaleResult::station_busy;
    if (slot_to_remove != UINT32_MAX) {
        if (!deployed->selected) return EquipmentSaleResult::unavailable;
    } else {
        // Prefer an undeployed copy. Never guess which of several live
        // vehicles the player intended to part with.
        if (owned > deployed->count) return EquipmentSaleResult::ready;
        if (deployed->count > 1) return EquipmentSaleResult::select_copy;
        slot_to_remove = deployed->first;
    }
    // Auto-select only a single locally owned deployment, just as offline.
    // Keep other players' copies out of both the selection and the return.
    if (native_build::online(site)) {
        if (!sale_polling || !receipt_ready[native_build::guest(site)] ||
            !can_return_machine(site, native_machines::local_player(site), slot_to_remove))
            return EquipmentSaleResult::unavailable;
        quote.vehicle = placed.at(slot_to_remove);
        quote.network_return = true;
        return EquipmentSaleResult::ready;
    }
    if (!station_return_refusal || !remove_sold_vehicle ||
        station_return_refusal(site, native_machines::local_player(site), slot_to_remove))
        return EquipmentSaleResult::despawn_blocked;
    quote.vehicle = placed.at(slot_to_remove);
    const auto add = [&](std::string_view tool, uint32_t slot, uintptr_t machine, ToolRemoval mode) {
        if (mode == ToolRemoval::blocked) return EquipmentSaleResult::tool_blocked;
        for (const auto& included : quote.tools)
            if (included.id == tool) return EquipmentSaleResult::unavailable;
        for (const auto& offer : offers) {
            if (offer.kind != EquipmentKind::attachment || offer.id != tool || offer.price < 0) continue;
            quote.tools.push_back({offer.id, slot, machine, mode, offer.price});
            quote.cents += vehicle_sale_cents(offer.price, rate);
            return EquipmentSaleResult::ready;
        }
        return EquipmentSaleResult::unavailable;
    };

    // Read the same live coupling as the On Site panel. The recipe's default
    // attachment can have been replaced, parked or sold since delivery.
    const auto tool = fitted_slot(site, static_cast<int32_t>(slot_to_remove));
    if (tool >= 0) {
        if (native_machines::loadout_machine(site, tool)) return EquipmentSaleResult::tool_blocked;
        const auto model = deployed_equipment_model(site, tool);
        if (model.empty()) return EquipmentSaleResult::unavailable;
        if (station_equipment_kind(model) == EquipmentKind::attachment && owns_vehicle(site, model)) {
            const auto status = add(model, tool, placed.at(tool), tool_removal(site, tool, slot_to_remove));
            if (status != EquipmentSaleResult::ready) return status;
        }
    }
    // The tiltrotator is part of the excavator body and has no roster slot.
    if (const auto body = excavator_body(site, quote.vehicle); body && rotator(body) && owns_vehicle(site, "tiltrotator"))
        return add("tiltrotator", slot_to_remove, body, ToolRemoval::with_vehicle);
    return EquipmentSaleResult::ready;
}

SaleQuote equipment_sale_quote(uintptr_t site, std::string_view id, int price, uint32_t slot,
                               const std::vector<EquipmentOffer>& offers) {
    SaleQuote quote;
    quote.status = plan_sale(site, id, price, slot, offers, quote);
    // Check the full quote (including mounted tools) before any return or despawn.
    if (quote.status == EquipmentSaleResult::ready && quote.cents && fleet_needs_checkpoint(site))
        quote.status = EquipmentSaleResult::checkpoint_required;
    return quote;
}

EquipmentSaleResult sell_equipment(uintptr_t site, std::string_view id, int price, uint32_t slot,
                                   const std::vector<EquipmentOffer>& offers, const SaleQuote* expected) {
    const auto quote = equipment_sale_quote(site, id, price, slot, offers);
    if (quote.status != EquipmentSaleResult::ready) return quote.status;
    if (expected && !(quote == *expected)) return EquipmentSaleResult::changed;
    if (quote.network_return) return EquipmentSaleResult::return_required;
    const double proceeds = quote.cents / 100.0;
    auto* balance = active_balance(site);
    if (!balance || !std::isfinite(*balance + proceeds)) return EquipmentSaleResult::unavailable;
    const bool vehicle = station_equipment_kind(id) == EquipmentKind::vehicle;
    const auto units = owned_units(site, id);
    if (!units) return EquipmentSaleResult::unowned;

    // As in the game's return operation, remove independent tools first.
    // Defer all changes to ownership and cash until native removal succeeds.
    for (const auto& tool : quote.tools) {
        if (tool.removal == ToolRemoval::with_vehicle) continue;
        if (tool.removal == ToolRemoval::rotator) {
            set_rotator(tool.machine, site + native_machines::physics_world_offset, false);
            if (rotator(tool.machine)) return EquipmentSaleResult::tool_blocked;
        } else if (native_machines::roster(site).at(tool.slot) != tool.machine ||
                   !remove_sale_tool(site, tool.slot)) return EquipmentSaleResult::tool_blocked;
    }
    if (quote.vehicle) {
        const auto target = quote.vehicle_slot;
        if (native_machines::roster(site).at(target) != quote.vehicle || !remove_sold_vehicle(site, target) ||
            native_machines::roster(site).at(target)) return EquipmentSaleResult::despawn_blocked;
        for (const auto& tool : quote.tools)
            if (native_machines::roster(site).at(tool.slot)) return EquipmentSaleResult::tool_blocked;
    }

    // Commit a vehicle and its fitted tools in one revision, after removal or receipt.
    auto changes = *session->inventory;
    changes[std::string(id)] = units - 1;
    if (vehicle) for (const auto& tool : quote.tools) changes[tool.id] = 0;
    if (!store_inventory(std::move(changes),balance,quote.cents,id)) return EquipmentSaleResult::unavailable;
    if (quote.vehicle) session->placements.erase(quote.vehicle_slot);
    framework::log(LogLevel::info, "ownership", "Sold %.*s for %.2f (%zu fitted or parked tools)",
                   static_cast<int>(id.size()), id.data(), proceeds, quote.tools.size());
    return EquipmentSaleResult::sold;
}

// Recheck the original selection. A model sale may now have a spare or
// several deployed copies, even if the previously quoted slot still exists.
bool request_vehicle_sale(uintptr_t site, const EquipmentOffer& offer, const SaleQuote& expected, uint32_t selected) {
    if (!expected.network_return || expected.status != EquipmentSaleResult::ready ||
        !(equipment_sale_quote(site, offer.id, offer.price, selected, {}) == expected)) return false;
    const auto deployed = deployed_units(site, offer.id);
    if (!deployed || !*deployed) return false;
    session->sale = PendingSale{offer.id, expected.vehicle_slot, native_machines::local_player(site),
                                expected.vehicle, owned_units(site, offer.id), *deployed, offer.price,
                                expected.cents, GetTickCount64() + 30000};
    return true;
}

void observe_sale_return(uintptr_t site, uint32_t slot) {
    if (!session || session->site != site || !session->sale) return;
    auto& sale = *session->sale;
    if (sale.state == ReturnState::requested && sale.slot == slot && native_machines::roster(site).at(slot) == sale.machine &&
        deployed_equipment_model(site, slot) == sale.model && can_return_machine(site, sale.player, slot))
        sale.state = ReturnState::submitted;
    else session->sale.reset();
}

void poll_vehicle_sale(uintptr_t site, const MLApi& api) {
    if (!session || !session->sale || session->site != site) return;
    if (!fleet_session_active(site)) { session->sale.reset(); return; }
    const auto& sale = *session->sale;
    const auto roster = native_machines::roster(site);
    const auto current = roster.at(sale.slot);
    if (sale.state != ReturnState::rejected && GetTickCount64() < sale.deadline &&
        native_build::online(site) && ownership_active(site) &&
        sale.player == native_machines::local_player(site) && roster.valid() &&
        owned_units(site, sale.model) == sale.owned) {
        if (current == sale.machine && deployed_equipment_model(site, sale.slot) == sale.model &&
            can_return_machine(site, sale.player, sale.slot)) return;
        if (!current && sale.state != ReturnState::requested) {
            // A guest can see the removal broadcast before the targeted reply.
            if (native_machines::station_dispatch_active(site)) return;
            const auto deployed = deployed_units(site, sale.model);
            if (sale.state == ReturnState::confirmed && deployed && *deployed + 1 == sale.deployed &&
                vehicle_sale_cents(sale.price, vehicle_resale_percentage(site)) == sale.cents) {
                auto confirmed = std::move(*session->sale);
                session->sale.reset();
                const auto status = sell_equipment(site, confirmed.model, confirmed.price);
                if (status == EquipmentSaleResult::sold) {
                    session->placements.erase(confirmed.slot);
                    if (api.Toast) api.Toast("Vehicle returned and sold.");
                    return;
                }
            }
        }
    }
    session->sale.reset();
    if (api.Toast) api.Toast("Sale cancelled. Check the vehicle in the Forward Station.");
}

extern "C" __declspec(dllexport) int32_t PVGetCashGroup(uintptr_t site, char* id, size_t capacity) {
    if (!framework::release_features::linked_maps || !ready || !site || !id || capacity < 33) return 0;
    try {
        const auto map = pricing_site::local_map(pricing_site::native_filename(site), pricing_site::local_root());
        std::vector<std::string> warnings;
        const auto pricing = read_map_pricing(map_pricing_path(map), warnings);
        if (!pricing.editable || !pricing.map_only_ownership || !valid_ownership_group(pricing.ownership_group)) return 0;
        std::memcpy(id, pricing.ownership_group.c_str(), pricing.ownership_group.size() + 1);
        return 1;
    } catch (const std::exception&) {
        return 0;
    }
}

extern "C" __declspec(dllexport) int32_t PVGetLinkedRun(uintptr_t site, char* id, size_t capacity) {
    if (!framework::release_features::linked_maps || !ready || !session || session->site != site || session->restore_failed || !session->run ||
        session->run->group != session->group || !id || capacity <= session->run->id.size()) return 0;
    std::memcpy(id, session->run->id.c_str(), session->run->id.size() + 1);
    return 1;
}

extern "C" __declspec(dllexport) const SMProvider* SMGetProvider(const SMApi* runtime) {
    if (!save_ready || !runtime || runtime->version != SM_API_VERSION || runtime->size < sizeof(SMApiWithWallet) ||
        !runtime->context || !runtime->read || !runtime->commit || !runtime->generate_id) return nullptr;
    const auto* extended = reinterpret_cast<const SMApiWithWallet*>(runtime);
    if (!extended->site.launch.launch_info || !extended->site.fail_site || !extended->wallet_scope) return nullptr;
    report_fleet_failure = extended->site.fail_site;
    launch_api = &extended->site.launch;
    wallet_scope = extended->wallet_scope;
    save_api = runtime;
    return &fleet_provider.base;
}
