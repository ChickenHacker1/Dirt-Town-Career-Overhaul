#include <windows.h>
#include "modloader.h"
#include "station.hpp"
#include "shop.hpp"
#include "ownership.hpp"
#include "native_build.hpp"
#include "native_machines.hpp"
#include "vehicle_cleanup.hpp"
#include "framework/session_log.hpp"
#include <atomic>
#include <cstddef>
#include <cstring>
#include <string_view>

namespace {
using framework::LogLevel;
constexpr char mod_id[] = "paid_vehicles";
constexpr uint32_t visible_rva = 0x13B8C50;
constexpr uint8_t visible_prologue[]{0x41,0x55,0x41,0x54,0x55,0x57,0x56,0x53,0x48,0x83,0xec,0x28,0x4c,0x8b,0x29};
constexpr uint32_t order_rva = 0xD7A820;
constexpr uint32_t dispatch_rva = 0x13753F0;

struct Key {
    const char* name;
    size_t length;
};

struct VisibilityKey {
    size_t length;
    const char* name;
};

struct NativeOrder {
    Key item;
    uint8_t item_storage[16];
    Key option;
    uint8_t option_storage[16];
    uint32_t order_flags;
    uint8_t station_flags;
    uint8_t padding[3];
    int32_t target_slot;
    uint8_t new_copy;
};

static_assert(offsetof(NativeOrder, option) == 0x20);
static_assert(offsetof(NativeOrder, order_flags) == 0x40);
static_assert(offsetof(NativeOrder, station_flags) == 0x44);
static_assert(offsetof(NativeOrder, target_slot) == 0x48 && sizeof(NativeOrder) == 0x50);

using Visibility = bool (*)(const VisibilityKey*);
using Order = void (*)(uintptr_t, const NativeOrder*);
using Dispatch = int (*)(uintptr_t, uintptr_t, uintptr_t, uint8_t);
const MLApi* loader;
ReadStationCatalog read_catalog;
Visibility native_visibility;
void* original_visibility[2];
void* original_order;
using SendBack = bool (*)(uintptr_t, uint32_t, int32_t, bool);
void* original_send_back[3];
using Discovery = void (*)(uintptr_t, const Key*, bool, int32_t);
void* original_discovery[2];
thread_local uintptr_t dispatch_site;
void* original_dispatch;
using BuildRows = void (*)(uintptr_t, uintptr_t);
void* original_build_rows;
char preview_fleet[2048];
std::atomic<bool> enabled{false};

bool preview_owns(const Key& key) {
    const std::string_view id(key.name, key.length);
    std::string_view rows(preview_fleet);
    while (!rows.empty()) {
        auto split = rows.find(',');
        auto row = rows.substr(0, split);
        const auto first = row.find_first_not_of(" \t");
        if (first != row.npos && row.substr(first, row.find_last_not_of(" \t") - first + 1) == id)
            return true;
        if (split == rows.npos) break;
        rows.remove_prefix(split + 1);
    }
    return false;
}

bool dispatch_locked(uintptr_t site, const Key& key, EquipmentKind only = EquipmentKind::none) {
    if (!enabled || !site || !key.name || !key.length || key.length > framework::station_item_id_limit) return false;
    if (native_build::online(site) && !multiplayer_station(site)) return false; // offline preview
    const std::string_view id(key.name, key.length);
    const auto kind = station_equipment_kind(id);
    if (kind == EquipmentKind::none || (only != EquipmentKind::none && kind != only)) return false;
    if (ownership_active(site)) return !owns_vehicle(site, id);
    if (multiplayer_station(site)) return true; // Wait for the local profile, never use the preview fleet.
    return kind == EquipmentKind::vehicle && !preview_owns(key);
}

template<int index>
bool visible_row(const VisibilityKey* key) {
    return !dispatch_locked(dispatch_site, {key->name, key->length}) &&
           reinterpret_cast<Visibility>(original_visibility[index])(key);
}

int draw_dispatch(uintptr_t ui, uintptr_t site, uintptr_t board, uint8_t mode) {
    auto previous = dispatch_site;
    dispatch_site = site;
    begin_vehicle_shop(ui, site, board);
    const int result = end_vehicle_shop(reinterpret_cast<Dispatch>(original_dispatch)(ui, site, board, mode));
    dispatch_site = previous;
    return result;
}

// Dirt Town rebuilds this temporary list before drawing both station panels.
// Change the display classification only. Leave simulation ownership intact.
struct StationMachineRow {
    uint32_t slot;
    uint32_t padding;
    Key model;
    uint8_t storage[16];
    uint8_t owner;
    uint8_t reserved[3];
    uint32_t player;
    uint8_t details[0x90];
};
static_assert(offsetof(StationMachineRow, owner) == 0x28 &&
              offsetof(StationMachineRow, player) == 0x2C && sizeof(StationMachineRow) == 0xC0);

void build_station_rows(uintptr_t site, uintptr_t board) {
    reinterpret_cast<BuildRows>(original_build_rows)(site, board);
    if (!enabled || !board || !ownership_active(site)) return;
    const auto rows = *reinterpret_cast<StationMachineRow* const*>(board + 0x278);
    const auto count = *reinterpret_cast<const size_t*>(board + 0x280);
    if (!rows || count > 4096) return;
    for (size_t i = 0; i < count; ++i) {
        auto& row = rows[i];
        if (native_machines::loadout_machine(site, row.slot)) {
            row.owner = 3; // Site equipment, even if the host is simulating it.
            row.player = UINT32_MAX;
            continue;
        }
        if (row.owner != 3 || !row.model.name || row.model.length > framework::station_item_id_limit ||
            !claimed_placement(site, row.slot, {row.model.name, row.model.length})) continue;
        row.owner = 0;
        row.player = native_machines::local_player(site);
    }
}

// Dirt Town also publishes "found" classes when driving a machine. A
// vehicle discovery must not unlock it in another player's native profile.
// Keep authored starter grants and the separate native Shop purchase path.
template<size_t index>
void station_discovery(uintptr_t site, const Key* key, bool announce, int32_t player) {
    if (ownership_enabled() && key && key->name && key->length <= framework::station_item_id_limit &&
        station_equipment_kind({key->name, key->length}) == EquipmentKind::vehicle) return;
    reinterpret_cast<Discovery>(original_discovery[index])(site, key, announce, player);
}

// The native network handler can process a send-back directly, including
// after a consent timeout. Check the original requester again at execution.
template<size_t index>
bool owner_send_back(uintptr_t site, uint32_t requester, int32_t slot, bool approved) {
    if (multiplayer_station(site) &&
        (slot < 0 || !can_return_machine(site, requester, static_cast<uint32_t>(slot)))) return false;
    return reinterpret_cast<SendBack>(original_send_back[index])(site, requester, slot, approved);
}

void authorize_station_order(uintptr_t site, const NativeOrder* request) {
    const bool paid = ownership_active(site);
    if (multiplayer_station(site) && !paid) {
        if (loader->Toast) loader->Toast("Your equipment profile is unavailable.");
        return;
    }
    // Only the Vehicles panel sets new_copy. Respawn and Despawn carry
    // an existing machine slot and must remain usable even for surplus units.
    if (paid && request->target_slot >= 0 && !request->new_copy) {
        if (!native_machines::roster(site).at(request->target_slot)) {
            if (loader->Toast) loader->Toast("That machine is no longer on site.");
            return;
        }
        if (native_machines::loadout_machine(site, request->target_slot)) {
            if (loader->Toast) loader->Toast("This equipment belongs to the site's ore load-out.");
            return;
        }
        if (!(request->order_flags & 0xff) && multiplayer_station(site) &&
            !can_return_machine(site, native_machines::local_player(site), request->target_slot)) {
            if (loader->Toast) loader->Toast("Only the owner can despawn this machine.");
            return;
        }
        if (!(request->order_flags & 0xff) && multiplayer_station(site))
            observe_sale_return(site, request->target_slot);
        reinterpret_cast<Order>(original_order)(site, request);
        return;
    }
    if (paid && request->item.name && request->item.length && request->item.length <= framework::station_item_id_limit) {
        const std::string_view id(request->item.name, request->item.length);
        if (station_equipment_kind(id) == EquipmentKind::vehicle && (request->order_flags & 0xff)) {
            const auto deployed = deployed_units(site, id);
            if (!deployed || *deployed >= owned_units(site, id) || native_machines::station_dispatch_active(site)) {
                if (loader->Toast) loader->Toast(!deployed ? "Vehicle roster unavailable." :
                    native_machines::station_dispatch_active(site) ? "Wait for the current delivery." :
                    "No spare vehicle. Return one or buy another in the Shop.");
                return;
            }
        }
    }
    const Key* locked = nullptr;
    if (dispatch_locked(site, request->item)) {
        locked = &request->item;
    } else if (paid && dispatch_locked(site, request->option)) {
        const auto& item = request->item;
        const auto& option = request->option;
        if (item.name && item.length && item.length <= framework::station_item_id_limit &&
            station_equipment_kind({item.name, item.length}) == EquipmentKind::vehicle &&
            station_equipment_kind({option.name, option.length}) == EquipmentKind::attachment) {
            // The native order processor skips fitting when its option key is empty.
            auto without_attachment = *request;
            without_attachment.option = {"", 0};
            reinterpret_cast<Order>(original_order)(site, &without_attachment);
            if (loader->Toast) loader->Toast("Vehicle ordered without the attachment. Buy it in the Shop to fit it.");
            return;
        }
        locked = &option;
    }
    if (locked) {
        framework::log(LogLevel::info, "station", "Blocked order for %.*s (%s)",
                       static_cast<int>(locked->length), locked->name, paid ? "unowned" : "preview");
        if (loader->Toast) loader->Toast(paid ? "Buy this equipment in the Shop first."
                                             : "Paid Vehicles preview: this vehicle is outside the test fleet.");
        return;
    }
    reinterpret_cast<Order>(original_order)(site, request);
}
}  // namespace

// The Shop and Vehicles panels have no native Despawn button. Submit the
// same return order as On Site (0x1361833..0x136187D). The order handler
// copies both strings and checks the slot owner before forwarding the order.
bool submit_sale_return(uintptr_t site, const EquipmentOffer& offer, const SaleQuote& quote) {
    if (!site || dispatch_site != site || !original_order || !multiplayer_station(site) ||
        !request_vehicle_sale(site, offer, quote, UINT32_MAX)) return false;
    const NativeOrder back{{offer.id.c_str(), offer.id.size()}, {}, {"", 0}, {},
                           0x01000000u, 1, {}, static_cast<int32_t>(quote.vehicle_slot), 0};
    authorize_station_order(site, &back);
    return true;
}

EquipmentKind station_equipment_kind(std::string_view id) {
    if (!read_catalog || id.empty()) return EquipmentKind::none;
    StationCatalog span{};
    read_catalog(&span);
    if (!span.rows || span.count > 4096) return EquipmentKind::none;
    for (size_t i = 0; i < span.count; ++i) {
        const auto& row = span.rows[i];
        if (row.name && id == row.name) return station_row_kind(row.kind);
    }
    return EquipmentKind::none;
}

bool station_equipment_dispatchable(std::string_view id) {
    if (!native_visibility || !framework::valid_station_item_id(id)) return false;
    // Use the stock eligibility check before the Paid Vehicles ownership filter.
    const VisibilityKey key{id.size(), id.data()};
    return native_visibility(&key);
}

bool station_hides_placed_vehicle(uintptr_t site, std::string_view id) {
    return ownership_active(site) && framework::valid_station_item_id(id) &&
           dispatch_locked(site, {id.data(), id.size()}, EquipmentKind::vehicle);
}

void initialize_station_preview(const MLApi& api, bool ownership_save_ready) {
    if (!native_build::supported(api)) {
        framework::log(LogLevel::warning, "station", "Forward Station integration unavailable on this game build");
        return;
    }
    if (std::memcmp(api.game + visible_rva, visible_prologue, sizeof visible_prologue) != 0) {
        framework::log(LogLevel::error, "station", "Forward Station dispatch eligibility signature changed");
        return;
    }
    native_visibility = reinterpret_cast<Visibility>(api.game + visible_rva);
    char setting[16]{};
    api.Setting(mod_id, "vehicle ownership", setting, sizeof(setting));
    const bool own = std::strcmp(setting, "off") != 0;
    setting[0] = '\0';
    api.Setting(mod_id, "station preview", setting, sizeof(setting));
    const bool preview = !own && std::strcmp(setting, "on") == 0;
    setting[0] = '\0';
    api.Setting(mod_id, "vehicles shop", setting, sizeof(setting));
    const bool shop = std::strcmp(setting, "off") != 0;
    framework::log(LogLevel::info, "station", "Settings ownership=%s shop=%s preview=%s",
                   own ? "on" : "off", shop ? "on" : "off", preview ? "on" : "off");
    if (!preview && !shop) return;
    read_catalog = framework::station_catalog_reader(api.game);
    if (!read_catalog) {
        framework::log(LogLevel::error, "station", "Forward Station catalog entry point changed");
        return;
    }
    loader = &api;
    if (!api.HookCall(mod_id, 0x97DF84, dispatch_rva, reinterpret_cast<void*>(&draw_dispatch), &original_dispatch)) {
        framework::log(LogLevel::error, "station", "Forward Station dispatch hook rejected");
        return;
    }
    bool shop_ready = false;
    if (shop) {
        if (const auto stock_count = framework::station_stock_count(api.game)) {
            shop_ready = initialize_vehicle_shop(api, read_catalog, stock_count);
        } else {
            framework::log(LogLevel::error, "shop", "Stock catalog layout changed");
        }
    }
    const bool paid = own && shop_ready && ownership_save_ready;
    if (!preview && !paid) return;
    if (preview) api.Setting(mod_id, "preview vehicle rows", preview_fleet, sizeof(preview_fleet));
    enabled = (!paid || api.HookCall(mod_id, 0x137540B, 0x1355BC0, reinterpret_cast<void*>(&build_station_rows), &original_build_rows)) &&
              api.HookCall(mod_id, 0x136DA80, visible_rva, reinterpret_cast<void*>(&visible_row<0>), &original_visibility[0]) &&
              api.HookCall(mod_id, 0x136DC91, visible_rva, reinterpret_cast<void*>(&visible_row<1>), &original_visibility[1]) &&
              api.HookCall(mod_id, 0x97DFE2, order_rva, reinterpret_cast<void*>(&authorize_station_order), &original_order);
    if (enabled && paid) {
        const bool protected_orders =
            api.HookCall(mod_id, 0xD741E1, 0xD54D70, reinterpret_cast<void*>(&station_discovery<0>), &original_discovery[0]) &&
            api.HookCall(mod_id, 0xC26124, 0xD54D70, reinterpret_cast<void*>(&station_discovery<1>), &original_discovery[1]) &&
            api.HookCall(mod_id, 0xC266C4, 0x10BE590, reinterpret_cast<void*>(&owner_send_back<0>), &original_send_back[0]) &&
            api.HookCall(mod_id, 0x10BECAB, 0x10BE590, reinterpret_cast<void*>(&owner_send_back<1>), &original_send_back[1]) &&
            api.HookCall(mod_id, 0x10BF8CA, 0x10BE590, reinterpret_cast<void*>(&owner_send_back<2>), &original_send_back[2]);
        if (!protected_orders) {
            framework::log(LogLevel::error, "station", "A native discovery or multiplayer return hook was rejected");
            enabled = false;
            return;
        }
        enable_ownership(api);
        framework::log(LogLevel::info, "ownership", "Personal equipment ownership enabled for single-player and multiplayer");
        if (!initialize_vehicle_cleanup(api))
            framework::log(LogLevel::error, "startup", "Debug vehicle cleanup bindings unavailable");
    } else if (enabled) {
        framework::log(LogLevel::info, "station", "Station preview enabled for single-player. Test fleet: %s", preview_fleet);
    } else {
        framework::log(LogLevel::error, "ownership", "Station ownership filter unavailable: a required hook was rejected");
    }
}
