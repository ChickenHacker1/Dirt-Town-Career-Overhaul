#include <cassert>
#include <cstdio>
#include <fstream>
#include <map>
#include <set>
#include <thread>
#include "../ownership.cpp"
#include "../ownership_api.cpp"
#include "../vehicle_entry.cpp"

namespace {
using Rows = std::set<std::string>;
std::map<uintptr_t, Rows> saved_rows;
struct TestGroupNode {
    uintptr_t tree;
    uintptr_t padding[3]{};
    NativeString row{};
    std::string value;
};
static_assert(offsetof(TestGroupNode, row) == node_string_offset);
std::map<uintptr_t, std::vector<std::unique_ptr<TestGroupNode>>> group_rows;
bool block_insert;
std::vector<std::string> stock_applied;
std::vector<std::string> stock_collected;
bool stock_collect_ok = true;

bool paid_record(std::string_view row) {
    return row.substr(0,namespace_prefix.size())==namespace_prefix;
}

bool is_profile_record(std::string_view key) {
    return key.substr(0, profile_prefix.size()) == profile_prefix ||
           key.substr(0, group_prefix.size()) == group_prefix ||
           key.substr(0, deployment_prefix.size()) == deployment_prefix ||
           key.substr(0, sale_prefix.size()) == sale_prefix;
}

uintptr_t find_for_test(uintptr_t set, const char* text, size_t size) {
    const std::string_view key(text, size);
    if (is_profile_record(key)) {
        for (const auto& node : group_rows[set])
            if (node->value == key) return reinterpret_cast<uintptr_t>(node.get());
        return set + tree_header_offset;
    }
    const auto& rows = saved_rows[set];
    const auto found = rows.find(std::string(text, size));
    return found == rows.end() ? set + tree_header_offset : reinterpret_cast<uintptr_t>(&*found);
}

void update_test_tree(uintptr_t set) {
    const auto& nodes = group_rows[set];
    *reinterpret_cast<uintptr_t*>(set + tree_first_offset) = nodes.empty() ? 0 : reinterpret_cast<uintptr_t>(nodes.front().get());
    *reinterpret_cast<uintptr_t*>(set + tree_last_offset) = nodes.empty() ? 0 : reinterpret_cast<uintptr_t>(nodes.back().get());
}

void insert_for_test(uintptr_t set, const NativeString* key) {
    if (block_insert) return;
    const std::string_view value(key->data, key->size);
    if (!is_profile_record(value)) {
        saved_rows[set].emplace(value);
        return;
    }
    auto node = std::make_unique<TestGroupNode>();
    node->tree = set;
    node->value = value;
    node->row = {node->value.data(), node->value.size(), {}};
    auto& nodes = group_rows[set];
    const auto position = std::lower_bound(nodes.begin(), nodes.end(), value,
        [](const auto& existing, std::string_view key) { return existing->value < key; });
    assert(position == nodes.end() || (*position)->value != value);
    nodes.insert(position, std::move(node));
    ++*reinterpret_cast<size_t*>(set + tree_size_offset);
    update_test_tree(set);
}

uintptr_t test_group_neighbor(uintptr_t address, int direction) {
    const auto* node = reinterpret_cast<const TestGroupNode*>(address);
    const auto& others = group_rows[node->tree];
    const auto position = std::find_if(others.begin(), others.end(), [node](const auto& other) { return other.get() == node; });
    assert(position != others.end());
    return reinterpret_cast<uintptr_t>((position + direction)->get());
}

uintptr_t unlink_for_test(uintptr_t address, uintptr_t header) {
    const auto set = header - tree_header_offset;
    auto& nodes = group_rows[set];
    const auto found = std::find_if(nodes.begin(), nodes.end(), [address](const auto& node) {
        return reinterpret_cast<uintptr_t>(node.get()) == address;
    });
    assert(found != nodes.end());
    nodes.erase(found);
    update_test_tree(set);
    return reinterpret_cast<uintptr_t>(std::calloc(1, class_node_size));
}

void destroy_string_for_test(uintptr_t row) { delete[] reinterpret_cast<NativeString*>(row)->data; }
void delete_for_test(uintptr_t allocation, size_t) { std::free(reinterpret_cast<void*>(allocation)); }

// A per-site account stands in for a local player. copy_profile simulates reconnect.
struct TestAccount { std::string bytes; uint64_t revision{}; };
std::map<uintptr_t,TestAccount> accounts;
bool checkpoint_available = true;
uint32_t fixture_wallet = SM_PROFILE;
SMApi test_runtime() {
    SMApi api{};
    api.context = [](SMContext* out) -> int32_t {
        out->ready = 1;
        out->role = session->role;
        strcpy_s(out->session, session->manager_id.c_str());
        strcpy_s(out->checkpoint, checkpoint_available ? "fixture" : "");
        return SM_OK;
    };
    api.read = [](const char*,uint32_t scope,const char* key,SMVisitor visit,void* arg) -> int32_t {
        if (scope == SM_PLAYTHROUGH) return SM_MISSING; // Unit fixtures supply legacy terrain rows below.
        assert(scope == SM_PROFILE && !strcmp(key,"personal"));
        const auto& a = accounts[session->site];
        if (!a.revision) return SM_MISSING;
        const SMRecord r{mod_id,key,scope,fleet_version,a.revision,a.bytes.data(),uint32_t(a.bytes.size())};
        return visit(&r,arg);
    };
    api.generate_id = [](char* out) -> int32_t {
        strcpy_s(out,33,"00000000000000000000000000000001");
        return SM_OK;
    };
    api.commit = [](const SMTransaction* tx) -> int32_t {
        auto& a = accounts[session->site];
        const auto& r = tx->changes[0];
        assert(validate_fleet(&r,nullptr) == SM_OK);
        if (tx->effect_provider) {
            assert(tx->count==2 && validate_fleet(&tx->changes[1],nullptr)==SM_OK);
            assert(fleet_effect(tx->id,0,nullptr)==SM_OK);
            assert(fleet_effect(tx->id,1,nullptr)==SM_OK);
        }
        if (r.scope==SM_PLAYTHROUGH) return SM_OK;
        assert(r.revision == a.revision);
        a.bytes.assign(static_cast<const char*>(r.bytes),r.length);
        ++a.revision;
        return SM_OK;
    };
    return api;
}

std::string profile_record(const std::string& id, unsigned count) {
    return std::string(profile_prefix) + id + ":" + quantity_digits[count];
}

struct Site {
    std::vector<unsigned char> buffer = std::vector<unsigned char>(online_offset + 8);
    std::string filename;
    uintptr_t address() { return reinterpret_cast<uintptr_t>(buffer.data()); }
    uintptr_t set() { return address() + native_owned_offset; }
    ~Site() {
        accounts.erase(address());
        saved_rows.erase(set());
        group_rows.erase(set());
    }
    double& balance() { return *reinterpret_cast<double*>(address() + money_offset); }
    template<class T> T& at(uintptr_t offset) { return *reinterpret_cast<T*>(address() + offset); }
    void set_map(const std::filesystem::path& path) {
        filename = path.u8string();
        at<NativeString>(pricing_site::filename_offset) = {filename.c_str(), filename.size(), {}};
    }
};

void copy_profile(Site& from, Site& to) {
    accounts[to.address()] = accounts[from.address()];
    saved_rows[to.set()] = saved_rows[from.set()];
    group_rows[to.set()].clear();
    to.at<size_t>(native_owned_offset + tree_size_offset) = 0;
    update_test_tree(to.set());
    for (const auto& node : group_rows[from.set()]) insert_for_test(to.set(), &node->row);
}

constexpr uintptr_t fixture_spawned = 0x15850;
constexpr uintptr_t fixture_owners = 0x15868;
bool block_stale_removal;

struct FleetRoster {
    struct Model {
        native_machines::ModelId id;
        uint8_t rest[native_machines::placed_owned_offset - sizeof(id)]{};
        uint8_t starts_owned{};
    };
    static_assert(offsetof(Model, starts_owned) == native_machines::placed_owned_offset);
    Model cat{{"cat285xe", 8}}, dozer{{"dozer", 5}};
    std::array<uintptr_t, 4> placed{};
    std::array<uintptr_t, 4> models{reinterpret_cast<uintptr_t>(&cat), reinterpret_cast<uintptr_t>(&cat),
                                   reinterpret_cast<uintptr_t>(&cat), reinterpret_cast<uintptr_t>(&dozer)};
    uint8_t spawned[4]{1, 0, 1, 1};
    uint8_t owners[4]{0, 0, 1, 0};

    explicit FleetRoster(Site& site) {
        using namespace native_machines;
        site.at<uintptr_t>(world_machines_offset) = reinterpret_cast<uintptr_t>(placed.data());
        site.at<uintptr_t>(world_machines_count_offset) = placed.size();
        site.at<uintptr_t>(world_model_data_offset) = reinterpret_cast<uintptr_t>(models.data());
        site.at<uintptr_t>(world_model_data_count_offset) = models.size();
        site.at<const uint8_t*>(fixture_spawned) = spawned;
        site.at<const uint8_t*>(fixture_owners) = owners;
        site.at<uint64_t>(dispatch_targets_offset) = UINT64_MAX;
    }
};

void finish_ownership_profile() {
    const auto site = session->site;
    if (native_build::guest(site)) {
        *session = {};
        session->site = site;
        session->guest_profile = true;
        session->scope = "";
        session->starting_fleet_initialized = session->profile_fleet_initialized = true;
    }
    session->profile_loaded = true;
    if (session->native_launch && site) ownership_active(site);
}

void load_save(Site& site, const std::vector<std::string>& records, bool finish_profile = true) {
    Session restored;
    restored.site = site.address();
    restored.native_launch = session->native_launch;
    restored.fresh_settings = session->fresh_settings;
    restored.resumed = restored.starting_fleet_initialized = !restored.fresh_settings;
    if (restored.fresh_settings) {
        restored.save_settings = session->save_settings;
        restored.starting_equipment = session->starting_equipment;
    }
    stock_applied.clear();
    for (const auto& row : records) {
        if (!paid_record(row)) {
            stock_applied.push_back(row);
            saved_rows[site.set()].insert(row);
        } else if (!restored.fresh_settings && !is_profile_record(row) && !decode_fleet_row(restored,row)) {
            restored.restore_failed = true;
        }
    }
    *session = std::move(restored);
    if (finish_profile) finish_ownership_profile();
}

template<size_t index>
std::vector<std::string> save(Site& site, bool expect_success = true) {
    const bool guest = native_build::guest(site.address()) || session->guest_profile;
    assert(expect_success == (stock_collect_ok && (guest || !session->restore_failed)));
    if (!stock_collect_ok) return {};
    if (guest) return stock_collected;
    std::vector<std::string> result;
    for (const auto& row : stock_collected) if (!paid_record(row)) result.push_back(row);
    if (expect_success && session->site == site.address()) {
        const bool active=ownership_active(site.address());
        // Project isolated quantities back into the old unit-test fixtures.
        // The Save Manager integration suite exercises the real playthrough ledger.
        Session projection;
        projection.site=session->site;
        projection.placements_known=session->placements_known;
        projection.placements=session->placements;
        projection.save_settings=session->save_settings;
        projection.owned=session->owned;
        projection.deferred_linked_records=session->deferred_linked_records;
        if(session->inventory && !session->scope->empty()) projection.owned[*session->scope]=*session->inventory;
        write_fleet_rows(projection,active,[&](const auto& row){result.push_back(row);});
    }
    return result;
}

int world_transitions;
int denial_toasts;
int exit_calls;
int passenger_seat = -1;
size_t seated = SIZE_MAX;
bool refuse_native_driver;

void native_drive(uintptr_t site, size_t index) {
    if (refuse_native_driver) return;
    *reinterpret_cast<int32_t*>(site + entry::controlled_machine_offset) = static_cast<int32_t>(index);
    *reinterpret_cast<int32_t*>(site + entry::control_mode_offset) = 2;
    seated = index;
    ++world_transitions;
}

void native_board(uintptr_t, size_t index, int seat) {
    passenger_seat = seat;
    seated = index;
    ++world_transitions;
}

void native_timed(uintptr_t site) {
    const auto index = *reinterpret_cast<int32_t*>(site + entry::entry_target_offset);
    if (index >= 0) native_drive(site, static_cast<size_t>(index));
    else ++world_transitions;
}

void native_exit(uintptr_t site) {
    *reinterpret_cast<int32_t*>(site + entry::controlled_machine_offset) = -1;
    *reinterpret_cast<int32_t*>(site + entry::control_mode_offset) = 0;
    seated = SIZE_MAX;
    passenger_seat = -1;
    ++exit_calls;
}

void verify_default_delivery_equipment() {
    static Catalog catalog;
    catalog.entries = {
        {"tool_pack", "workshop_loader", "Loader", "test", "loader", 1, "workshop_bucket"},
        {"tool_pack", "empty_loader", "Empty loader", "test", "loader", 1, "none"},
        {"tool_pack", "ambiguous", "Loader", "test", "loader", 1, "workshop_bucket"},
        {"other_pack", "ambiguous", "Loader", "test", "loader", 1, "other_bucket"},
    };
    entry::equipment_catalog = +[](uintptr_t) -> const Catalog& { return catalog; };
    assert(entry::default_attachment(0, "large_loader") == "large_bucket");
    assert(entry::default_attachment(0, "excavator") == "excavator_bucket");
    assert(entry::default_attachment(0, "workshop_loader") == "workshop_bucket");
    assert(entry::default_attachment(0, "empty_loader").empty());
    assert(entry::default_attachment(0, "ambiguous").empty());
    assert(entry::default_attachment(0, "hauler").empty());
    assert(entry::default_attachment(0, "dozer").empty());
    entry::equipment_catalog = nullptr;
}

void verify_vehicle_entry(const PVOwnershipApi& ownership) {
    verify_default_delivery_equipment();
    Site world, other;
    const auto site = world.address();
    world.balance() = 10000;
    load_save(world, {});
    const auto initial_save = save<0>(world);
    const char* shared_instance_name = "Same display name";
    std::array<uintptr_t, 2> machine{0, reinterpret_cast<uintptr_t>(shared_instance_name)};
    constexpr std::array<entry::ModelId, 5> ids{{{"dozer", 5}, {"cat285xe", 8}, {"loaded_tractor", 14},
                                               {"unlisted_vehicle", 16}, {"bucket", 6}}};
    std::array<uintptr_t, ids.size()> objects{}, metadata{};
    for (size_t i = 0; i < ids.size(); ++i) {
        objects[i] = reinterpret_cast<uintptr_t>(machine.data());
        metadata[i] = reinterpret_cast<uintptr_t>(&ids[i]);
    }
    world.at<uintptr_t>(entry::world_machines_offset) = reinterpret_cast<uintptr_t>(objects.data());
    world.at<uintptr_t>(entry::world_machines_count_offset) = objects.size();
    world.at<uintptr_t>(entry::world_model_data_offset) = reinterpret_cast<uintptr_t>(metadata.data());
    world.at<uintptr_t>(entry::world_model_data_count_offset) = metadata.size();

    MLApi fixture_api{};
    fixture_api.Toast = [](const char* text) { assert(std::strstr(text, "access")); ++denial_toasts; };
    fixture_api.MachineName = [](uintptr_t machine, char* name, int capacity) {
        const auto text = reinterpret_cast<const char*>(reinterpret_cast<const uintptr_t*>(machine)[1]);
        return strcpy_s(name, static_cast<size_t>(capacity), text) == 0 ? 1 : 0;
    };
    entry::loader = &fixture_api;
    for (auto& original : entry::original_driver) original = reinterpret_cast<void*>(&native_drive);
    const auto native_candidate = +[](uintptr_t, size_t index) { return index < 3; };
    for (auto& original : entry::original_candidate) original = reinterpret_cast<void*>(native_candidate);
    entry::original_passenger = reinterpret_cast<void*>(&native_board);
    entry::original_timed_entry = reinterpret_cast<void*>(&native_timed);
    entry::installed = true;

    const auto* access = PVGetVehicleAccessApi(PV_VEHICLE_ACCESS_API_V1);
    assert(access && access->size == sizeof(*access) && access->version == PV_VEHICLE_ACCESS_API_V1);
    assert(!PVGetVehicleAccessApi(0) && !PVGetVehicleAccessApi(2));
    assert(access->get_access(site, "dozer") == PV_VEHICLE_ACCESS_UNAVAILABLE);
    assert(!gameplay_session_token(site));
    observe_vehicle_entry_site(site);
    const auto session_before_reload = gameplay_session_token(site);
    assert(session_before_reload && !gameplay_session_token(other.address()));
    assert(access->get_access(other.address(), "dozer") == PV_VEHICLE_ACCESS_UNAVAILABLE);
    std::thread off_thread([&] { assert(access->get_access(site, "dozer") == PV_VEHICLE_ACCESS_UNAVAILABLE); });
    off_thread.join();

    assert(access->get_access(site, "dozer") == PV_VEHICLE_ACCESS_ALLOWED);
    assert(ownership.get_owned(site, "dozer") == PV_OWNERSHIP_UNOWNED);
    vehicle_entry_session(site)->restrict_unowned = true;
    assert(access->get_access(site, "dozer") == PV_VEHICLE_ACCESS_DENIED);
    assert(access->get_access(site, "bucket") == PV_VEHICLE_ACCESS_UNKNOWN_MODEL);
    assert(access->get_access(site, nullptr) == PV_VEHICLE_ACCESS_UNKNOWN_MODEL);
    assert(access->set_access(site, "dozer", -1) == PV_VEHICLE_ACCESS_UNAVAILABLE);
    entry::enter_driver<0>(site, 0);
    entry::enter_driver<1>(site, 0);
    entry::enter_driver<2>(site, 0);
    entry::enter_driver<3>(site, 0);
    entry::enter_passenger(site, 0, 3);
    assert(!entry::cycle_candidate<0>(site, 0) && !entry::cycle_candidate<1>(site, 0) &&
           !entry::cycle_candidate<2>(site, 0));
    assert(!world_transitions && seated == SIZE_MAX && denial_toasts == 1);

    const auto* placed = PVGetPlacedVehicleApi(PV_PLACED_VEHICLE_API_V1);
    assert(placed && placed->version == PV_PLACED_VEHICLE_API_V1 && placed->size == sizeof(*placed));
    assert(!PVGetPlacedVehicleApi(0) && placed->available(site) && !placed->available(other.address()));
    std::array<uintptr_t, 2> loaned{0, reinterpret_cast<uintptr_t>("mission_cat")};
    std::array<uintptr_t, 2> ordinary{0, reinterpret_cast<uintptr_t>("ordinary_cat")};
    objects[1] = reinterpret_cast<uintptr_t>(loaned.data());
    objects[2] = reinterpret_cast<uintptr_t>(ordinary.data());
    metadata[2] = metadata[1];
    world.at<int>(entry::terrain_rect_offset + 8) = 128;
    world.at<int>(entry::terrain_rect_offset + 12) = 128;
    world.at<float>(entry::terrain_cell_size_offset) = 1.f;
    assert(placed->validate(site, "cat285xe", "mission_cat", 0, 0.f, 0.f, 0.f) == PV_PLACED_VEHICLE_OK);
    assert(placed->validate(site, "cat285xe", "mission_cat", 1, -1.f, 0.f, 0.f) == PV_PLACED_VEHICLE_INVALID);
    assert(placed->spawn(site, "cat285xe", "mission_cat", 48.f, 88.f, 0.f) == PV_PLACED_VEHICLE_OK);
    assert(placed->spawn(site, "dozer", "mission_cat", 48.f, 88.f, 0.f) == PV_PLACED_VEHICLE_INVALID);
    assert(placed->set_access(site, "cat285xe", "missing_cat", PV_VEHICLE_ACCESS_FORCE_ALLOW) == PV_PLACED_VEHICLE_MISSING);
    assert(placed->set_access(site, "cat285xe", "mission_cat", PV_VEHICLE_ACCESS_FORCE_ALLOW) == PV_PLACED_VEHICLE_OK);
    assert(entry::cycle_candidate<2>(site, 1) && !entry::cycle_candidate<2>(site, 2));
    assert(ownership.get_owned(site, "cat285xe") == PV_OWNERSHIP_UNOWNED);
    assert(placed->set_access(site, "cat285xe", "mission_cat", PV_VEHICLE_ACCESS_FOLLOW_OWNERSHIP) == PV_PLACED_VEHICLE_OK);
    assert(!entry::cycle_candidate<2>(site, 1) && !entry::cycle_candidate<2>(site, 2));
    objects[1] = objects[2] = reinterpret_cast<uintptr_t>(machine.data());
    metadata[2] = reinterpret_cast<uintptr_t>(&ids[2]);

    assert(access->set_access(site, "cat285xe", PV_VEHICLE_ACCESS_FORCE_ALLOW) == PV_VEHICLE_ACCESS_ALLOWED);
    assert(ownership.get_owned(site, "cat285xe") == PV_OWNERSHIP_UNOWNED);
    assert(access->get_access(site, "loaded_tractor") == PV_VEHICLE_ACCESS_DENIED);
    assert(save<0>(world) == initial_save && world.balance() == 10000);
    assert(entry::cycle_candidate<2>(site, 1) && !entry::cycle_candidate<2>(site, 3));
    entry::enter_driver<0>(site, 2);
    entry::enter_passenger(site, 1, 2);
    assert(world_transitions == 1 && seated == 1 && passenger_seat == 2);

    assert(access->set_access(site, "cat285xe", PV_VEHICLE_ACCESS_FORCE_DENY) == PV_VEHICLE_ACCESS_DENIED);
    assert(seated == 1 && passenger_seat == 2);
    native_exit(site);
    entry::enter_passenger(site, 1, 2);
    assert(seated == SIZE_MAX && world_transitions == 1 && exit_calls == 1);
    assert(access->set_access(site, "cat285xe", PV_VEHICLE_ACCESS_FOLLOW_OWNERSHIP) == PV_VEHICLE_ACCESS_DENIED);
    assert(ownership.set_owned(site, "dozer", 1) == PV_OWNERSHIP_OWNED);
    entry::enter_driver<3>(site, 0);
    assert(seated == 0 && world_transitions == 2);
    assert(access->set_access(site, "dozer", PV_VEHICLE_ACCESS_FORCE_DENY) == PV_VEHICLE_ACCESS_DENIED);
    assert(ownership.get_owned(site, "dozer") == PV_OWNERSHIP_OWNED);
    native_exit(site);

    auto& remaining = world.at<int32_t>(entry::entry_ticks_offset);
    auto& target = world.at<int32_t>(entry::entry_target_offset);
    remaining = 1;
    target = 0;
    entry::advance_timed_entry(site);
    assert(!remaining && target == -1 && seated == SIZE_MAX && world_transitions == 2);
    assert(access->set_access(site, "dozer", PV_VEHICLE_ACCESS_FOLLOW_OWNERSHIP) == PV_VEHICLE_ACCESS_ALLOWED);
    remaining = 1;
    target = 0;
    entry::advance_timed_entry(site);
    assert(seated == 0 && world_transitions == 3);
    target = -1;
    entry::advance_timed_entry(site);
    assert(world_transitions == 4);

    entry::enter_driver<0>(site, 3);
    assert(seated == 3 && vehicle_entry_session(site)->reported_unknown_model);
    entry::enter_driver<0>(other.address(), 0);
    assert(seated == 0 && world_transitions == 6);
    world.buffer[online_offset] = 1;
    assert(!gameplay_session_token(site));
    assert(access->get_access(site, "loaded_tractor") == PV_VEHICLE_ACCESS_UNAVAILABLE);
    entry::enter_driver<0>(site, 2);
    assert(seated == 2 && world_transitions == 7);
    world.buffer[online_offset] = 0;
    ready = false;
    assert(gameplay_session_token(site) == session_before_reload);
    entry::enter_driver<0>(site, 1);
    assert(seated == 1 && world_transitions == 8);
    ready = true;
    assert(access->set_access(site, "cat285xe", PV_VEHICLE_ACCESS_FORCE_ALLOW) == PV_VEHICLE_ACCESS_ALLOWED);

    load_save(world, save<0>(world));
    assert(!gameplay_session_token(site));
    assert(access->get_access(site, "cat285xe") == PV_VEHICLE_ACCESS_UNAVAILABLE);
    observe_vehicle_entry_site(site);
    assert(gameplay_session_token(site) && gameplay_session_token(site) != session_before_reload);
    assert(access->get_access(site, "cat285xe") == PV_VEHICLE_ACCESS_ALLOWED);
    assert(access->get_access(site, "dozer") == PV_VEHICLE_ACCESS_ALLOWED);
    assert(ownership.get_owned(site, "cat285xe") == PV_OWNERSHIP_UNOWNED);
    objects[1] = reinterpret_cast<uintptr_t>(loaned.data());
    native_exit(site);

    assert(entry::cycle_candidate<0>(site, 1));
    entry::enter_passenger(site, 1, 2);
    assert(seated == 1 && ownership.get_owned(site, "cat285xe") == PV_OWNERSHIP_UNOWNED);
    native_exit(site);
    refuse_native_driver = true;
    entry::enter_driver<0>(site, 1);
    refuse_native_driver = false;
    assert(seated == SIZE_MAX && ownership.get_owned(site, "cat285xe") == PV_OWNERSHIP_UNOWNED);
    assert(access->set_access(site, "cat285xe", PV_VEHICLE_ACCESS_FORCE_DENY) == PV_VEHICLE_ACCESS_DENIED);
    entry::enter_driver<0>(site, 1);
    assert(seated == SIZE_MAX);
    assert(placed->set_access(site, "cat285xe", "mission_cat", PV_VEHICLE_ACCESS_FORCE_ALLOW) == PV_PLACED_VEHICLE_OK);
    entry::enter_driver<0>(site, 1);
    assert(seated == 1 && ownership.get_owned(site, "cat285xe") == PV_OWNERSHIP_UNOWNED);
    native_exit(site);
    assert(placed->set_access(site, "cat285xe", "mission_cat", PV_VEHICLE_ACCESS_FOLLOW_OWNERSHIP) == PV_PLACED_VEHICLE_OK);
    assert(access->set_access(site, "cat285xe", PV_VEHICLE_ACCESS_FOLLOW_OWNERSHIP) == PV_VEHICLE_ACCESS_ALLOWED);
    entry::enter_driver<0>(site, 1);
    assert(seated == 1 && ownership.get_owned(site, "cat285xe") == PV_OWNERSHIP_UNOWNED);
    assert(world.balance() == 10000);
    const uint8_t types[5]{};
    world.at<const uint8_t*>(owner_type_offset) = types;
    metadata[3] = metadata[1];
    assert(!claimed_placement(site, 1, "cat285xe") && !claimed_placement(site, 3, "cat285xe"));
    assert(deployed_units(site, "cat285xe") == 0);
    load_save(world, save<0>(world));
    assert(deployed_units(site, "cat285xe") == 0);
    assert(ownership.get_owned(site, "cat285xe") == PV_OWNERSHIP_UNOWNED);
    observe_vehicle_entry_site(site);
    native_exit(site);
    remaining = 1;
    target = 2;
    entry::advance_timed_entry(site);
    assert(seated == 2 && ownership.get_owned(site, "loaded_tractor") == PV_OWNERSHIP_UNOWNED);

    auto* prior = std::exchange(session, nullptr);
    assert(!gameplay_session_token(site));
    const int before = world_transitions;
    entry::enter_driver<0>(site, 1);
    assert(world_transitions == before + 1 && access->get_access(site, "dozer") == PV_VEHICLE_ACCESS_UNAVAILABLE);
    session = prior;
    entry::installed = false;
    std::puts("Local vehicle entry, passenger boarding, cycle filtering, and session access passed.");
}

void verify_vehicle_sale(const PVOwnershipApi& ownership) {
    using namespace native_machines;
    constexpr int price = 25813;
    constexpr auto owned_record = "paid_vehicles:1:cat285xe";
    Site world;
    const auto site = world.address();
    world.balance() = 100;
    load_save(world, {owned_record, "paid_vehicles:1:bucket"});
    assert(sell_equipment(site, "unknown", 3000) == EquipmentSaleResult::unavailable);
    assert(sell_equipment(site, "cat285xe", -1) == EquipmentSaleResult::unavailable);
    world.at<uint8_t>(online_offset) = 1;
    assert(sell_equipment(site, "cat285xe", price) == EquipmentSaleResult::unavailable);
    world.at<uint8_t>(online_offset) = 0;
    assert(sell_equipment(site, "cat285xe", price) == EquipmentSaleResult::station_busy);

    world.at<uint64_t>(dispatch_targets_offset) = UINT64_MAX;
    const ModelId model{"cat285xe", 8}, attachment{"bucket", 6};
    const std::array<uintptr_t, 3> metadata{reinterpret_cast<uintptr_t>(&model),
        reinterpret_cast<uintptr_t>(&attachment), reinterpret_cast<uintptr_t>(&model)};
    std::array<uintptr_t, 3> objects{1, 2, 3};
    world.at<uintptr_t>(world_machines_offset) = reinterpret_cast<uintptr_t>(objects.data());
    world.at<uintptr_t>(world_machines_count_offset) = objects.size();
    world.at<uintptr_t>(world_model_data_offset) = reinterpret_cast<uintptr_t>(metadata.data());
    world.at<uintptr_t>(world_model_data_count_offset) = metadata.size();
    world.at<uint32_t>(local_player_offset) = 3;
    const uint8_t types[]{2, 2, 2};
    world.at<const uint8_t*>(owner_type_offset) = types;
    station_return_refusal = [](uintptr_t, uint32_t player, uint32_t slot) -> const char* {
        assert(player == 3 && (slot == 0 || slot == 2));
        return slot == 2 ? "Vehicle occupied" : nullptr;
    };
    remove_sold_vehicle = [](uintptr_t, uint32_t) { assert(false); return false; };
    assert(sell_equipment(site, "cat285xe", price) == EquipmentSaleResult::excess);
    assert((objects == std::array<uintptr_t, 3>{1, 2, 3}));
    objects[0] = 0;
    assert(sell_equipment(site, "cat285xe", price) == EquipmentSaleResult::despawn_blocked);
    assert(world.balance() == 100 && ownership.get_owned(site, "cat285xe") == PV_OWNERSHIP_OWNED);

    station_return_refusal = [](uintptr_t, uint32_t, uint32_t) -> const char* { return nullptr; };
    remove_sold_vehicle = [](uintptr_t, uint32_t) { return true; };
    assert(sell_equipment(site, "cat285xe", price) == EquipmentSaleResult::despawn_blocked);
    assert(world.balance() == 100 && ownership.get_owned(site, "cat285xe") == PV_OWNERSHIP_OWNED);
    remove_sold_vehicle = [](uintptr_t world, uint32_t slot) {
        auto* slots = reinterpret_cast<uintptr_t*>(roster(world).first);
        assert(slot != 1 && slots[slot] != 0);
        slots[slot] = 0;
        return true;
    };
    assert(sell_equipment(site, "cat285xe", price) == EquipmentSaleResult::sold);
    assert((objects == std::array<uintptr_t, 3>{0, 2, 0}));
    assert(sell_equipment(site, "cat285xe", price) == EquipmentSaleResult::unowned);
    station_return_refusal = nullptr;
    remove_sold_vehicle = nullptr;
    assert(world.balance() == 19459.75);
    assert(ownership.get_owned(site, "bucket") == PV_OWNERSHIP_OWNED);

    const auto snapshot = save<1>(world);
    assert(std::find(snapshot.begin(), snapshot.end(), owned_record) == snapshot.end());
    Site reloaded;
    reloaded.balance() = world.balance();
    copy_profile(world, reloaded);
    load_save(reloaded, snapshot);
    assert(ownership.get_owned(reloaded.address(), "cat285xe") == PV_OWNERSHIP_UNOWNED);
    assert(reloaded.balance() == 19459.75);
    reloaded.balance() += 10000;
    assert(buy_vehicle(reloaded.address(), "cat285xe", price) == PurchaseResult::bought);
    assert(ownership.get_owned(reloaded.address(), "cat285xe") == PV_OWNERSHIP_OWNED);
    std::puts("Vehicle sale proceeds, automatic despawn, blocked despawn, duplicate prevention, and ownership reload passed.");
}

void verify_legacy_placements() {
    Site world;
    const auto site = world.address();
    FleetRoster fleet(world);
    fleet.placed = {1, 2, 3, 4};
    fleet.cat.starts_owned = 1;
    const uint8_t types[]{2, 0, 2, 0};
    world.at<const uint8_t*>(owner_type_offset) = types;
    const auto saved_lookup = is_saved_spawn;
    is_saved_spawn = [](uintptr_t site, size_t slot) {
        return (*reinterpret_cast<const uint8_t* const*>(site + fixture_spawned))[slot] != 0;
    };
    *session = {};
    session->native_launch = true;
    load_save(world, {"paid_vehicles:1:cat285xe", "paid_vehicles:1:dozer"});
    assert(owned_units(site, "cat285xe") == 1 && deployed_units(site, "cat285xe") == 3);
    assert(!claimed_placement(site, 0, "cat285xe") && claimed_placement(site, 1, "cat285xe"));
    assert(deployed_units(site, "dozer") == 0);
    assert(sell_equipment(site, "cat285xe", 100) == EquipmentSaleResult::excess);
    load_save(world, save<0>(world));
    assert(owned_units(site, "cat285xe") == 1 && deployed_units(site, "cat285xe") == 3);
    fleet.spawned[1] = 1;
    assert(!claimed_placement(site, 1, "cat285xe"));
    fleet.spawned[1] = 0;
    load_save(world, {"paid_vehicles:placed1:-"});
    assert(owned_units(site, "cat285xe") == 1 && deployed_units(site, "cat285xe") == 2);
    for (const auto malformed : {"paid_vehicles:placed1:-1:dozer", "paid_vehicles:2:73617665:dozer:21",
                                 "paid_vehicles:2:73617665:dozer:2x"}) {
        load_save(world, {malformed});
        assert(!ownership_active(site));
        save<1>(world, false);
    }
    is_saved_spawn = saved_lookup;
    *session = {};
    std::puts("Legacy starter migration, existing surplus, slot reuse and malformed quantities passed.");
}

void verify_inactive_placements() {
    Site world;
    const auto site = world.address();
    FleetRoster fleet(world);
    const uint8_t types[]{2, 0, 2, 2};
    world.at<const uint8_t*>(owner_type_offset) = types;
    fleet.placed = {0, 12, 0, 0};
    fleet.cat.starts_owned = 1;
    const std::string marker = "paid_vehicles:placed1:1:cat285xe";
    const std::vector<std::string> records{encode_vehicle_settings(SaveVehicleSettings{true, false}),
                                           marker, "paid_vehicles:2:73617665:cat285xe"};
    *session = {};
    session->native_launch = true;
    for (const bool disabled : {true, false}) {
        ready = !disabled;
        load_save(world, records, disabled); // Either shop disabled or profile still loading.
        assert(!ownership_active(site));
        const auto saved = save<0>(world);
        assert(saved == save<1>(world) && std::count(saved.begin(), saved.end(), marker) == 1);
        ready = true;
        load_save(world, saved);
        assert(claimed_placement(site, 1, "cat285xe"));
        assert(owned_units(site, "cat285xe") == 1 && deployed_units(site, "cat285xe") == 1);
    }
    fleet.placed[1] = 0;
    const auto removed = save<1>(world);
    assert(removed == save<0>(world) && std::count(removed.begin(), removed.end(), "paid_vehicles:placed1:-") == 1);
    assert(std::find(removed.begin(), removed.end(), marker) == removed.end());
    *session = {};
    std::puts("Both save paths preserve inactive starter placements and prune confirmed removals.");
}

int forwarded_receipts;
void receive_for_test(uintptr_t site, const StationReceipt* receipt) {
    assert(site && receipt);
    ++forwarded_receipts;
}

void verify_personal_fleets() {
    using namespace native_machines;
    Site host, peer, reconnect, offline;
    const auto prior_player = vehicle_player;
    const auto prior_spawn = is_saved_spawn;
    const auto prior_rows = stock_collected;
    vehicle_player = [](uintptr_t site, size_t slot) -> int32_t {
        const auto p = (*reinterpret_cast<const uint8_t* const*>(site + fixture_owners))[slot];
        return p == 255 ? -1 : p;
    };
    is_saved_spawn = [](uintptr_t site, size_t slot) {
        return (*reinterpret_cast<const uint8_t* const*>(site + fixture_spawned))[slot] != 0;
    };
    const uint8_t types[]{2, 0, 2, 0};
    FleetRoster host_rows(host), peer_rows(peer);
    host_rows.placed = peer_rows.placed = {11, 12, 13, 0};
    host.at<const uint8_t*>(owner_type_offset) = peer.at<const uint8_t*>(owner_type_offset) = types;
    const auto h = host.address(), g = peer.address();
    const auto settings = encode_vehicle_settings(SaveVehicleSettings{true, false});
    stock_collected = {"native"};
    *session = {};
    session->native_launch = true;
    // The game establishes network roles after terrain restoration.
    load_save(host, {"native", settings, "paid_vehicles:2:73617665:dozer",
                     "paid_vehicles:2:73617665:cat285xe"}, false);
    host.buffer[online_offset] = host.buffer[native_build::host_offset] = 1;
    assert(!ownership_active(h));
    finish_ownership_profile();
    host.balance() = 400;
    observe_vehicle_entry_site(h);
    const auto host_token = gameplay_session_token(h);
    assert(host_token && !vehicle_entry_session(h));
    host.buffer[online_offset] = 0;
    assert(!gameplay_session_token(h));
    observe_vehicle_entry_site(h);
    assert(gameplay_session_token(h) && gameplay_session_token(h) != host_token);
    host.buffer[online_offset] = 1;
    observe_vehicle_entry_site(h);
    assert(gameplay_session_token(h) && gameplay_session_token(h) != host_token && !vehicle_entry_session(h));
    assert(owns_vehicle(h, "dozer") && owned_units(h, "cat285xe") == 1);
    assert(deployed_units(h, "cat285xe") == 1 && saved_price_tuning(h));
    assert(can_return_machine(h, 0, 0) && !can_return_machine(h, 1, 0));
    assert(can_return_machine(h, 1, 2) && !can_return_machine(h, 0, 2));
    assert(!can_return_machine(h, 0, 1) && !can_return_machine(h, 1, 1));
    assert(!can_return_machine(h, 0, 3) && !can_return_machine(h, 0, UINT32_MAX));
    assert(sell_equipment(h, "cat285xe", 100, 2) == EquipmentSaleResult::unavailable);
    assert(sell_equipment(h, "cat285xe", 100, 0) == EquipmentSaleResult::return_required);
    const EquipmentOffer offer{"cat285xe", "Loader", "loader", 100, EquipmentKind::vehicle};
    MLApi api{};
    const StationReceipt returned{1, {"cat285xe", 8}, 2, {}};
    const auto only = equipment_sale_quote(h, offer.id, 100, UINT32_MAX, {});
    assert(only.status == EquipmentSaleResult::ready && only.network_return && only.vehicle_slot == 0);
    assert(only == equipment_sale_quote(h, offer.id, 100, 0, {}));
    assert(buy_vehicle(h, "cat285xe", 100) == PurchaseResult::bought);
    assert(!request_vehicle_sale(h, offer, only, UINT32_MAX)); // A spare was bought before confirmation.
    auto spare = equipment_sale_quote(h, offer.id, 100, UINT32_MAX, {});
    assert(spare.status == EquipmentSaleResult::ready && !spare.network_return && !spare.vehicle);
    set_sale_polling(false);
    assert(equipment_sale_quote(h, offer.id, 100, 0, {}).status == EquipmentSaleResult::unavailable);
    set_sale_polling(true);
    receipt_ready[0] = false;
    assert(spare == equipment_sale_quote(h, offer.id, 100, UINT32_MAX, {}));
    assert(equipment_sale_quote(h, offer.id, 100, 0, {}).status == EquipmentSaleResult::unavailable);
    receipt_ready[0] = true;
    host_rows.owners[2] = 0;
    assert(equipment_sale_quote(h, offer.id, 100, UINT32_MAX, {}).status == EquipmentSaleResult::select_copy);
    assert(!request_vehicle_sale(h, offer, only, UINT32_MAX));
    assert(request_vehicle_sale(h, offer, only, 0)); // Explicit On Site selection.
    assert(vehicle_sale_pending(h));
    assert(equipment_sale_quote(h, offer.id, 100, 2, {}).status == EquipmentSaleResult::station_busy);
    session->sale.reset();
    assert(!vehicle_sale_pending(h));
    host_rows.owners[2] = 1;
    assert(host.balance() == 300 && owned_units(h, "cat285xe") == 2);
    const auto snapshot = save<0>(host);
    assert(snapshot == save<1>(host) && std::count(snapshot.begin(), snapshot.end(), settings) == 1);
    assert(std::count(snapshot.begin(), snapshot.end(), "paid_vehicles:2:73617665:cat285xe:2") == 1);
    assert(request_vehicle_sale(h, offer, only, 0));
    observe_sale_return(h, 0);
    host_rows.placed[0] = 0;
    auto local = returned;
    local.slot = 0;
    station_receipt<false>(h, &local);
    assert(forwarded_receipts == 1 && host.balance() == 300);
    poll_vehicle_sale(h, api);
    assert(!vehicle_sale_pending(h) && host.balance() == 375 && owned_units(h, offer.id) == 1);

    // A guest can receive the same site without receiving the host's fleet.
    peer_rows.cat.starts_owned = 1;
    load_save(peer, snapshot, false);
    peer.buffer[online_offset] = 1;
    peer.at<uint32_t>(local_player_offset) = 1;
    finish_ownership_profile();
    peer.balance() = 500;
    observe_vehicle_entry_site(g);
    assert(!owns_vehicle(g, "dozer") && !owns_vehicle(g, "cat285xe") && !saved_price_tuning(g));
    assert(!gameplay_session_token(g) && !vehicle_entry_session(g));
    assert(deployed_units(g, "cat285xe") == 1 && !can_return_machine(g, 1, 0));
    {
        const auto previous = read_deployed_model;
        read_deployed_model = [](uintptr_t world,size_t slot) { return native_machines::models(world).at(slot); };
        const ModelId trailer{"trailer",7};
        peer_rows.models[0] = reinterpret_cast<uintptr_t>(&trailer);
        assert(set_vehicle_owned(g,"trailer",true));
        assert(equipment_sale_quote(g,"trailer",100,UINT32_MAX,{}).status==EquipmentSaleResult::ready);
        peer_rows.owners[0]=1;
        assert(equipment_sale_quote(g,"trailer",100,UINT32_MAX,{}).status==EquipmentSaleResult::return_required);
        peer_rows.owners[0]=0;
        peer_rows.models[0]=peer_rows.models[1];
        read_deployed_model=previous;
    }
    assert(can_return_machine(g, 1, 2) && !can_return_machine(g, 1, 1));
    // Native discovery alone must never mint an entitlement.
    saved_rows[peer.set()].insert("cat285xe");
    assert(!owns_vehicle(g, "cat285xe"));
    assert(buy_vehicle(g, "cat285xe", 100) == PurchaseResult::bought);
    assert(buy_vehicle(g, "bucket", 50) == PurchaseResult::bought);
    assert(peer.balance() == 350 && host.balance() == 375);
    assert(sell_equipment(g, "cat285xe", 100, 0) == EquipmentSaleResult::unavailable);
    assert(sell_equipment(g, "cat285xe", 100) == EquipmentSaleResult::return_required);
    assert(peer_rows.placed[0] == 11 && peer_rows.placed[2] == 13 && peer.balance() == 350);
    peer_rows.owners[0] = 255;
    assert(!can_return_machine(g, 1, 0) && !can_return_machine(g, UINT32_MAX, 0));
    assert(save<0>(peer) == stock_collected && save<1>(peer) == stock_collected);
    const auto quote = equipment_sale_quote(g, offer.id, offer.price, UINT32_MAX, {});
    assert(quote.vehicle_slot == 2 && quote == equipment_sale_quote(g, offer.id, offer.price, 2, {}));
    assert(quote.network_return && quote.status == EquipmentSaleResult::ready && quote.vehicle == 13);
    assert(request_vehicle_sale(g, offer, quote, UINT32_MAX));
    poll_vehicle_sale(g, api);
    assert(peer.balance() == 350 && owned_units(g, offer.id) == 1);
    // Reassignment between confirmation and delivery cancels the sale.
    observe_sale_return(g, 2);
    peer_rows.owners[2] = 0;
    poll_vehicle_sale(g, api);
    assert(!session->sale && peer.balance() == 350 && owned_units(g, offer.id) == 1);
    assert(!request_vehicle_sale(g, offer, quote, UINT32_MAX));
    peer_rows.owners[2] = 1;
    assert(request_vehicle_sale(g, offer, quote, UINT32_MAX));
    observe_sale_return(g, 2);
    session->sale->deadline = 0;
    poll_vehicle_sale(g, api);
    assert(!session->sale && peer.balance() == 350);
    // F10 removes the exact vehicle while a sale is pending. Neither a
    // premature receipt nor a different or failed order may pay the seller.
    const auto cancelled = [&](const StationReceipt* reply) {
        assert(request_vehicle_sale(g, offer, quote, UINT32_MAX));
        station_receipt<true>(g, &returned);
        observe_sale_return(g, 2);
        assert(session->sale && session->sale->state == ReturnState::submitted);
        peer_rows.placed[2] = 0;
        if (reply) station_receipt<true>(g, reply);
        poll_vehicle_sale(g, api);
        assert(!session->sale && peer.balance() == 350 && owned_units(g, offer.id) == 1);
        peer_rows.placed[2] = 13;
    };
    cancelled(nullptr);
    cancelled(&local);
    const StationReceipt other{1, {"dozer", 5}, 2, {}}, dispatch{0, returned.model, 2, {}},
        failed{1, returned.model, -1, {"failure", 7}}, error{1, returned.model, 2, failed.error};
    for (const auto* receipt : {&other, &dispatch, &failed, &error}) cancelled(receipt);
    assert(request_vehicle_sale(g, offer, quote, UINT32_MAX));
    observe_sale_return(g, 2);
    peer_rows.placed[2] = 0;
    peer.buffer[order_pending_offset] = 1;
    poll_vehicle_sale(g, api);
    assert(session->sale && peer.balance() == 350);
    peer.buffer[order_pending_offset] = 0;
    const auto before = forwarded_receipts;
    station_receipt<true>(g, &returned);
    station_receipt<true>(g, &returned);
    assert(forwarded_receipts == before + 2 && peer.balance() == 350);
    poll_vehicle_sale(g, api);
    poll_vehicle_sale(g, api);
    assert(!session->sale && peer.balance() == 425 && !owns_vehicle(g, offer.id) && owns_vehicle(g, "bucket"));
    assert(buy_vehicle(g, offer.id, 100) == PurchaseResult::bought);
    copy_profile(peer, reconnect);
    reconnect.buffer[online_offset] = 1;
    reconnect.at<uint32_t>(local_player_offset) = 3;
    reconnect.at<uint64_t>(dispatch_targets_offset) = UINT64_MAX;
    load_save(reconnect, snapshot);
    const auto r = reconnect.address();
    assert(owns_vehicle(r, "bucket") && owned_units(r, "cat285xe") == 1 && !owns_vehicle(r, "dozer"));
    assert(sell_equipment(r, "cat285xe", 100) == EquipmentSaleResult::sold);
    assert(!owns_vehicle(r, "cat285xe") && reconnect.balance() == 75);
    assert(sell_equipment(r, "cat285xe", 100) == EquipmentSaleResult::unowned);
    load_save(offline, snapshot);
    assert(owned_units(offline.address(), "cat285xe") == 2 && owns_vehicle(offline.address(), "dozer"));
    assert(!owns_vehicle(offline.address(), "bucket") && saved_price_tuning(offline.address()));
    stock_collected = prior_rows;
    vehicle_player = prior_player;
    is_saved_spawn = prior_spawn;
    *session = {};
    std::puts("Host and guest profiles, native ownership, private orders, returns, reconnect and offline reload passed.");
}

void verify_shared_hauler_starter() {
    using namespace native_machines;
    for (const bool recorded_zero : {false, true}) {
        Site world;
        const auto site = world.address();
        FleetRoster fleet(world);
        fleet.cat.id = {"hauler", 6};
        fleet.cat.starts_owned = 1;
        fleet.placed[1] = 12;
        const uint8_t types[4]{};
        world.at<const uint8_t*>(owner_type_offset) = types;
        world.buffer[online_offset] = world.buffer[native_build::host_offset] = 1;
        *session = {};
        session->native_launch = true;
        session->site = site;
        saved_rows[world.set()].insert("hauler");
        if (recorded_zero) {
            const std::string key = "paid_vehicles:profile1:hauler:0";
            const NativeString row{key.data(), key.size(), {}};
            insert_for_test(world.set(), &row);
        }
        finish_ownership_profile();
        assert(owns_vehicle(site, "hauler") == !recorded_zero);
        assert(claimed_placement(site, 1, "hauler") == !recorded_zero);
        assert(can_return_machine(site, 0, 1) == !recorded_zero);
        *session = {};
    }
    std::puts("Hosted hauler starter is claimed on a new profile and stays site-owned with an explicit zero.");
}

void verify_loadout_ownership() {
    using namespace native_machines;
    struct LoadoutRow {
        uint8_t prefix[0x40]{};
        int32_t truck = -1, tipper = -1;
        uint8_t tail[0xF0 - 0x48]{};
    };
    static_assert(sizeof(LoadoutRow) == loadout_stride);
    for (const bool online : {false, true}) {
        Site world;
        const auto site = world.address();
        FleetRoster fleet(world);
        fleet.cat.id = {"hooklift", 8};
        fleet.cat.starts_owned = 1;
        fleet.placed = {11, 12, 0, 14};
        fleet.dozer.id = {"tipper", 6};
        const uint8_t types[]{2, 2, 2, 2};
        world.at<const uint8_t*>(owner_type_offset) = types;
        LoadoutRow rows[2];
        rows[0].truck = 0;
        rows[1].truck = 1;
        rows[1].tipper = 3;
        world.at<uintptr_t>(loadout_rows_offset) = reinterpret_cast<uintptr_t>(rows);
        world.at<size_t>(loadout_count_offset) = 2;
        world.buffer[online_offset] = world.buffer[native_build::host_offset] = online;
        *session = {};
        session->native_launch = true;
        session->site = site;
        saved_rows[world.set()].insert("hooklift");
        finish_ownership_profile();
        assert(!owns_vehicle(site, "hooklift") && session->placements.empty());
        assert(!can_return_machine(site, 0, 0) && !can_return_machine(site, 0, 1));
        assert(!can_return_machine(site, 0, 3) && !loadout_machine(site, UINT32_MAX));
        world.balance() = 50000;
        assert(buy_vehicle(site, "hooklift", 48000) == PurchaseResult::bought);
        session->placements.emplace(0, "hooklift");
        assert(!claimed_placement(site, 0, "hooklift") && deployed_units(site, "hooklift") == 0);
        const auto snapshot = save<0>(world);
        assert(std::find(snapshot.begin(), snapshot.end(), "paid_vehicles:placed1:0:hooklift") == snapshot.end());
        assert(sell_equipment(site, "hooklift", 48000, 0) == EquipmentSaleResult::unavailable);
        assert(sell_equipment(site, "hooklift", 48000) == EquipmentSaleResult::sold);
        assert(world.balance() == 38000 && !owns_vehicle(site, "hooklift"));
        assert(fleet.placed[0] == 11 && fleet.placed[1] == 12 && fleet.placed[3] == 14);
        // A real personal copy is independent of the service trucks, including after slot reuse.
        assert(set_vehicle_owned(site, "hooklift", true));
        fleet.placed[2] = 13;
        assert(deployed_units(site, "hooklift") == 1 && can_return_machine(site, 0, 2));
        rows[1].truck = 2;
        assert(!can_return_machine(site, 0, 2) && can_return_machine(site, 0, 1));
        assert(deployed_units(site, "hooklift") == 1);
        *session = {};
    }
    std::puts("Site load-out trucks and tippers stay separate from purchased hooklifts offline and online.");
}

void verify_quantities(bool isolated) {
    using namespace native_machines;
    Site before;
    std::vector<std::string> records;
    if (isolated) records.push_back(encode_vehicle_settings(SaveVehicleSettings{true, false}));
    load_save(before, records);
    before.balance() = 3000;
    constexpr auto id = "cat285xe";
    checkpoint_available = false;
    if (isolated) {
        for (auto model : {id, "bucket", "trailer"}) {
            assert(buy_vehicle(before.address(), model, 100) == PurchaseResult::unavailable);
            assert(!owns_vehicle(before.address(), model) && before.balance() == 3000);
        }
        checkpoint_available = true;
    }
    for (unsigned i = 1; i <= max_vehicle_units; ++i) {
        assert(buy_vehicle(before.address(), id, 100) == PurchaseResult::bought);
        assert(owned_units(before.address(), id) == i);
    }
    checkpoint_available = true;
    assert(buy_vehicle(before.address(), id, 100) == PurchaseResult::owned && before.balance() == 1000);
    assert(set_vehicle_owned(before.address(), id, true));
    Site world;
    world.balance() = before.balance();
    copy_profile(before, world);
    load_save(world, save<0>(before));
    const auto site = world.address();
    FleetRoster fleet(world);
    fleet.placed = {1, 2, 3, 4};
    const uint8_t types[]{2, 0, 2, 0};
    world.at<const uint8_t*>(owner_type_offset) = types;
    assert(owned_units(site, id) == 20 && deployed_units(site, id) == 2);
    for (unsigned i = 20; i > 2; --i) {
        assert(sell_equipment(site, id, 100) == EquipmentSaleResult::sold);
        assert(owned_units(site, id) == i - 1 && deployed_units(site, id) == 2);
    }
    assert(world.balance() == 2350 && sell_equipment(site, id, 100) == EquipmentSaleResult::select_copy);
    assert(sell_equipment(site, id, 100, 1) == EquipmentSaleResult::unavailable);
    station_return_refusal = [](uintptr_t, uint32_t, uint32_t) -> const char* { return "occupied"; };
    remove_sold_vehicle = [](uintptr_t address, uint32_t slot) {
        reinterpret_cast<uintptr_t*>(roster(address).first)[slot] = 0;
        return true;
    };
    assert(sell_equipment(site, id, 100, 2) == EquipmentSaleResult::despawn_blocked);
    assert(world.balance() == 2350 && owned_units(site, id) == 2);
    station_return_refusal = [](uintptr_t, uint32_t, uint32_t) -> const char* { return nullptr; };
    fixture_wallet = isolated ? SM_PROFILE : SM_PLAYTHROUGH;
    checkpoint_available = false;
    assert(sell_equipment(site, id, 100, 2) == EquipmentSaleResult::checkpoint_required);
    assert(fleet.placed[2] && world.balance() == 2350 && owned_units(site, id) == 2);
    checkpoint_available = true;
    fixture_wallet = SM_PROFILE;
    assert(sell_equipment(site, id, 100, 2) == EquipmentSaleResult::sold);
    assert(fleet.placed[0] && fleet.placed[1] && !fleet.placed[2] && owned_units(site, id) == 1);
    assert(sell_equipment(site, id, 100, 2) == EquipmentSaleResult::unavailable && world.balance() == 2425);
    assert(sell_equipment(site, id, 100, 0) == EquipmentSaleResult::sold);
    assert(sell_equipment(site, id, 100) == EquipmentSaleResult::unowned && world.balance() == 2500);
    load_save(world, save<1>(world));
    assert(!owns_vehicle(site, id) && !owns_vehicle(site, "dozer"));
    assert(set_vehicle_owned(site, "dozer", true));
    session->placements.emplace(3, "dozer");
    assert(deployed_units(site, "dozer") == 1);
    assert(sell_equipment(site, "dozer", 100, 3) == EquipmentSaleResult::sold && !fleet.placed[3]);
    fleet.placed[3] = 4;
    assert(!owns_vehicle(site, "dozer"));
    assert(!claimed_placement(site, 3, "dozer") && world.balance() == 2575);
    station_return_refusal = nullptr;
    remove_sold_vehicle = nullptr;
    std::puts(isolated ? "Isolated vehicle quantities passed." : "Profile vehicle quantities passed.");
}

ToolRemoval removal_mode = ToolRemoval::separate;
bool refuse_tool;
int32_t attached = -1;
bool has_rotator;

void verify_attachment_sales(bool isolated, bool grouped) {
    using namespace native_machines;
    Site world;
    const auto site = world.address();
    SaveVehicleSettings settings{isolated, false};
    settings.resale_percentage = 40;
    load_save(world, {encode_vehicle_settings(settings)});
    world.at<uint64_t>(dispatch_targets_offset) = UINT64_MAX;
    const ModelId loader{"large_loader", 12}, bucket{"large_bucket", 12}, breaker{"rock_bucket", 11};
    std::array<uintptr_t, 4> models{reinterpret_cast<uintptr_t>(&loader), reinterpret_cast<uintptr_t>(&bucket),
        reinterpret_cast<uintptr_t>(&breaker), reinterpret_cast<uintptr_t>(&bucket)};
    std::array<uintptr_t, 4> objects{11, 12, 13, 14};
    uint8_t types[]{2, 2, 2, 0};
    world.at<const uint8_t*>(owner_type_offset) = types;
    world.at<uintptr_t>(world_machines_offset) = reinterpret_cast<uintptr_t>(objects.data());
    world.at<uintptr_t>(world_machines_count_offset) = objects.size();
    world.at<uintptr_t>(world_model_data_offset) = reinterpret_cast<uintptr_t>(models.data());
    world.at<uintptr_t>(world_model_data_count_offset) = models.size();
    read_deployed_model = [](uintptr_t s, size_t i) { return native_machines::models(s).at(i); };
    station_return_refusal = [](uintptr_t, uint32_t, uint32_t) -> const char* { return nullptr; };
    removal_mode = grouped ? ToolRemoval::with_vehicle : ToolRemoval::separate;
    remove_sold_vehicle = [](uintptr_t s, uint32_t slot) {
        auto* machines = reinterpret_cast<uintptr_t*>(roster(s).first);
        assert(slot == 0);
        machines[slot] = 0;
        if (removal_mode == ToolRemoval::with_vehicle && attached >= 0) machines[attached] = 0;
        return true;
    };
    for (const auto* id : {"large_loader", "large_bucket", "rock_bucket"}) assert(set_vehicle_owned(site, id, true));
    auto offers = std::vector<EquipmentOffer>{
        {"large_bucket", "Large loader bucket", "bucket", 4501, EquipmentKind::attachment},
        {"rock_bucket", "Rock bucket", "bucket", 4200, EquipmentKind::attachment},
        {"tiltrotator", "Tiltrotator", "attachment", 45000, EquipmentKind::attachment}};
    attached = 1;
    const auto quote = equipment_sale_quote(site, "large_loader", 75000, 0, offers);
    assert(quote.status == EquipmentSaleResult::ready && quote.tools.size() == 1);
    assert(quote.cents == 3180040 && quote.tools.front().id == "large_bucket");
    attached = 2;
    assert(sell_equipment(site, "large_loader", 75000, 0, offers, &quote) == EquipmentSaleResult::changed);
    attached = 1;
    ++offers[0].price;
    assert(sell_equipment(site, "large_loader", 75000, 0, offers, &quote) == EquipmentSaleResult::changed);
    --offers[0].price;
    assert(world.balance() == 0 && objects[0] && objects[1] && objects[2]);
    assert(buy_vehicle(site, "large_loader", 0) == PurchaseResult::bought);
    assert(sell_equipment(site, "large_loader", 0) == EquipmentSaleResult::sold);
    assert(owns_vehicle(site, "large_bucket") && objects[0] && objects[1]);
    assert(sell_equipment(site, "large_loader", 75000, 0, offers, &quote) == EquipmentSaleResult::sold);
    assert(!objects[0] && !objects[1] && objects[2] && objects[3] && world.balance() == 31800.40);
    assert(!owns_vehicle(site, "large_bucket") && !owns_vehicle(site, "large_loader") && owns_vehicle(site, "rock_bucket"));
    assert(sell_equipment(site, "large_bucket", 4501) == EquipmentSaleResult::unowned);
    load_save(world, save<0>(world));
    assert(!owns_vehicle(site, "large_bucket") && !owns_vehicle(site, "large_loader"));

    // Sell just the tool, leaving the loader and the map's other bucket alone.
    objects[0] = 11;
    objects[1] = 12;
    assert(set_vehicle_owned(site, "large_loader", true) && set_vehicle_owned(site, "large_bucket", true));
    refuse_tool = true;
    assert(sell_equipment(site, "large_bucket", 4501) == EquipmentSaleResult::tool_blocked);
    assert(world.balance() == 31800.40 && owns_vehicle(site, "large_bucket") && objects[0] && objects[1]);
    refuse_tool = false;
    assert(sell_equipment(site, "large_bucket", 4501) == EquipmentSaleResult::sold);
    assert(objects[0] && !objects[1] && objects[2] && objects[3] && owns_vehicle(site, "large_loader"));
    assert(!owns_vehicle(site, "large_bucket") && std::abs(world.balance() - 33600.80) < .001);
    attached = -1;
    // One entitlement can have several deployments. None may be sold twice.
    objects[1] = 12;
    types[3] = 2;
    assert(set_vehicle_owned(site, "large_bucket", true));
    const auto before = world.balance();
    const auto loose = equipment_sale_quote(site, "large_bucket", 4501, UINT32_MAX, offers);
    assert(loose.tools.size() == 2 && loose.cents == 180040);
    assert(sell_equipment(site, "large_bucket", 4501) == EquipmentSaleResult::sold);
    assert(!objects[1] && !objects[3] && objects[0] && std::abs(world.balance() - before - 1800.40) < .001);
    assert(sell_equipment(site, "large_bucket", 4501) == EquipmentSaleResult::unowned);
    assert(sell_equipment(site, "rock_bucket", 4200) == EquipmentSaleResult::sold && !objects[2]);

    const ModelId excavator{"excavator", 9};
    models[0] = reinterpret_cast<uintptr_t>(&excavator);
    objects[0] = 99;
    attached = 1;
    objects[1] = 12;
    has_rotator = true;
    for (const auto* id : {"excavator", "tiltrotator", "large_bucket"}) assert(set_vehicle_owned(site, id, true));
    assert(sell_equipment(site, "tiltrotator", 45000) == EquipmentSaleResult::sold);
    assert(!has_rotator && objects[0] && objects[1] && owns_vehicle(site, "large_bucket"));
    has_rotator = true;
    assert(set_vehicle_owned(site, "tiltrotator", true));
    const auto both = equipment_sale_quote(site, "excavator", 120000, 0, offers);
    assert(both.tools.size() == 2 && both.cents == 6780040);
    assert(sell_equipment(site, "excavator", 120000, 0, offers, &both) == EquipmentSaleResult::sold);
    assert(!owns_vehicle(site, "tiltrotator") && !owns_vehicle(site, "large_bucket") && !objects[0] && !objects[1]);
    has_rotator = false;
    attached = -1;
    removal_mode = ToolRemoval::separate;
    read_deployed_model = nullptr;
    station_return_refusal = nullptr;
    remove_sold_vehicle = nullptr;
    std::puts("Fitted, parked and bundled tool sales, changed quotes and one-time proceeds passed.");
}

void verify_depot_sales() {
    using namespace native_machines;
    auto world = std::make_unique<Site>();
    const auto site = world->address();
    SaveVehicleSettings settings;
    settings.resale_percentage = 40;
    load_save(*world, {encode_vehicle_settings(settings), "paid_vehicles:1:bucket", "paid_vehicles:1:trailer"});
    world->at<uint64_t>(dispatch_targets_offset) = UINT64_MAX;
    const ModelId fitted[]{{"large_loader", 12}, {"bucket", 6}};
    const ModelId hitched[]{{"truck", 5}, {"trailer", 7}};
    const ModelId host[]{{"large_loader", 12}, {}};
    const std::array<uintptr_t, 3> metadata{reinterpret_cast<uintptr_t>(fitted),
        reinterpret_cast<uintptr_t>(hitched), reinterpret_cast<uintptr_t>(host)};
    std::array<uintptr_t, 3> objects{1, 2, 3};
    world->at<uintptr_t>(world_machines_offset) = reinterpret_cast<uintptr_t>(objects.data());
    world->at<uintptr_t>(world_machines_count_offset) = objects.size();
    world->at<uintptr_t>(world_model_data_offset) = reinterpret_cast<uintptr_t>(metadata.data());
    world->at<uintptr_t>(world_model_data_count_offset) = metadata.size();
    read_deployed_model = [](uintptr_t site, size_t slot) { return models(site).at(slot) + sizeof(ModelId); };
    remove_sold_vehicle = [](uintptr_t, uint32_t) { assert(false); return false; };

    const uint8_t types[]{2, 2, 2};
    world->at<const uint8_t*>(owner_type_offset) = types;
    removal_mode = ToolRemoval::blocked;
    assert(sell_equipment(site, "bucket", 3011) == EquipmentSaleResult::tool_blocked);
    removal_mode = ToolRemoval::separate;
    assert(sell_equipment(site, "trailer", 15025) == EquipmentSaleResult::return_required);
    assert(world->balance() == 0 && owns_vehicle(site, "bucket") && owns_vehicle(site, "trailer"));
    assert((objects == std::array<uintptr_t, 3>{1, 2, 3}));

    assert(sell_equipment(site, "bucket", 3011) == EquipmentSaleResult::sold && !objects[0]);
    assert(world->balance() == 1204.40 && !owns_vehicle(site, "bucket") && owns_vehicle(site, "trailer"));
    objects[1] = 0;
    assert(sell_equipment(site, "trailer", 15025) == EquipmentSaleResult::sold);
    assert(world->balance() == 7214.40 && objects[2] == 3);
    assert(sell_equipment(site, "trailer", 15025) == EquipmentSaleResult::unowned);
    const auto snapshot = save<0>(*world);
    load_save(*world, snapshot);
    assert(!owns_vehicle(site, "bucket") && !owns_vehicle(site, "trailer"));
    read_deployed_model = nullptr;
    remove_sold_vehicle = nullptr;
    std::puts("Attachment sales clear deployed tools. Trailer sales still require return.");
}

void verify_starting_fleet(const std::filesystem::path& map = {}) {
    using namespace native_machines;
    struct Placement {
        ModelId model;
        std::array<uint8_t, placed_attachment_choice_offset - sizeof(ModelId)> before_choice{};
        ModelId choice{};
        std::array<uint8_t, placed_attachment_model_offset - placed_attachment_choice_offset - sizeof(ModelId)> before_attachment{};
        ModelId attachment{};
        std::array<uint8_t, placed_owned_offset - placed_attachment_model_offset - sizeof(ModelId)> settings{};
        uint8_t owned;

        Placement(ModelId model_id, uint8_t starts_owned, ModelId fitted = {})
            : model(model_id), attachment(fitted), owned(starts_owned) {}
    };
    static_assert(offsetof(Placement, choice) == placed_attachment_choice_offset);
    static_assert(offsetof(Placement, attachment) == placed_attachment_model_offset);
    static_assert(offsetof(Placement, owned) == placed_owned_offset);
    const std::array<Placement, 5> placements{{
        {{"cat285xe", 8}, 1, {"rock_bucket", 11}}, {{"cat285xe", 8}, 1}, {{"dozer", 5}, 0},
        {{"bucket", 6}, 1}, {{"loaded_tractor", 14}, 1}
    }};
    // The final slot is no longer placed, even though it has metadata.
    std::array<uintptr_t, placements.size()> machines{1, 2, 3, 4, 0}, metadata{};
    for (size_t i = 0; i < placements.size(); ++i) metadata[i] = reinterpret_cast<uintptr_t>(&placements[i]);

    Site world;
    world.set_map(map);
    world.balance() = 100;
    const auto site = world.address();
    world.at<uintptr_t>(world_machines_offset) = reinterpret_cast<uintptr_t>(machines.data());
    world.at<uintptr_t>(world_machines_count_offset) = machines.size();
    world.at<uintptr_t>(world_model_data_offset) = reinterpret_cast<uintptr_t>(metadata.data());
    world.at<uintptr_t>(world_model_data_count_offset) = metadata.size();
    const auto load_site_with_starting_fleet = [](uintptr_t active, uintptr_t fixture, uintptr_t resume, uintptr_t) {
        auto& world = *reinterpret_cast<Site*>(fixture);
        assert(active == world.address());
        if (resume) load_save(world, *reinterpret_cast<const std::vector<std::string>*>(resume));
        session->site = active;
        session->fresh_settings = false;
        if (ownership_active(active)) grant_starting_fleet(active);
    };

    *session = {};
    load_site_with_starting_fleet(site, reinterpret_cast<uintptr_t>(&world), 0, 0);
    finish_ownership_profile();
    assert(owned_units(site, "cat285xe") == 2 && world.balance() == 100);
    assert(deployed_units(site, "cat285xe") == 2);
    assert(owns_vehicle(site, "rock_bucket") && !owns_vehicle(site, "planing_bucket"));
    assert(!owns_vehicle(site, "dozer") && !owns_vehicle(site, "bucket") && !owns_vehicle(site, "loaded_tractor"));
    const auto snapshot = save<0>(world);
    const auto starter_prefix = map.empty() ? prefix : map_prefix;
    assert(std::count_if(snapshot.begin(), snapshot.end(), [starter_prefix](const std::string& record) {
        return record.compare(0, starter_prefix.size(), starter_prefix) == 0;
    }) == (map.empty() ? 0 : 2));
    if (map.empty()) {
        assert(profile_ownership(site, "cat285xe") == ProfileOwnership::owned);
        assert(profile_ownership(site, "rock_bucket") == ProfileOwnership::owned);
    }
    load_site_with_starting_fleet(site, reinterpret_cast<uintptr_t>(&world), reinterpret_cast<uintptr_t>(&snapshot), 0);
    assert(owns_vehicle(site, "cat285xe"));

    world.at<uint64_t>(dispatch_targets_offset) = UINT64_MAX;
    assert(owned_units(site, "cat285xe") == 2 && deployed_units(site, "cat285xe") == 2);
    machines[0] = machines[1] = 0;
    assert(sell_equipment(site, "cat285xe", 0) == EquipmentSaleResult::sold && owned_units(site, "cat285xe") == 1);
    assert(sell_equipment(site, "cat285xe", 1000) == EquipmentSaleResult::sold && world.balance() == 850);
    const auto sold_save = save<1>(world);
    // The base map still marks this vehicle Owned when the next save is loaded.
    machines[0] = 1;
    load_site_with_starting_fleet(site, reinterpret_cast<uintptr_t>(&world), reinterpret_cast<uintptr_t>(&sold_save), 0);
    assert(!owns_vehicle(site, "cat285xe") && owns_vehicle(site, "rock_bucket") && world.balance() == 850);
    if (map.empty()) {
        *session = {};
        load_site_with_starting_fleet(site, reinterpret_cast<uintptr_t>(&world), 0, 0);
        finish_ownership_profile();
        assert(!owns_vehicle(site, "cat285xe"));

        *session = {};
        session->fresh_settings = true;
        session->save_settings = SaveVehicleSettings{true, false};
        session->starting_equipment = {{"cat285xe", false}, {"dozer", true}, {"large_loader", true},
                                       {"bucket", true}, {"trailer", true}, {"bandvagn", true}};
        load_site_with_starting_fleet(site, reinterpret_cast<uintptr_t>(&world), reinterpret_cast<uintptr_t>(&snapshot), 0);
        assert(owns_vehicle(site, "dozer") && owns_vehicle(site, "large_loader"));
        assert(!owns_vehicle(site, "cat285xe") && !owns_vehicle(site, "rock_bucket"));
        assert(owns_vehicle(site, "bucket") && owns_vehicle(site, "trailer") && !owns_vehicle(site, "bandvagn"));
        assert(world.balance() == 850);
        const auto chosen = save<0>(world);
        load_site_with_starting_fleet(site, reinterpret_cast<uintptr_t>(&world), reinterpret_cast<uintptr_t>(&chosen), 0);
        assert(owns_vehicle(site, "dozer") && owns_vehicle(site, "large_loader"));
        assert(owns_vehicle(site, "bucket") && owns_vehicle(site, "trailer"));
        assert(sell_equipment(site, "large_loader", 1000) == EquipmentSaleResult::sold);
        const auto previous_reader = read_deployed_model;
        read_deployed_model = +[](uintptr_t site, size_t slot) { return models(site).at(slot); };
        assert(sell_equipment(site, "trailer", 1000) == EquipmentSaleResult::sold);
        read_deployed_model = previous_reader;
        const auto after_sale = save<1>(world);
        load_site_with_starting_fleet(site, reinterpret_cast<uintptr_t>(&world), reinterpret_cast<uintptr_t>(&after_sale), 0);
        assert(!owns_vehicle(site, "large_loader") && owns_vehicle(site, "dozer") && !owns_vehicle(site, "trailer"));

        *session = {};
        session->fresh_settings = true;
        session->save_settings = SaveVehicleSettings{true, false};
        session->starting_equipment = {{"rock_bucket", false}};
        load_site_with_starting_fleet(site, reinterpret_cast<uintptr_t>(&world), reinterpret_cast<uintptr_t>(&snapshot), 0);
        assert(owns_vehicle(site, "cat285xe") && !owns_vehicle(site, "rock_bucket"));

        *session = {};
        session->fresh_settings = true;
        session->save_settings = SaveVehicleSettings{false, true};
        session->starting_equipment = {{"cat285xe", false}, {"dozer", true}, {"trailer", true}};
        load_site_with_starting_fleet(site, reinterpret_cast<uintptr_t>(&world), reinterpret_cast<uintptr_t>(&snapshot), 0);
        assert(profile_ownership(site, "dozer") == ProfileOwnership::owned);
        assert(profile_ownership(site, "rock_bucket") == ProfileOwnership::owned);
        assert(profile_ownership(site, "trailer") == ProfileOwnership::owned);
        assert(profile_ownership(site, "large_loader") == ProfileOwnership::missing);
        std::puts("Selected starters grant once and honor the new save's isolated or shared fleet.");
    }
    std::puts(map.empty() ? "Editor-owned starter vehicle grant and save/sale lifecycle passed."
                          : "Editor-owned starter vehicles use the map-only fleet.");
}

void verify_save_vehicle_settings() {
    Site site;
    const auto world = site.address();
    site.balance() = 0;
    SaveVehicleSettings settings{true, false};
    settings.tuning.values[static_cast<size_t>(PriceControl::scale)] = 0;
    settings.tuning.values[static_cast<size_t>(PriceControl::engine_power)] = 0;
    const auto legacy_record = encode_vehicle_settings(settings);
    const auto legacy = decode_vehicle_settings(legacy_record);
    assert(legacy && !legacy->resale_percentage);
    settings.resale_percentage = 33;
    const auto record = encode_vehicle_settings(settings);
    assert(decode_vehicle_settings(record)->resale_percentage == 33);
    assert(!decode_vehicle_settings(record + ":1"));
    auto invalid_resale = record;
    const auto resale_at = vehicle_settings_prefix.size() + std::string_view("2:1:0:").size();
    invalid_resale.replace(resale_at, 2, "101");
    assert(!decode_vehicle_settings(invalid_resale));
    assert(!decode_vehicle_settings(record.substr(0, record.rfind(':'))));
    assert(!decode_vehicle_settings(std::string(vehicle_settings_prefix) + "2:1:0:1"));

    // Host New supplies the same map draft before the game sets the network role.
    *session = {};
    session->native_launch = session->fresh_settings = true;
    session->save_settings = settings;
    session->starting_equipment = {{"large_loader", true}, {"dozer", false}};
    load_save(site, {"paid_vehicles:2:73617665:dozer"}, false);
    session->fresh_settings = false;
    site.buffer[online_offset] = site.buffer[native_build::host_offset] = 1;
    finish_ownership_profile();
    assert(owns_vehicle(world, "large_loader") && !owns_vehicle(world, "dozer"));
    assert(saved_price_tuning(world)->values == settings.tuning.values && vehicle_resale_percentage(world) == 33);
    const auto hosted = save<0>(site);
    assert(hosted == save<1>(site));
    load_save(site, hosted);
    assert(owns_vehicle(world, "large_loader") && !owns_vehicle(world, "dozer"));
    assert(saved_price_tuning(world)->values == settings.tuning.values && vehicle_resale_percentage(world) == 33);
    std::puts("Host New starter choices, price tuning and resale rate survived a hosted reload.");
    site.buffer[online_offset] = site.buffer[native_build::host_offset] = 0;
    *session = {};
    session->fresh_settings = true;
    session->save_settings = settings;
    load_save(site, {encode_vehicle_settings({}), "paid_vehicles:2:73617665:dozer"});
    assert(saved_price_tuning(world)->values == settings.tuning.values && !owns_vehicle(world, "dozer"));
    session->fresh_settings = false;

    load_save(site, {record});
    assert(std::find(stock_applied.begin(), stock_applied.end(), record) == stock_applied.end());
    assert(saved_price_tuning(world) && saved_price_tuning(world)->values == settings.tuning.values);
    observe_vehicle_entry_site(world);
    assert(vehicle_resale_percentage(world) == 33);
    assert(vehicle_entry_session(world)->restrict_unowned);
    const int free_price = automatic_price(500, *saved_price_tuning(world));
    checkpoint_available = false;
    assert(free_price == 0 && buy_vehicle(world, "dozer", free_price) == PurchaseResult::bought);
    checkpoint_available = true;
    assert(site.balance() == 0);
    const auto snapshot = save<0>(site);
    assert(snapshot == save<1>(site));
    assert(std::count(snapshot.begin(), snapshot.end(), record) == 1);

    // A second save for the same map uses its own terrain fleet.
    load_save(site, {record});
    assert(!owns_vehicle(world, "dozer"));
    load_save(site, snapshot);
    assert(owns_vehicle(world, "dozer"));
    assert(saved_price_tuning(world)->values == settings.tuning.values);
    assert(vehicle_resale_percentage(world) == 33);
    site.at<uint64_t>(native_machines::dispatch_targets_offset) = UINT64_MAX;
    assert(sell_equipment(world, "dozer", 25813) == EquipmentSaleResult::sold);
    assert(site.balance() == 8518.29);

    load_save(site, {legacy_record});
    assert(ownership_active(world) && vehicle_resale_percentage(world) == default_resale_percentage);
    load_save(site, {});
    assert(!saved_price_tuning(world) && !owns_vehicle(world, "dozer"));
    observe_vehicle_entry_site(world);
    assert(!vehicle_entry_session(world)->restrict_unowned);
    load_save(site, {record, record});
    assert(!ownership_active(world) && !saved_price_tuning(world));
    save<0>(site, false);
    std::puts("New save fleet, access and pricing choices persist without leaking into other saves or the native profile.");
}

void verify_map_ownership(const PVOwnershipApi& ownership) {
    namespace fs = std::filesystem;
    wchar_t executable[MAX_PATH]{};
    const auto length = GetModuleFileNameW(nullptr, executable, MAX_PATH);
    assert(length && length < MAX_PATH);
    const auto profile_root = fs::path(executable).parent_path() / (L"ownership-maps-" + std::to_wstring(GetCurrentProcessId()));
    const auto sites = profile_root / L"Dirt Town/123/sites";
    assert(SetEnvironmentVariableW(L"APPDATA", profile_root.c_str()));
    const auto make_map = [&](const wchar_t* name, bool map_only) {
        const auto map = sites / name / fs::path(name).replace_extension(L".toml");
        fs::create_directories(map.parent_path());
        std::ofstream(map) << "name = 'Ownership fixture'\n";
        MapPricing pricing;
        pricing.map_only_ownership = map_only;
        save_map_pricing(map_pricing_path(map), pricing);
        return map;
    };
    const auto valley = make_map(L"Valley", true);
    const auto quarry = make_map(L"Quarry", true);
    const auto ridge = make_map(L"Ridge", true);
    const auto ordinary = make_map(L"Ordinary", false);
    const auto other_ordinary = make_map(L"Another ordinary map", false);
    MapPricing restricted;
    restricted.map_only_ownership = true;
    restricted.restrict_unowned_vehicle_access = true;
    restricted.resale_percentage = 40;
    save_map_pricing(map_pricing_path(valley), restricted);

    Site site;
    const auto active = site.address();
    site.balance() = 30000;
    site.set_map(valley);
    load_save(site, {"dozer", "paid_vehicles:1:dozer"});
    observe_vehicle_entry_site(active);
    assert(vehicle_entry_session(active)->restrict_unowned);
    assert(vehicle_resale_percentage(active) == 40);
    assert(ownership.get_owned(active, "dozer") == PV_OWNERSHIP_UNOWNED);
    assert(buy_vehicle(active, "cat285xe", 25000) == PurchaseResult::bought);
    assert(site.balance() == 5000);
    const auto valley_save = save<0>(site);
    load_save(site, valley_save);
    assert(ownership.get_owned(active, "cat285xe") == PV_OWNERSHIP_OWNED);
    assert(std::none_of(stock_applied.begin(), stock_applied.end(), paid_record));

    site.set_map(quarry);
    load_save(site, valley_save);
    observe_vehicle_entry_site(active);
    assert(!vehicle_entry_session(active)->restrict_unowned);
    assert(ownership.get_owned(active, "cat285xe") == PV_OWNERSHIP_UNOWNED);
    assert(ownership.get_owned(active, "dozer") == PV_OWNERSHIP_UNOWNED);
    assert(ownership.set_owned(active, "loaded_tractor", 1) == PV_OWNERSHIP_OWNED);
    const auto quarry_save = save<1>(site);

    site.set_map(ordinary);
    load_save(site, quarry_save);
    assert(ownership.get_owned(active, "dozer") == PV_OWNERSHIP_OWNED);
    assert(ownership.get_owned(active, "cat285xe") == PV_OWNERSHIP_UNOWNED);
    assert(ownership.get_owned(active, "loaded_tractor") == PV_OWNERSHIP_UNOWNED);
    assert(buy_vehicle(active, "large_loader", 1000) == PurchaseResult::bought);
    auto other_world = std::make_unique<Site>();
    other_world->set_map(other_ordinary);
    copy_profile(site, *other_world);
    load_save(*other_world, {});
    const auto other = other_world->address();
    assert(owns_vehicle(other, "large_loader") && owns_vehicle(other, "dozer"));
    assert(!owns_vehicle(other, "cat285xe") && !owns_vehicle(other, "loaded_tractor"));
    assert(buy_vehicle(other, "large_loader", 1000) == PurchaseResult::insufficient_funds);
    other_world->at<uint64_t>(native_machines::dispatch_targets_offset) = UINT64_MAX;
    assert(sell_equipment(other, "large_loader", 1000) == EquipmentSaleResult::sold);
    copy_profile(*other_world, site);
    auto older_ordinary_save = quarry_save;
    older_ordinary_save.push_back("paid_vehicles:1:large_loader");
    load_save(site, older_ordinary_save);
    assert(!owns_vehicle(active, "large_loader") && owns_vehicle(active, "dozer"));
    std::puts("Ordinary sites share purchases and sales without importing map-only or retired equipment.");

    site.set_map(valley);
    save_map_pricing(map_pricing_path(valley), {});
    load_save(site, quarry_save);
    assert(ownership.get_owned(active, "dozer") == PV_OWNERSHIP_OWNED);
    assert(ownership.get_owned(active, "cat285xe") == PV_OWNERSHIP_UNOWNED);
    const auto disabled_save = save<0>(site);
    MapPricing isolated;
    isolated.map_only_ownership = true;
    save_map_pricing(map_pricing_path(valley), isolated);
    load_save(site, disabled_save);
    assert(ownership.get_owned(active, "cat285xe") == PV_OWNERSHIP_OWNED);
    assert(ownership.get_owned(active, "loaded_tractor") == PV_OWNERSHIP_UNOWNED);
    assert(ownership.get_owned(active, "dozer") == PV_OWNERSHIP_UNOWNED);
    std::puts("Map-only ownership, save transfer, legacy ownership, and toggle reload passed.");
    verify_starting_fleet(valley);

    isolated.ownership_group = "0123456789abcdef0123456789abcdef";
    save_map_pricing(map_pricing_path(valley), isolated);
    save_map_pricing(map_pricing_path(quarry), isolated);
    save_map_pricing(map_pricing_path(ridge), isolated);
    if constexpr (!framework::release_features::linked_maps) {
        const std::string old_run = "paid_vehicles:run1:" + isolated.ownership_group +
                                    ":11111111111111111111111111111111:1";
        const std::string old_deployment = "paid_vehicles:deployed1:" + isolated.ownership_group + ":cat285xe:2";
        auto old_save = valley_save;
        old_save.insert(old_save.end(), {old_run, old_deployment});
        load_save(site, old_save);
        assert(ownership.get_owned(active, "cat285xe") == PV_OWNERSHIP_OWNED);
        assert(session->group.empty() && !session->run);
        assert(std::none_of(stock_applied.begin(), stock_applied.end(), paid_record));
        const auto updated = save<0>(site);
        assert(std::count(updated.begin(), updated.end(), old_run) == 1);
        assert(std::count(updated.begin(), updated.end(), old_deployment) == 1);
        site.set_map(quarry);
        load_save(site, updated);
        assert(ownership.get_owned(active, "cat285xe") == PV_OWNERSHIP_UNOWNED);
        assert(session->group.empty() && !session->run);
        std::puts("Legacy linked metadata survives saving and each map uses its own terrain fleet.");
        return;
    }
    next_node = +[](uintptr_t node) { return test_group_neighbor(node, 1); };
    previous_node = +[](uintptr_t node) { return test_group_neighbor(node, -1); };
    unlink_node = &unlink_for_test;
    is_saved_spawn = [](uintptr_t site, size_t slot) {
        return (*reinterpret_cast<const uint8_t* const*>(site + fixture_spawned))[slot] != 0;
    };
    vehicle_player = [](uintptr_t site, size_t slot) -> int32_t {
        return (*reinterpret_cast<const uint8_t* const*>(site + fixture_owners))[slot];
    };

    Site linked_a, linked_b, reloaded;
    linked_a.set_map(valley);
    linked_a.balance() = 10000;
    load_save(linked_a, valley_save, false);
    assert(!ownership_active(linked_a.address()));
    finish_ownership_profile();
    assert(owns_vehicle(linked_a.address(), "cat285xe"));
    assert(!owns_vehicle(linked_a.address(), "dozer")); // The legacy ordinary fleet stays separate.
    assert(buy_vehicle(linked_a.address(), "dozer", 4000) == PurchaseResult::bought);
    assert(linked_a.balance() == 6000);
    FleetRoster roster_a(linked_a);
    roster_a.placed = {1, 0, 0, 0};
    track_linked_vehicles(linked_a.address());
    assert(session->deployments.at("cat285xe").map == *session->scope);
    auto saved_a = save<0>(linked_a);
    assert(std::any_of(saved_a.begin(), saved_a.end(), [](std::string_view row) {
        return row.substr(0, snapshot_prefix.size()) == snapshot_prefix;
    }));

    // The native profile carries both class records and credits between independent terrain saves.
    const auto carry_profile = [](Site& from, Site& to) {
        copy_profile(from, to);
        to.balance() = from.balance();
        finish_ownership_profile();
    };
    linked_b.set_map(quarry);
    load_save(linked_b, {});
    carry_profile(linked_a, linked_b);
    assert(owns_vehicle(linked_b.address(), "cat285xe") && owns_vehicle(linked_b.address(), "dozer"));
    assert(linked_b.balance() == 6000);
    assert(buy_vehicle(linked_b.address(), "dozer", 4000) == PurchaseResult::owned);
    FleetRoster roster_b(linked_b);
    track_linked_vehicles(linked_b.address());
    assert(session->deployments.at("cat285xe").map != *session->scope);
    roster_b.placed[0] = 2;
    linked_b.at<uint64_t>(native_machines::dispatch_targets_offset) = 0;
    track_linked_vehicles(linked_b.address());
    assert(session->deployments.at("cat285xe").map != *session->scope);
    linked_b.at<uint64_t>(native_machines::dispatch_targets_offset) = UINT64_MAX;
    track_linked_vehicles(linked_b.address());
    assert(session->deployments.at("cat285xe").map == *session->scope);
    assert(session->deployments.at("cat285xe").revision == 2);
    const auto saved_b = save<0>(linked_b);

    reloaded.set_map(valley);
    FleetRoster old_roster(reloaded);
    old_roster.placed = {3, 4, 5, 0};
    load_save(reloaded, saved_a);
    carry_profile(linked_b, reloaded);
    block_stale_removal = true;
    track_linked_vehicles(reloaded.address());
    assert(stale_linked_vehicle(reloaded.address(), 0) && old_roster.placed[0] == 3);
    block_stale_removal = false;
    session->next_cleanup_attempt = 0;
    track_linked_vehicles(reloaded.address());
    assert((old_roster.placed == std::array<uintptr_t, 4>{0, 4, 5, 0}));
    const auto depot_balance = linked_b.balance();
    load_save(linked_b, saved_b);
    finish_ownership_profile();
    track_linked_vehicles(linked_b.address());
    assert(roster_b.placed[0] == 2 && !stale_linked_vehicle(linked_b.address(), 0));
    station_return_refusal = [](uintptr_t, uint32_t, uint32_t) -> const char* { return nullptr; };
    remove_sold_vehicle = [](uintptr_t site, uint32_t slot) {
        reinterpret_cast<uintptr_t*>(native_machines::roster(site).first)[slot] = 0;
        return true;
    };
    assert(sell_equipment(linked_b.address(), "cat285xe", 4000) == EquipmentSaleResult::sold);
    assert(!roster_b.placed[0] && linked_b.balance() == depot_balance + 3000);
    assert(sell_equipment(linked_b.address(), "cat285xe", 4000) == EquipmentSaleResult::unowned);

    const auto stale = profile_record("cat285xe", true);
    stock_collected.push_back(stale);
    const auto saved_on_b = save<0>(linked_b);
    assert(std::find(saved_on_b.begin(), saved_on_b.end(), stale) == saved_on_b.end());
    stock_collected.pop_back();
    auto old_terrain = saved_a;
    old_terrain.push_back(stale);
    old_roster.placed[0] = 3;
    load_save(reloaded, old_terrain);
    assert(std::none_of(stock_applied.begin(), stock_applied.end(), paid_record));
    carry_profile(linked_b, reloaded);
    assert(!owns_vehicle(reloaded.address(), "cat285xe"));
    assert(owns_vehicle(reloaded.address(), "dozer") && reloaded.balance() == 9000);
    track_linked_vehicles(reloaded.address());
    assert((old_roster.placed == std::array<uintptr_t, 4>{0, 4, 5, 0}));

    Site old_ridge;
    old_ridge.set_map(ridge);
    FleetRoster ridge_roster(old_ridge);
    ridge_roster.placed = {6, 7, 8, 9};
    load_save(old_ridge, {});
    carry_profile(reloaded, old_ridge);
    assert(buy_vehicle(old_ridge.address(), "cat285xe", 4000) == PurchaseResult::bought);
    track_linked_vehicles(old_ridge.address());
    assert((ridge_roster.placed == std::array<uintptr_t, 4>{0, 7, 8, 9}));
    assert(owns_vehicle(old_ridge.address(), "cat285xe") && old_ridge.balance() == 5000);

    Site outsider;
    outsider.set_map(ordinary);
    load_save(outsider, {});
    carry_profile(reloaded, outsider);
    assert(!owns_vehicle(outsider.address(), "dozer"));
    std::puts("Linked deployments transfer between maps and sold vehicles are removed from old saves after repurchase.");

    // Start on an empty member without loading the map that defines the starters.
    isolated.ownership_group = "9a23456789abcdef0123456789abcdef";
    save_map_pricing(map_pricing_path(valley), isolated);
    save_map_pricing(map_pricing_path(quarry), isolated);
    std::ofstream(quarry) << R"(recipe = [
      { tool = "spawn", machine = "large_loader", own = "owned" },
      { tool = "spawn", machine = "large_loader_2", own = "owned", attachment = "loader_rock_bucket" },
      { tool = "spawn", machine = "large_loader_3", own = "owned", attachment = "loader_planing_bucket" },
      { tool = "spawn", machine = "large_loader_3", own = "owned", attachment = "none" },
      { tool = "spawn", machine = "large_loader_4", own = "owned", attachment = "loader_planing_bucket" },
      { tool = "spawn_delete", machine = "large_loader_4" },
      { tool = "spawn", machine = "excavator", own = "unowned", attachment = "planing" },
    ])";
    Site empty;
    empty.set_map(valley);
    empty.balance() = 900;
    load_save(empty, {});
    finish_ownership_profile();
    assert(owns_vehicle(empty.address(), "large_loader"));
    assert(owns_vehicle(empty.address(), "large_bucket") && owns_vehicle(empty.address(), "loader_rock_bucket"));
    assert(!owns_vehicle(empty.address(), "loader_planing_bucket") && !owns_vehicle(empty.address(), "planing_bucket"));
    assert(empty.balance() == 900);

    auto legacy = std::make_unique<Site>();
    legacy->set_map(valley);
    load_save(*legacy, {});
    const auto old_loader = std::string(group_prefix) + isolated.ownership_group + ":large_loader:1";
    const NativeString old_record{old_loader.data(), old_loader.size(), {}};
    insert_for_test(legacy->set(), &old_record);
    finish_ownership_profile();
    assert(owns_vehicle(legacy->address(), "large_bucket") && owns_vehicle(legacy->address(), "loader_rock_bucket"));

    load_save(empty, {});
    finish_ownership_profile();
    assert(set_vehicle_owned(empty.address(), "loader_rock_bucket", false));
    const auto empty_snapshot = save<0>(empty);
    load_save(empty, empty_snapshot);
    finish_ownership_profile();
    assert(owns_vehicle(empty.address(), "large_bucket") && !owns_vehicle(empty.address(), "loader_rock_bucket"));
    std::puts("Linked starter grants include the configured attachment and honor explicit revocations.");

    std::ofstream(valley) << R"(recipe = [{ tool = "spawn", machine = "dozer", own = "owned" }])";
    std::ofstream(quarry) << R"(recipe = [
      { tool = "spawn", machine = "dozer", own = "owned" },
      { tool = "spawn", machine = "cat285xe", own = "owned" },
    ])";
    auto starter_site_a = std::make_unique<Site>();
    auto starter_site_b = std::make_unique<Site>();
    auto& starter_a = *starter_site_a;
    auto& starter_b = *starter_site_b;
    starter_a.set_map(valley);
    starter_b.set_map(quarry);
    FleetRoster starter_roster_a(starter_a), starter_roster_b(starter_b);
    auto starter_dozer_b = starter_roster_b.dozer;
    starter_dozer_b.starts_owned = starter_roster_a.dozer.starts_owned = starter_roster_b.cat.starts_owned = 1;
    starter_roster_b.models[1] = reinterpret_cast<uintptr_t>(&starter_roster_b.dozer);
    starter_roster_b.models[3] = reinterpret_cast<uintptr_t>(&starter_dozer_b);
    starter_roster_a.placed[3] = 1;
    starter_roster_b.placed = {0, 2, 3, 4};
    starter_roster_a.spawned[3] = starter_roster_b.spawned[2] = starter_roster_b.spawned[3] = 0;

    load_save(starter_b, {});
    finish_ownership_profile();
    track_linked_vehicles(starter_b.address());
    assert(owns_vehicle(starter_b.address(), "dozer") && owns_vehicle(starter_b.address(), "cat285xe"));
    assert((starter_roster_b.placed == std::array<uintptr_t, 4>{0, 2, 3, 4}));
    const auto pre_sale = save<0>(starter_b);

    load_save(starter_a, {});
    carry_profile(starter_b, starter_a);
    assert(sell_equipment(starter_a.address(), "dozer", 4000) == EquipmentSaleResult::sold);
    assert(!starter_roster_a.placed[3] && starter_a.balance() == 3000);
    assert(sell_equipment(starter_a.address(), "dozer", 4000) == EquipmentSaleResult::unowned);
    const auto sale = std::string(sale_prefix) + isolated.ownership_group + ":dozer";
    assert(class_node(starter_a.set(), sale.data(), sale.size()));
    stock_collected.push_back(sale);
    const auto after_sale = save<0>(starter_a);
    assert(std::find(after_sale.begin(), after_sale.end(), sale) == after_sale.end());
    stock_collected.pop_back();

    // A repurchase and a new dispatch replace the deployment while the other map is unloaded.
    track_linked_vehicles(starter_a.address());
    assert(buy_vehicle(starter_a.address(), "dozer", 2000) == PurchaseResult::bought);
    starter_roster_a.models[0] = reinterpret_cast<uintptr_t>(&starter_roster_a.dozer);
    starter_roster_a.placed[0] = 5;
    track_linked_vehicles(starter_a.address());
    assert(session->deployments.at("dozer").map == *session->scope);
    assert(starter_roster_a.placed[0] == 5);

    load_save(starter_b, pre_sale);
    carry_profile(starter_a, starter_b);
    assert(owns_vehicle(starter_b.address(), "dozer"));
    block_stale_removal = true;
    track_linked_vehicles(starter_b.address());
    assert(stale_linked_vehicle(starter_b.address(), 3) && starter_roster_b.placed[3] == 4);
    block_stale_removal = false;
    session->next_cleanup_attempt = 0;
    track_linked_vehicles(starter_b.address());
    assert((starter_roster_b.placed == std::array<uintptr_t, 4>{0, 2, 3, 0}));
    assert(starter_b.balance() == 1000);
    std::puts("A linked sale clears duplicate starter placements after reload, including after repurchase and dispatch.");

    if constexpr (framework::release_features::linked_maps) {
        const auto run_one = linked_runs::create(valley, isolated.ownership_group);
        const auto run_two = linked_runs::create(quarry, isolated.ownership_group);
        assert(run_one.number == 1 && run_two.number == 2 && run_one.id != run_two.id);
        const auto runs = linked_runs::list(quarry, isolated.ownership_group);
        assert(runs.size() == 2 && runs.front().id == run_one.id);
        linked_runs::select_pending(quarry, runs.front());
        const auto opened = linked_runs::take_pending(quarry, isolated.ownership_group);
        assert(opened && opened->id == run_one.id);
        assert(!linked_runs::take_pending(quarry, isolated.ownership_group));

        load_save(starter_a, {linked_runs::encode(run_one)});
        carry_profile(starter_b, starter_a);
        assert(sell_equipment(starter_a.address(), "dozer", 4000) == EquipmentSaleResult::sold);
        const auto run_one_save = save<0>(starter_a);
        assert(std::count(run_one_save.begin(), run_one_save.end(), linked_runs::encode(run_one)) == 1);
        assert(std::none_of(stock_applied.begin(), stock_applied.end(), paid_record));
        load_save(starter_b, {linked_runs::encode(run_two)});
        carry_profile(starter_a, starter_b);
        assert(owns_vehicle(starter_b.address(), "dozer"));
        load_save(starter_b, run_one_save);
        finish_ownership_profile();
        assert(!owns_vehicle(starter_b.address(), "dozer"));

        const auto synthetic_save = profile_root / L"run-marker.save";
        const auto marker = linked_runs::encode(run_one);
        std::ofstream output(synthetic_save, std::ios::binary);
        output << "DIGSAVEG" << std::string(32, '\0') << static_cast<char>(marker.size()) << marker;
        output.close();
        const auto read_run = linked_runs::saved_run(synthetic_save);
        assert(read_run && read_run->id == run_one.id && read_run->number == run_one.number);
        std::puts("Linked run IDs persist across saves and keep ownership and sales separate between runs.");
    }
}
} // namespace

EquipmentKind station_equipment_kind(std::string_view id) {
    if (id == "dozer" || id == "hooklift" || id == "hauler" || id == "cat285xe" || id == "loaded_tractor" ||
        id == "large_loader" || id == "excavator" || id == "bandvagn") return EquipmentKind::vehicle;
    if (id == "tiltrotator" || id == "bucket" || id == "large_bucket" || id == "rock_bucket" || id == "planing_bucket" ||
        id == "loader_rock_bucket" || id == "loader_planing_bucket") return EquipmentKind::attachment;
    if (id == "trailer") return EquipmentKind::trailer;
    return EquipmentKind::none;
}

bool station_equipment_dispatchable(std::string_view id) {
    return id != "bandvagn" && id != "unreleased_attachment" && id != "unreleased_trailer";
}

bool remove_stale_linked_vehicle(uintptr_t site, uint32_t slot) {
    if (block_stale_removal) return false;
    reinterpret_cast<uintptr_t*>(native_machines::roster(site).first)[slot] = 0;
    return true;
}

ToolRemoval tool_removal(uintptr_t, uint32_t, uint32_t vehicle) {
    return vehicle == UINT32_MAX && removal_mode != ToolRemoval::blocked ? ToolRemoval::separate : removal_mode;
}
bool remove_sale_tool(uintptr_t site, uint32_t tool) {
    if (refuse_tool) return false;
    reinterpret_cast<uintptr_t*>(native_machines::roster(site).first)[tool] = 0;
    return true;
}

int main() {
    fitted_slot = [](uintptr_t, int32_t host) { return host == 0 ? attached : -1; };
    excavator_body = [](uintptr_t, uintptr_t machine) { return machine == 99 ? machine : uintptr_t{}; };
    rotator = [](uintptr_t) -> uintptr_t { return has_rotator; };
    rotator_refusal = [](uintptr_t, uintptr_t) -> const char* { return nullptr; };
    set_rotator = [](uintptr_t, uintptr_t, bool enabled) { has_rotator = enabled; };
    owner_root = [](uintptr_t, size_t slot) { return slot; };
    vehicle_player = [](uintptr_t site, size_t) { return static_cast<int32_t>(native_machines::local_player(site)); };
    find_native = &find_for_test;
    insert_native = &insert_for_test;
    destroy_native_string = destroy_string_for_test;
    delete_native = delete_for_test;
    next_node = +[](uintptr_t node) { return test_group_neighbor(node, 1); };
    previous_node = +[](uintptr_t node) { return test_group_neighbor(node, -1); };
    unlink_node = &unlink_for_test;
    const auto runtime = test_runtime();
    save_api = &runtime;
    wallet_scope = [](const char*, uint32_t* scope) -> int32_t {
        *scope = fixture_wallet;
        return SM_OK;
    };
    MLApi loader_api{};
    loader_api.HookCall = [](const char*, uint32_t call, uint32_t target, void* replacement, void** original) {
        assert(target == 0xD553B0 && (call == 0x10A3572 || call == 0xC26B81));
        assert(replacement == (call == 0xC26B81 ? reinterpret_cast<void*>(&station_receipt<true>)
                                                : reinterpret_cast<void*>(&station_receipt<false>)));
        *original = reinterpret_cast<void*>(&receive_for_test);
        return 1;
    };
    managed_launch=true;
    set_sale_polling(true);
    enable_ownership(loader_api);
    Session current;
    session = &current;

    const std::string leaked = "paid_vehicles:1:dozer";
    const std::string parcel = "land_ownership:profile1:30:2:1";
    const std::string mission = "dynamic_missions:2:9:accepted";
    const std::string payout = "dynamic_missions:2:9:payout:6500";
    Site original;
    saved_rows[original.set()] = {"dozer", "bucket", "trailer", leaked, parcel};
    original.balance() = 50000;
    finish_ownership_profile();
    assert(!owns_vehicle(original.address(), "dozer"));
    assert(buy_vehicle(original.address(), "dozer", 100000) == PurchaseResult::insufficient_funds);
    assert(original.balance() == 50000);

    assert(buy_vehicle(original.address(), "cat285xe", 25812) == PurchaseResult::bought);
    assert(original.balance() == 24188);
    assert(saved_rows[original.set()].count("cat285xe") == 1);
    assert(!saved_rows[original.set()].count("paid_vehicles:1:cat285xe"));
    assert(buy_vehicle(original.address(), "cat285xe", 25812) == PurchaseResult::insufficient_funds);
    assert(original.balance() == 24188);
    assert(buy_vehicle(original.address(), "bucket", 3000) == PurchaseResult::bought);
    assert(buy_vehicle(original.address(), "trailer", 15000) == PurchaseResult::bought);
    assert(original.balance() == 6188);

    stock_collected = {"cat285xe", "bucket", "trailer", leaked, parcel, mission, payout, profile_record("cat285xe", true)};
    auto snapshot = save<0>(original);
    assert(snapshot == save<1>(original));
    assert((snapshot == std::vector<std::string>{"cat285xe", "bucket", "trailer", parcel, mission, payout, "paid_vehicles:placed1:-"}));
    assert(saved_rows[original.set()].count(leaked) && saved_rows[original.set()].count(parcel));
    stock_collect_ok = false;
    assert(save<1>(original, false).empty());
    stock_collect_ok = true;

    Site reloaded;
    reloaded.balance() = original.balance();
    copy_profile(original, reloaded);
    load_save(reloaded, snapshot);
    assert((stock_applied == std::vector<std::string>{"cat285xe", "bucket", "trailer", parcel, mission, payout}));
    assert(owns_vehicle(reloaded.address(), "cat285xe"));
    assert(!owns_vehicle(reloaded.address(), "dozer"));
    assert(owns_vehicle(reloaded.address(), "bucket"));
    assert(owns_vehicle(reloaded.address(), "trailer"));
    assert(reloaded.balance() == 6188);

    Site another_save;
    another_save.balance() = 30000;
    load_save(another_save, {"dozer", parcel, mission, payout});
    assert(!owns_vehicle(another_save.address(), "cat285xe"));
    assert(!owns_vehicle(another_save.address(), "bucket"));
    assert(!owns_vehicle(another_save.address(), "trailer"));
    block_insert = true;
    assert(buy_vehicle(another_save.address(), "cat285xe", 25812) == PurchaseResult::unavailable);
    assert(another_save.balance() == 30000);
    block_insert = false;
    another_save.buffer[online_offset] = 1;
    assert(buy_vehicle(another_save.address(), "cat285xe", 25812) == PurchaseResult::unavailable);
    assert(another_save.balance() == 30000);

    assert(PVGetOwnershipApi(0) == nullptr && PVGetOwnershipApi(2) == nullptr);
    const auto* api = PVGetOwnershipApi(PV_OWNERSHIP_API_V1);
    assert(api && api->version == PV_OWNERSHIP_API_V1 && api->size == sizeof(*api));
    assert(api->get_owned(0, "dozer") == PV_OWNERSHIP_UNAVAILABLE);
    assert(api->get_owned(another_save.address(), "dozer") == PV_OWNERSHIP_UNAVAILABLE);
    assert(api->set_owned(another_save.address(), "dozer", 1) == PV_OWNERSHIP_UNAVAILABLE);
    load_save(reloaded, snapshot);
    assert(api->get_owned(reloaded.address(), "pipe") == PV_OWNERSHIP_UNKNOWN_ITEM);
    assert(api->get_owned(reloaded.address(), nullptr) == PV_OWNERSHIP_UNKNOWN_ITEM);

    const auto saved_balance = reloaded.balance();
    assert(api->get_owned(reloaded.address(), "dozer") == PV_OWNERSHIP_UNOWNED);
    assert(api->set_owned(reloaded.address(), "dozer", 1) == PV_OWNERSHIP_OWNED);
    assert(api->set_owned(reloaded.address(), "dozer", 1) == PV_OWNERSHIP_OWNED);
    assert(api->set_owned(reloaded.address(), "bucket", 0) == PV_OWNERSHIP_UNOWNED);
    assert(api->set_owned(reloaded.address(), "bucket", 0) == PV_OWNERSHIP_UNOWNED);
    assert(saved_rows[reloaded.set()].count("bucket") == 1);
    assert(reloaded.balance() == saved_balance);

    copy_profile(reloaded, original);
    load_save(original, save<0>(reloaded));
    assert(api->get_owned(original.address(), "dozer") == PV_OWNERSHIP_OWNED);
    assert(api->get_owned(original.address(), "bucket") == PV_OWNERSHIP_UNOWNED);
    assert(api->get_owned(original.address(), "trailer") == PV_OWNERSHIP_OWNED);
    assert(api->set_owned(original.address(), "bucket", 1) == PV_OWNERSHIP_OWNED);

    static Catalog prices{{{"test", "cat285xe", "Loader", "test", "loader", 25812}},
                          {}, {{"vanilla/truck", 6200}}};
    read_station = [](StationCatalog* catalog) -> void* {
        static const StationRow rows[]{
            {"dozer", nullptr, 0, 0x100}, {"truck", nullptr, 0, 0x100},
            {"bucket", nullptr, 0, 0x101}, {"feeder", nullptr, 0, 0x100},
            {"cat285xe", nullptr, 0, 0x100}, {"bandvagn", nullptr, 0, 0x100}
        };
        *catalog = {rows, std::size(rows)};
        return catalog;
    };
    read_prices = [](uintptr_t site) -> const Catalog& {
        assert(site);
        return prices;
    };
    stock_count = 4;
    struct Access { int price; bool owned, affordable, stock; };
    std::map<std::string, Access> offers;
    const auto visit = [](const PVVehicleOffer* offer, void* user) {
        static_cast<std::map<std::string, Access>*>(user)->emplace(offer->item_id,
            Access{offer->price, offer->owned != 0, offer->affordable != 0, offer->stock != 0});
    };
    assert(api->visit_vehicles(original.address(), visit, &offers) == PV_VISIT_OK);
    assert(offers.size() == 4 && !offers.count("bucket") && !offers.count("bandvagn"));
    assert(offers.at("dozer").owned && !offers.at("dozer").affordable && offers.at("dozer").stock);
    assert(offers.at("cat285xe").owned && !offers.at("cat285xe").stock);
    assert(offers.at("truck").price == 6200 && !offers.at("truck").affordable);
    original.balance() = 6200;
    offers.clear();
    assert(api->visit_vehicles(original.address(), visit, &offers) == PV_VISIT_OK);
    assert(!offers.at("truck").owned && offers.at("truck").affordable && original.balance() == 6200);
    original.balance() = 70000;
    offers.clear();
    assert(api->visit_vehicles(original.address(), visit, &offers) == PV_VISIT_OK);
    assert(offers.at("feeder").price == 70000 && offers.at("feeder").affordable);
    prices.tuning.values[static_cast<size_t>(PriceControl::scale)] = 1.5;
    ++prices.revision;
    prices.entries.front().price = 38718;
    offers.clear();
    assert(api->visit_vehicles(original.address(), visit, &offers) == PV_VISIT_OK);
    assert(offers.at("feeder").price == 105000 && !offers.at("feeder").affordable);
    assert(offers.at("truck").price == 6200 && offers.at("truck").affordable);
    assert(offers.at("cat285xe").price == 38718 && offers.at("cat285xe").owned);
    for (const auto* id : {"bandvagn", "unreleased_attachment", "unreleased_trailer"}) {
        assert(buy_vehicle(original.address(), id, 34000) == PurchaseResult::unavailable);
        assert(original.balance() == 70000 && !owns_vehicle(original.address(), id));
    }
    assert(api->visit_vehicles(another_save.address(), visit, &offers) == PV_OWNERSHIP_UNAVAILABLE);
    load_save(original, {"paid_vehicles:1:invalid/id"});
    assert(api->get_owned(original.address(), "dozer") == PV_OWNERSHIP_UNAVAILABLE);
    save<0>(original, false);
    auto previous_purchase = std::make_unique<Site>();
    load_save(*previous_purchase, {"paid_vehicles:1:bandvagn"});
    previous_purchase->at<uint64_t>(native_machines::dispatch_targets_offset) = UINT64_MAX;
    assert(sell_equipment(previous_purchase->address(), "bandvagn", 34000) == EquipmentSaleResult::sold);
    assert(previous_purchase->balance() == 25500 && !owns_vehicle(previous_purchase->address(), "bandvagn"));
    verify_vehicle_entry(*api);
    verify_vehicle_sale(*api);
    verify_legacy_placements();
    verify_inactive_placements();
    verify_personal_fleets();
    verify_shared_hauler_starter();
    verify_loadout_ownership();
    verify_quantities(false);
    verify_quantities(true);
    verify_attachment_sales(false, false);
    verify_attachment_sales(true, true);
    verify_depot_sales();
    verify_starting_fleet();
    verify_save_vehicle_settings();
    verify_map_ownership(*api);
}
