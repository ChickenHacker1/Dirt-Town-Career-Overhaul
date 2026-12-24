#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include "vehicle_cleanup.hpp"
#include "shop_catalog.hpp"

struct MLApi;
struct Catalog;
struct PriceTuning;

enum class PurchaseResult {
    bought, owned, insufficient_funds, unavailable
};

enum class EquipmentSaleResult {
    ready, sold, unowned, changed, tool_blocked, despawn_blocked, return_required, excess, select_copy, station_busy,
    checkpoint_required, unavailable
};

constexpr int64_t vehicle_sale_cents(int price, int percentage) {
    return static_cast<int64_t>(price) * percentage;
}
constexpr double vehicle_sale_value(int price, int percentage) {
    return vehicle_sale_cents(price, percentage) / 100.0;
}
constexpr bool can_afford_vehicle(double balance, int price) {
    return price >= 0 && (price == 0 || balance >= price);
}

bool initialize_ownership(const MLApi& api);
void initialize_vehicle_market(const MLApi& api, const Catalog& (*prices)(uintptr_t));
void enable_ownership(const MLApi& api);
void set_sale_polling(bool available);
bool ownership_enabled();
bool vehicle_save_settings_available();
const PriceTuning* saved_price_tuning(uintptr_t site);
uint64_t gameplay_session_token(uintptr_t site);
bool vehicle_sale_pending(uintptr_t site);
bool ownership_active(uintptr_t site);
bool fleet_needs_checkpoint(uintptr_t site);
inline constexpr unsigned max_vehicle_units = 20;
unsigned owned_units(uintptr_t site, std::string_view catalog_id);
std::optional<unsigned> deployed_units(uintptr_t site, std::string_view catalog_id);
bool multiplayer_station(uintptr_t site);
bool can_return_machine(uintptr_t site, uint32_t player, uint32_t slot);
bool claimed_placement(uintptr_t site, uint32_t slot, std::string_view catalog_id);
bool owns_vehicle(uintptr_t site, std::string_view catalog_id);
void track_linked_vehicles(uintptr_t site) noexcept;
bool stale_linked_vehicle(uintptr_t site, size_t slot);
bool set_vehicle_owned(uintptr_t site, std::string_view catalog_id, bool owned);
std::optional<double> vehicle_balance(uintptr_t site);
int vehicle_resale_percentage(uintptr_t site);
PurchaseResult buy_vehicle(uintptr_t site, std::string_view catalog_id, int price);
std::string_view deployed_equipment_model(uintptr_t site, size_t slot);
struct SaleTool {
    std::string id;
    uint32_t slot;
    uintptr_t machine;
    ToolRemoval removal;
    int price;
    bool operator==(const SaleTool& other) const {
        return id == other.id && slot == other.slot && machine == other.machine &&
               removal == other.removal && price == other.price;
    }
};
struct SaleQuote {
    EquipmentSaleResult status = EquipmentSaleResult::unavailable;
    uint32_t vehicle_slot = UINT32_MAX;
    uintptr_t vehicle = 0;
    bool network_return = false;
    int64_t cents = 0;
    std::vector<SaleTool> tools;
    bool operator==(const SaleQuote& other) const {
        return status == other.status && network_return == other.network_return && vehicle_slot == other.vehicle_slot && vehicle == other.vehicle &&
               cents == other.cents && tools == other.tools;
    }
};
bool request_vehicle_sale(uintptr_t site, const EquipmentOffer& offer, const SaleQuote& expected, uint32_t selected);
void observe_sale_return(uintptr_t site, uint32_t slot);
void poll_vehicle_sale(uintptr_t site, const MLApi& api);
SaleQuote equipment_sale_quote(uintptr_t site, std::string_view id, int price, uint32_t slot,
                               const std::vector<EquipmentOffer>& offers);
EquipmentSaleResult sell_equipment(uintptr_t site, std::string_view id, int price, uint32_t slot = UINT32_MAX,
                                   const std::vector<EquipmentOffer>& offers = {}, const SaleQuote* expected = nullptr);
