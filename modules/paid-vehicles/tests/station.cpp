#include <array>
#include <cassert>
#include <set>
#include "../station.cpp"
using native_build::online_offset;

namespace {
const StationRow station_rows[] {
    {"mod_excavator", "Mod excavator", 0, 0x100},
    {"hooklift", "Hooklift truck", 0, 0x100},
    {"dozer", "Crawler dozer", 0, 0x100},
    {"large_loader", "Large wheel loader", 0, 0x100},
    {"large_bucket", "Large bucket", 0, 0x101},
    {"bucket", "Loader bucket", 0, 0x101},
    {"tiltrotator", "Tiltrotator", 0, 0x001},
    {"trailer", "Tipping trailer", 0, 0x102},
    {"forward_station", "Forward Station", 0, 0x002},
    {"pipe", "Pipe", 0, 0x103},
};
std::set<std::string_view> purchased;
bool paid = true;
unsigned copies = 1;
std::optional<unsigned> out = 0;
int fulfilled;
int denied;
int ordered_bare;
std::string_view submitted_option;
constexpr uint32_t fixture_order_flags = 0x01000001;
constexpr uint8_t fixture_station_flags = 1;

void* test_catalog(StationCatalog* result) {
    *result = {station_rows, std::size(station_rows)};
    return result;
}

bool can_dispatch(std::string_view item) {
    const VisibilityKey key{item.size(), item.data()};
    return visible_row<0>(&key) && visible_row<1>(&key);
}

bool can_order(std::string_view item, std::string_view option = {}, int32_t target = -1) {
    const NativeOrder request{{item.data(), item.size()}, {}, {option.data(), option.size()}, {},
                             fixture_order_flags, fixture_station_flags, {}, target, static_cast<uint8_t>(target < 0)};
    const int previous_fulfilled = fulfilled;
    const int previous_denied = denied;
    authorize_station_order(dispatch_site, &request);
    assert(fulfilled - previous_fulfilled + denied - previous_denied == 1);
    return fulfilled > previous_fulfilled;
}
} // namespace

bool ownership_active(uintptr_t site) {
    return paid && site;
}
bool multiplayer_station(uintptr_t site) { return native_build::online(site); }
bool can_return_machine(uintptr_t, uint32_t player, uint32_t slot) { return player == slot; }
bool owns_vehicle(uintptr_t, std::string_view id) { return purchased.count(id) != 0; }
unsigned owned_units(uintptr_t site, std::string_view id) { return owns_vehicle(site, id) ? copies : 0; }
std::optional<unsigned> deployed_units(uintptr_t, std::string_view) { return out; }
bool claimed_placement(uintptr_t site, uint32_t slot, std::string_view id) { return !native_build::guest(site) && slot == 2 && id == "dozer"; }
bool initialize_ownership(const MLApi&) { return true; }
bool ownership_enabled() { return paid; }
void enable_ownership(const MLApi&) {}
static unsigned observed_returns;
bool request_vehicle_sale(uintptr_t site, const EquipmentOffer& offer, const SaleQuote& quote, uint32_t selection) {
    assert(selection == UINT32_MAX && quote.network_return && offer.id == "mod_excavator");
    return can_return_machine(site, native_machines::local_player(site), quote.vehicle_slot);
}
void observe_sale_return(uintptr_t, uint32_t slot) {
    assert(!slot);
    ++observed_returns;
}
void begin_vehicle_shop(uintptr_t, uintptr_t, uintptr_t) {}
int end_vehicle_shop(int result) { return result; }
bool initialize_vehicle_shop(const MLApi&, ReadStationCatalog, size_t) { return true; }
bool initialize_vehicle_cleanup(const MLApi&) { return true; }

int main() {
    std::array<uint8_t, online_offset + 1> site{};
    MLApi api{};
    api.Toast = [](const char* message) {
        if (std::string_view(message).find("without the attachment") == std::string_view::npos) ++denied;
        else ++ordered_bare;
    };
    loader = &api;
    read_catalog = &test_catalog;
    enabled = true;
    dispatch_site = reinterpret_cast<uintptr_t>(site.data());
    const uintptr_t machines[]{1, 2, 3, 4};
    const native_machines::Slots roster{reinterpret_cast<uintptr_t>(machines), std::size(machines)};
    std::memcpy(site.data() + native_machines::world_machines_offset, &roster, sizeof roster);
    const uint64_t idle = UINT64_MAX;
    std::memcpy(site.data() + native_machines::dispatch_targets_offset, &idle, sizeof idle);
    original_build_rows = reinterpret_cast<void*>(+[](uintptr_t, uintptr_t) {});
    StationMachineRow rows[4]{};
    for (uint32_t i = 0; i < 4; ++i) {
        rows[i].slot = i;
        rows[i].model = {"dozer", 5};
        rows[i].owner = i == 0 ? 0 : 3;
        rows[i].player = UINT32_MAX;
    }
    struct Board { uint8_t other[0x278]; StationMachineRow* data; size_t count; } board{{}, rows, 4};
    site[online_offset] = 1;
    build_station_rows(dispatch_site, reinterpret_cast<uintptr_t>(&board));
    assert(rows[2].owner == 3);
    site[online_offset] = 0;
    build_station_rows(dispatch_site, reinterpret_cast<uintptr_t>(&board));
    assert(!rows[0].owner && rows[1].owner == 3 && !rows[2].owner && rows[3].owner == 3 && rows[2].player == 0);
    original_visibility[0] = original_visibility[1] =
        reinterpret_cast<void*>(static_cast<Visibility>([](const VisibilityKey*) { return true; }));
    original_order = reinterpret_cast<void*>(static_cast<Order>([](uintptr_t, const NativeOrder* order) {
        assert(order->new_copy == (order->target_slot < 0));
        assert((order->order_flags | 1u) == fixture_order_flags && order->station_flags == fixture_station_flags);
        const auto& option = order->option;
        submitted_option = option.length ? std::string_view(option.name, option.length) : std::string_view{};
        ++fulfilled;
    }));

    for (const auto* id : {"dozer", "bucket", "tiltrotator", "trailer"}) {
        assert(!can_dispatch(id) && !can_order(id));
    }
    assert(station_hides_placed_vehicle(dispatch_site, "dozer"));
    for (const auto* id : {"bucket", "trailer", "forward_station", "pipe", "unknown"})
        assert(!station_hides_placed_vehicle(dispatch_site, id));
    assert(can_dispatch("forward_station") && can_dispatch("pipe"));
    assert(can_order("forward_station") && can_order("pipe"));

    purchased.insert("dozer");
    assert(can_dispatch("dozer") && can_order("dozer"));
    out = 1;
    assert(!can_order("dozer") && can_order("dozer", {}, 2));
    assert(!can_order("dozer", {}, 4));
    copies = 2;
    assert(can_order("dozer"));
    site[native_machines::order_pending_offset] = 1;
    assert(!can_order("dozer"));
    site[native_machines::order_pending_offset] = 0;
    out = 3;
    assert(!can_order("dozer") && can_order("dozer", {}, 2));
    out.reset();
    assert(!can_order("dozer"));
    out = 0;
    copies = 1;
    assert(!station_hides_placed_vehicle(dispatch_site, "dozer"));
    assert(!can_order("dozer", "trailer"));
    assert(!can_order("large_loader", "large_bucket") && !ordered_bare);
    purchased.insert("large_loader");
    assert(can_dispatch("large_loader"));
    assert(!can_order("large_bucket"));
    assert(can_order("large_loader", "large_bucket") && submitted_option.empty() && ordered_bare == 1);
    assert(!purchased.count("large_bucket"));
    purchased.insert("large_bucket");
    assert(can_order("large_loader", "large_bucket") && submitted_option == "large_bucket" && ordered_bare == 1);
    for (const auto* id : {"bucket", "tiltrotator", "trailer"}) {
        purchased.insert(id);
        assert(can_dispatch(id) && can_order(id) && can_order("dozer", id) && submitted_option == id);
    }

    purchased.clear();
    site[online_offset] = 1;
    for (uint8_t host : {0, 1}) {
        site[native_build::host_offset] = host;
        for (auto id : {"dozer", "bucket", "trailer", "mod_excavator"})
            assert(!can_dispatch(id) && !can_order(id));
        purchased.insert("mod_excavator");
        assert(can_dispatch("mod_excavator") && can_order("mod_excavator"));
        out = 1;
        assert(!can_order("mod_excavator"));
        out = 0;
        purchased.clear();
    }
    // A native load-out row overrides both a local owner and a stale placement.
    std::array<uint8_t, native_machines::loadout_stride> service{};
    const int tipper = 2;
    std::memcpy(service.data() + native_machines::loadout_tipper_offset, &tipper, sizeof tipper);
    const native_machines::Slots loadout{reinterpret_cast<uintptr_t>(service.data()), 1};
    std::memcpy(site.data() + native_machines::loadout_rows_offset, &loadout, sizeof loadout);
    const size_t feeder = 1;
    site[native_machines::loadout_active_offset] = 1;
    std::memcpy(site.data() + native_machines::loadout_feeder_offset, &feeder, sizeof feeder);
    rows[1].model = {"feeder", 6};
    rows[1].owner = 0;
    rows[1].player = 0;
    build_station_rows(dispatch_site, reinterpret_cast<uintptr_t>(&board));
    assert(rows[0].owner == 3 && rows[0].player == UINT32_MAX && rows[2].owner == 3);
    assert(rows[1].owner == 3 && rows[1].player == UINT32_MAX && !can_order("feeder", {}, 1));
    assert(!can_order("dozer", {}, 0) && !can_order("dozer", {}, 2));
    site[native_machines::loadout_active_offset] = 0;
    std::memset(site.data() + native_machines::loadout_rows_offset, 0, sizeof loadout);
    // A native class or an ore truck alone must not make a depot card visible.
    assert(!can_dispatch("hooklift") && !can_order("hooklift"));
    purchased.insert("hooklift");
    assert(can_dispatch("hooklift") && can_order("hooklift"));
    purchased.clear();
    const Key vehicle{"mod_excavator", 13}, tool{"bucket", 6};
    static unsigned discoveries = 0;
    for (auto& fn : original_discovery)
        fn = reinterpret_cast<void*>(+[](uintptr_t, const Key*, bool, int32_t) { ++discoveries; });
    station_discovery<0>(dispatch_site, &vehicle, true, 0);
    station_discovery<1>(dispatch_site, &vehicle, true, 1);
    assert(!discoveries);
    station_discovery<0>(dispatch_site, &tool, true, 0);
    assert(discoveries == 1);
    const EquipmentOffer modded{"mod_excavator", "Excavator", "mod", 1200, EquipmentKind::vehicle};
    SaleQuote quote;
    quote.network_return = true;
    quote.vehicle_slot = 1;
    assert(!submit_sale_return(dispatch_site, modded, quote) && !observed_returns);
    quote.vehicle_slot = 0;
    const auto normal_order = original_order;
    original_order = reinterpret_cast<void*>(+[](uintptr_t site, const NativeOrder* request) {
        assert(site == dispatch_site && !request->new_copy && request->target_slot == 0);
        assert(request->order_flags == (fixture_order_flags & ~1u) && request->station_flags == fixture_station_flags);
        assert(std::string_view(request->item.name, request->item.length) == "mod_excavator");
        assert(!request->option.length && request->option.name && !*request->option.name);
        assert(observed_returns == 1);
        ++fulfilled;
    });
    const auto initial = fulfilled;
    assert(submit_sale_return(dispatch_site, modded, quote) && fulfilled == initial + 1);
    original_order = normal_order;
    NativeOrder back{{"dozer", 5}, {}, {}, {}, fixture_order_flags & ~1u, fixture_station_flags, {}, 1, 0};
    const int before = fulfilled;
    authorize_station_order(dispatch_site, &back);
    assert(fulfilled == before);
    back.target_slot = 0;
    authorize_station_order(dispatch_site, &back);
    assert(fulfilled == before + 1);
    for (auto& fn : original_send_back)
        fn = reinterpret_cast<void*>(+[](uintptr_t, uint32_t, int32_t, bool) { ++fulfilled; return true; });
    assert(!owner_send_back<0>(dispatch_site, 1, 0, false));
    assert(!owner_send_back<1>(dispatch_site, 1, 0, true));
    assert(!owner_send_back<2>(dispatch_site, 0, 1, false));
    assert(!owner_send_back<0>(dispatch_site, 0, -1, false));
    assert(owner_send_back<0>(dispatch_site, 1, 1, false) && fulfilled == before + 2);
    paid = false;
    assert(!can_dispatch("dozer") && !can_order("dozer"));
    paid = true;
    site[online_offset] = 0;
    paid = false;
    assert(!can_dispatch("dozer") && can_dispatch("bucket") && can_dispatch("trailer"));
    assert(!station_hides_placed_vehicle(dispatch_site, "dozer"));
}
