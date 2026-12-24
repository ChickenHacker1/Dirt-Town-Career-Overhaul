// Test DLL. Link the production provider, shop accounting and placed-vehicle
// APIs against a synthetic station and world. Never call into the mapped game.
#include <cassert>
#include "../ownership.cpp"
#include "../ownership_api.cpp"
#include "../vehicle_entry.cpp"

EquipmentKind station_equipment_kind(std::string_view id) {
    return id == "dozer" || id == "hauler" ? EquipmentKind::vehicle : EquipmentKind::none;
}
bool station_equipment_dispatchable(std::string_view id) { return station_equipment_kind(id) != EquipmentKind::none; }
bool remove_stale_linked_vehicle(uintptr_t,uint32_t) { return false; }
ToolRemoval tool_removal(uintptr_t,uint32_t,uint32_t) { return ToolRemoval::blocked; }
bool remove_sale_tool(uintptr_t,uint32_t) { return false; }

static int attempts;
static uintptr_t machine;
static std::set<std::string> classes;
extern "C" __declspec(dllexport) void BindWorld(const MLApi* ml) {
    assert(initialize_ownership(*ml));
    ready = true;
    read_deployed_model = nullptr;
    find_native = [](uintptr_t set,const char* text,size_t size) -> uintptr_t {
        return classes.count(std::string(text,size)) ? 1 : set+tree_header_offset;
    };
    insert_native = [](uintptr_t,const NativeString* row) {
        assert(std::string_view(row->data,row->size).find("paid_vehicles:")==std::string_view::npos);
        classes.emplace(row->data,row->size);
    };
    is_saved_spawn = [](uintptr_t,size_t) { return true; };
    entry::installed = true;
    entry::loader = ml;
    entry::spawn_native = [](entry::SpawnResult* result,uintptr_t,const entry::SpawnRequest* request) {
        assert(std::string_view(request->name.data,request->name.length)=="dm_10");
        assert(std::string_view(request->model.data,request->model.length)=="dozer");
        assert(request->x==48 && request->z==88 && request->yaw==90 && !machine);
        if (++attempts > 1) machine=42;
        return result;
    };
}
extern "C" __declspec(dllexport) int World(uintptr_t site, int op) {
    static struct Model {
        native_machines::ModelId id{"dozer",5};
        char rest[256]{};
    } model;
    static uintptr_t metadata=reinterpret_cast<uintptr_t>(&model);
    using namespace native_machines;
    switch (op) {
    case 0:
        *reinterpret_cast<uintptr_t*>(site+world_machines_offset)=reinterpret_cast<uintptr_t>(&machine);
        *reinterpret_cast<uintptr_t*>(site+world_machines_count_offset)=1;
        *reinterpret_cast<uintptr_t*>(site+world_model_data_offset)=reinterpret_cast<uintptr_t>(&metadata);
        *reinterpret_cast<uintptr_t*>(site+world_model_data_count_offset)=1;
        *reinterpret_cast<int*>(site+entry::terrain_rect_offset+8)=128;
        *reinterpret_cast<int*>(site+entry::terrain_rect_offset+12)=128;
        *reinterpret_cast<float*>(site+entry::terrain_cell_size_offset)=1;
        *reinterpret_cast<uint64_t*>(site+dispatch_targets_offset)=UINT64_MAX;
        observe_vehicle_entry_site(site);
        return ownership_active(site);
    case 1: return attempts;
    case 2: return session && session->entry.placed_overrides.count({"dozer","dm_10"});
    case 3: return buy_vehicle(site,"hauler",100)==PurchaseResult::bought;
    case 4: return owned_units(site,"hauler");
    case 5: return vehicle_resale_percentage(site);
    case 6: return sell_equipment(site,"hauler",100)==EquipmentSaleResult::sold;
    case 7: return placed_vehicle_api_available(site);
    case 8: return owns_vehicle(site,"dozer");
    case 9: return set_vehicle_owned(site,"hauler",true);
    case 10: return equipment_sale_quote(site,"hauler",100,UINT32_MAX,{}).status==EquipmentSaleResult::checkpoint_required;
    }
    return -1;
}
extern "C" __declspec(dllexport) const char* IsolatedSettings() {
    SaveVehicleSettings settings{true,false};
    settings.resale_percentage=42;
    static const auto text=encode_vehicle_settings(settings);
    return text.c_str();
}
