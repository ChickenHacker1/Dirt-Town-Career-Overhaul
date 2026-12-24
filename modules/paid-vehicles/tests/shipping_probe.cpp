#include <modloader.h>
#include "../catalog.hpp"
#include "../package/paid_vehicles/paid_vehicles_api.h"
#include "../../save-manager/package/save_manager/save_manager_api.h"
#include "../framework/gui/new_save_api.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <string_view>

namespace {
namespace fs = std::filesystem;
const uint8_t* game;
struct Hook { uint32_t target; void* newest; };
std::map<uint32_t, Hook> chain;
std::map<std::string, size_t> registrations;
std::map<std::string, size_t> subscriptions;
std::string_view setting_disabled;
int tuning_creation_warnings;

void log(const char* mod, const char* format, ...) {
    char message[4096]{};
    va_list args;
    va_start(args, format);
    std::vsnprintf(message, sizeof message, format, args);
    va_end(args);
    if (std::string_view(message).find("[pricing] Unable to create mod_configs/paid_vehicles/tuning.toml") !=
        std::string_view::npos) ++tuning_creation_warnings;
    std::printf("%s: %s\n", mod, message);
}

int hook(const char* mod, uint32_t site, uint32_t target, void* replacement, void** original) {
    assert(replacement && original);
    int32_t displacement;
    std::memcpy(&displacement, game + site + 1, sizeof displacement);
    if (game[site] != 0xe8 || int64_t{site} + 5 + displacement != target) {
        std::fprintf(stderr, "%s: rejected %x -> %x\n", mod, site, target);
        return 0;
    }
    ++registrations[mod];
    auto [position, inserted] = chain.emplace(site, Hook{target, const_cast<uint8_t*>(game + target)});
    assert(inserted || position->second.target == target);
    *original = position->second.newest;
    position->second.newest = replacement;
    return 1;
}

int subscribe(const char* mod, int event, void* callback) {
    assert(event == ML_FRAME && callback);
    ++subscriptions[mod];
    return 1;
}

int setting(const char*, const char* key, char* result, int size) {
    assert(std::string_view(key) != "debug vehicle cleanup" && std::string_view(key) != "debug despawn placed vehicles");
    if (setting_disabled == key) {
        assert(size >= 4);
        strcpy_s(result, size, "off");
        return 1;
    }
    return 0;
}

HMODULE load(const std::filesystem::path& file) {
    auto module = LoadLibraryW(std::filesystem::absolute(file).c_str());
    assert(module);
    return module;
}

void write_fixture(const fs::path& path, std::string_view content) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file << content;
    file.close();
    assert(file);
}

std::string read_fixture(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    assert(file);
    return {std::istreambuf_iterator<char>(file), {}};
}

void check_export(HMODULE module) {
    const auto get_api = reinterpret_cast<PVGetOwnershipApiFn>(GetProcAddress(module, "PVGetOwnershipApi"));
    assert(get_api && !get_api(0) && !get_api(PV_OWNERSHIP_API_V1 + 1));
    const auto* paid = get_api(PV_OWNERSHIP_API_V1);
    assert(paid && paid->version == PV_OWNERSHIP_API_V1 && paid->size == sizeof(PVOwnershipApi));
    assert(paid->get_owned(0, "dozer") == PV_OWNERSHIP_UNAVAILABLE);
    assert(paid->set_owned(0, "dozer", 1) == PV_OWNERSHIP_UNAVAILABLE);
    assert(paid->visit_vehicles(0, [](const PVVehicleOffer*, void*) { assert(false); }, nullptr) ==
           PV_OWNERSHIP_UNAVAILABLE);
    const auto get_access = reinterpret_cast<PVGetVehicleAccessApiFn>(GetProcAddress(module, "PVGetVehicleAccessApi"));
    assert(get_access && !get_access(0) && !get_access(PV_VEHICLE_ACCESS_API_V1 + 1));
    const auto* access = get_access(PV_VEHICLE_ACCESS_API_V1);
    assert(access && access->version == PV_VEHICLE_ACCESS_API_V1 && access->size == sizeof(*access));
    assert(access->get_access(0, "dozer") == PV_VEHICLE_ACCESS_UNAVAILABLE);
    assert(access->set_access(0, "dozer", PV_VEHICLE_ACCESS_FORCE_ALLOW) == PV_VEHICLE_ACCESS_UNAVAILABLE);
    const auto get_placed = reinterpret_cast<PVGetPlacedVehicleApiFn>(GetProcAddress(module, "PVGetPlacedVehicleApi"));
    assert(get_placed && !get_placed(0) && !get_placed(PV_PLACED_VEHICLE_API_V1 + 1));
    const auto* placed = get_placed(PV_PLACED_VEHICLE_API_V1);
    assert(placed && placed->size == sizeof(*placed) && !placed->available(0));
    assert(placed->validate(0, "dozer", "mission_dozer", 1, 48.f, 88.f, 90.f) == PV_PLACED_VEHICLE_UNAVAILABLE);
    assert(placed->spawn(0, "dozer", "mission_dozer", 48.f, 88.f, 90.f) == PV_PLACED_VEHICLE_UNAVAILABLE);
    assert(placed->set_access(0, "dozer", "mission_dozer", PV_VEHICLE_ACCESS_FORCE_ALLOW) == PV_PLACED_VEHICLE_UNAVAILABLE);
}

const DTNewSaveProvider& checked_provider(HMODULE module, std::string_view expected_id) {
    const auto registration = reinterpret_cast<DTRegisterNewSaveSettingsFn>(
        GetProcAddress(module, "DTRegisterNewSaveSettings"));
    static const DTNewSaveProvider* registered;
    static int32_t priority;
    if (registration) {
        const DTNewSaveRuntime runtime{DT_NEW_SAVE_RUNTIME_V1, sizeof(DTNewSaveRuntime),
            +[](const DTNewSaveProvider* provider, int32_t position) -> int32_t {
                registered = provider;
                priority = position;
                return 1;
            }, nullptr};
        registered = nullptr;
        registration(&runtime);
        assert(registered && registered->module_id == expected_id && !registered->can_host);
        assert(priority == (expected_id == "cash_control" ? 100 : 200));
        return *registered;
    }
    const auto legacy = reinterpret_cast<DTGetNewSaveProviderFn>(GetProcAddress(module, "DTGetNewSaveProvider"));
    assert(expected_id == "cash_control" && legacy);
    const auto* provider = legacy(DT_NEW_SAVE_V1);
    assert(provider && provider->module_id == expected_id);
    return *provider;
}

void check_vehicle_settings(HMODULE module, const fs::path& map) {
    const auto& provider = checked_provider(module, "paid_vehicles");
    const DTNewSaveWidgets widgets{
        sizeof(DTNewSaveWidgets),
        +[](const char*) { assert(false); },
        +[](const char* label, int32_t* value) -> int32_t {
            if (std::string_view(label) == "Isolate this save's fleet") assert(*value == 1);
            else if (std::string_view(label) == "Allow entry to vehicles that start on the map") assert(*value == 0);
            return 0;
        },
        +[](const char* label, char* value, size_t, uint32_t flags) -> int32_t {
            const std::string_view name(label);
            if (name == "Overall price multiplier") assert(std::string_view(value) == "1.75");
            else assert(name == "Resale percentage" && std::string_view(value) == "42");
            assert(flags == DT_NEW_SAVE_TEXT_NUMBER);
            return 0;
        }, nullptr, +[](const char* text) { assert(text && *text); }
    };
    auto* draft = provider.begin(map.c_str());
    assert(draft && provider.draw(draft, &widgets));
    provider.destroy(draft);
}

void reset() {
    chain.clear();
    registrations.clear();
    subscriptions.clear();
}
} // namespace

int wmain(int argc, wchar_t** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    assert(argc == 3);
    const auto exe = CreateFileW(argv[1], GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                 OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    assert(exe != INVALID_HANDLE_VALUE);
    const auto mapping = CreateFileMappingW(exe, nullptr, PAGE_READONLY | SEC_IMAGE_NO_EXECUTE, 0, 0, nullptr);
    assert(mapping);
    game = static_cast<const uint8_t*>(MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0));
    assert(game);

    wchar_t host[MAX_PATH]{};
    const auto size = GetModuleFileNameW(nullptr, host, MAX_PATH);
    assert(size && size < MAX_PATH);
    const auto folder = fs::path(host).parent_path();
    assert(folder.filename().wstring().rfind(L"paid-vehicles-shipping-", 0) == 0);
    const auto config = folder / L"mod_configs";
    const auto tuning = config / L"paid_vehicles/tuning.toml";
    assert(!fs::exists(config));
    fs::create_directories(folder / L"mods/logs");
    const auto loader = load(folder / L"version.dll");
    using Bind = void (*)(const MLApi*);
    const auto bind = reinterpret_cast<Bind>(GetProcAddress(loader, "DTBindFixtureApi"));
    assert(bind);
    MLApi api{};
    api.version = ML_API_VERSION;
    api.loader_version = "4.1.2";
    api.game = const_cast<uint8_t*>(game);
    api.game_id = "8bc760ee0dcf";
    api.engine = 1;
    api.Log = &log;
    api.HookCall = &hook;
    api.Subscribe = &subscribe;
    api.Setting = &setting;
    bind(&api);

    std::vector<std::string> warnings;
    const PriceTuning defaults;
    write_fixture(config, "directory blocked by fixture file");
    auto paid = load(argv[2]);
    check_export(paid);
    assert(registrations["paid_vehicles"] == 41 && tuning_creation_warnings == 1);
    assert(resolve_price_tuning(read_global_pricing(tuning, warnings)).values == defaults.values);
    assert(read_fixture(config) == "directory blocked by fixture file");
    assert(FreeLibrary(paid));
    assert(fs::remove(config));

    reset();
    warnings.clear();
    paid = load(argv[2]);
    check_export(paid);
    assert(registrations["paid_vehicles"] == 41 && subscriptions["paid_vehicles"] == 1);
    assert(chain.at(0xD741E1).target == 0xD54D70 && chain.at(0xC26124).target == 0xD54D70);
    auto provider = reinterpret_cast<SMGetProviderFn>(GetProcAddress(paid, "SMGetProvider"));
    SMApi old{};
    old.version = SM_API_VERSION;
    old.size = sizeof(old);
    assert(provider && !provider(nullptr) && !provider(&old));
    for (const uint32_t managed : {0x99206C, 0x99878A, 0xFD1281, 0x10E0365, 0x10E0A73, 0x96A039, 0x96A478})
        assert(!chain.count(managed));
    for (const uint32_t call : {0xC266C4, 0x10BECAB, 0x10BF8CA}) assert(chain.at(call).target == 0x10BE590);
    for (const uint32_t call : {0xC26B81, 0x10A3572}) assert(chain.at(call).target == 0xD553B0);
    assert(chain.at(0x137540B).target == 0x1355BC0);
    assert(chain.at(0x1371323).target == 0x134D8F0 && chain.at(0x13731DA).target == 0x134D8F0);
    assert(chain.at(0x1362913).target == 0x13417D0 && chain.at(0x13638A6).target == 0x133ECA0);
    for (const uint32_t deferred : {0x12EAF44, 0x12D101E, 0x12D22BB,
                                    0x12EC62C, 0x12D4CC2, 0x12D546A}) assert(!chain.count(deferred));
    for (const uint32_t call : {0x93F0A7, 0x12EC63F, 0x12EAF57, 0x12E93FE}) assert(!chain.count(call));
    const auto map = folder / L"custom.toml";
    write_fixture(map, "name = 'New Save fixture'\n");
    write_fixture(map_pricing_path(map),
                  "version = 1\nmap_only_ownership = true\nrestrict_unowned_vehicle_access = true\n"
                  "resale_percentage = 42\n[tuning]\nscale = 1.75\n");
    check_vehicle_settings(paid, map);
    for (const uint32_t entry : {0x124CE67, 0x124CE8B, 0x968510, 0x968409, 0x9684F9, 0x968246, 0x9684C3,
                                 0x968587, 0x9685C1, 0x11B53F5}) assert(chain.count(entry));
    assert(chain.at(0x11B3F68).target == 0xD5E710 && !chain.count(0x136F421));
    assert(!chain.count(0x967B28) && !chain.count(0x10EC718) && !chain.count(0xFAE520) && !chain.count(0xFAFFC1));
    const auto generated = read_fixture(tuning);
    assert(generated.find("\nmode = \"map first, global fallback\"\n") != std::string::npos);
    const auto settings = read_global_pricing(tuning, warnings);
    assert(warnings.empty() && settings.mode == PricingMode::map_first_global);
    for (size_t i = 0; i < price_fields.size(); ++i) {
        assert(settings.fields[i] == defaults.values[i]);
        assert(generated.find(std::string(price_fields[i].key) + " = 1.0\n") != std::string::npos);
    }
    assert(tuning_creation_warnings == 1);
    assert(FreeLibrary(paid));

    reset();
    api.engine = 0;
    paid = load(argv[2]);
    assert(registrations["paid_vehicles"] == 42 && subscriptions.empty() && chain.count(0x974646));
    assert(FreeLibrary(paid));

    reset();
    api.engine = 1;
    setting_disabled = "vehicles shop";
    paid = load(argv[2]);
    assert(registrations["paid_vehicles"] == 13 && !chain.count(0x97DF84) && !chain.count(0x11B3F68));
    assert(FreeLibrary(paid));
    setting_disabled = {};

    reset();
    setting_disabled = "vehicle ownership";
    paid = load(argv[2]);
    assert(registrations["paid_vehicles"] == 29 && !chain.count(0x11B3F68));
    assert(FreeLibrary(paid));
    setting_disabled = {};

    for (const std::string_view existing : {"", "# legacy with custom comments\r\n[tuning]\r\nscale = 2\r\n",
                                            "# malformed on purpose\n[tuning\n"}) {
        write_fixture(tuning, existing);
        reset();
        paid = load(argv[2]);
        assert(read_fixture(tuning) == existing && tuning_creation_warnings == 1);
        assert(FreeLibrary(paid));
    }
    warnings.clear();
    assert(resolve_price_tuning(read_global_pricing(tuning, warnings)).values == defaults.values);
    assert(!warnings.empty());
    assert(fs::remove(tuning));

    reset();
    api.game_id = "3c3449b46d64";
    paid = load(argv[2]);
    assert(chain.empty() && subscriptions.empty() && !fs::exists(tuning));
    assert(FreeLibrary(paid));

    std::puts("Shipping Paid Vehicles DLL passed Save Manager hook isolation, shop-disabled startup, HUD fallback, and API export.");
}
