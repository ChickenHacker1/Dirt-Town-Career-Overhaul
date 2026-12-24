#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <modloader.h>

#include "editor.hpp"
#include "new_save.hpp"
#include "wallets.hpp"
#include "package/cash_control/cash_control_api.h"
#include "framework/session_log.hpp"
#include "framework/site_register.hpp"
#include "framework/release_features.hpp"
#include "framework/native_build.hpp"
#include "framework/native_site.hpp"

#include <atomic>
#include <cmath>
#include <cstring>
#include <functional>
#include <stdexcept>
#include <utility>
#include <vector>

#pragma comment(lib, "User32.lib")

namespace {
namespace fs = std::filesystem;
using framework::LogLevel;
constexpr char mod_id[] = "cash_control";
constexpr uintptr_t money_offset = 0x10FE8;
constexpr uint32_t profile_directory_rva = 0x797040;
constexpr size_t max_native_payload = 8 * 1024 * 1024;
constexpr uintptr_t loaded_strings_offset = 0x3A8;
constexpr uintptr_t collected_strings_offset = 0x3C8;
constexpr uint32_t append_string_rva = 0x1BBBA00;

struct NativeString { const char* data; size_t size; char small[16]; };
struct NativeRange { uintptr_t first, end, capacity; };
static_assert(sizeof(NativeString) == 0x20 && sizeof(NativeRange) == 0x18);
using Run = int (*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t,
                    uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t,
                    uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t);
using LoadSite = void (*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t);
using ApplySave = void (*)(uintptr_t, uintptr_t, uintptr_t, float, uintptr_t);
using CollectSave = bool (*)(uintptr_t, uintptr_t, uintptr_t);
using AppendString = void (*)(NativeRange*, const NativeString*);
using LoadCredits = double (*)();
using ProfileDirectory = const NativeString* (*)();
using WriteProfile = bool (*)(const NativeString*, const char*, size_t);
using WriteBytes = size_t (*)(const void*, size_t, size_t, void*);

void* original_run[2];
void* original_site;
void* original_apply;
void* original_collect[2];
void* original_credits;
void* original_write;
void* original_bytes;
ProfileDirectory profile_directory;
AppendString append_string;
bool save_records_ready;
bool use_vehicle_groups = true;
std::atomic<bool> installed{false};

enum class Mode { unmanaged, loading, active, failed };
struct Session {
    uintptr_t site = 0;
    Mode mode = Mode::unmanaged;
    fs::path profile_file;
    std::string key;
    std::optional<double> saved_balance;
    std::optional<cash_control::SaveCash> save_cash;
    bool fresh = false;
    bool restore_failed = false;
};
thread_local Session* session;

struct PendingWrite {
    const char* source;
    size_t size;
    std::string_view replacement;
    bool wrote = false;
};
thread_local PendingWrite* pending;

class ProfileLock {
public:
    explicit ProfileLock(const fs::path& file) {
        auto path = file.native();
        CharLowerBuffW(path.data(), static_cast<DWORD>(path.size()));
        const auto name = L"Local\\DirtTown.CashControl." + std::to_wstring(std::hash<std::wstring>{}(path));
        mutex_ = CreateMutexW(nullptr, FALSE, name.c_str());
        if (!mutex_) throw std::runtime_error("Could not open the profile lock");
        const auto result = WaitForSingleObject(mutex_, 1000);
        if (result != WAIT_OBJECT_0 && result != WAIT_ABANDONED) {
            CloseHandle(mutex_);
            throw std::runtime_error("The Cash Control profile is busy");
        }
    }
    ~ProfileLock() { ReleaseMutex(mutex_); CloseHandle(mutex_); }
    ProfileLock(const ProfileLock&) = delete;
    ProfileLock& operator=(const ProfileLock&) = delete;
private:
    HANDLE mutex_;
};

bool manageable_site(uintptr_t site) {
    return site && !*reinterpret_cast<const uint8_t*>(site + native_build::online_offset) &&
           !*reinterpret_cast<const uint8_t*>(site + native_build::editor_mode_offset) &&
           !*reinterpret_cast<const uint8_t*>(site + native_build::read_only_world_offset);
}

std::string linked_vehicle_run(uintptr_t site) {
    using GetRun = int32_t (*)(uintptr_t, char*, size_t);
    auto module = GetModuleHandleW(L"paid_vehicles.dll");
    if (!module) module = GetModuleHandleW(L"paid_vehicles.1.dll");
    const auto get_run = module ? reinterpret_cast<GetRun>(GetProcAddress(module, "PVGetLinkedRun")) : nullptr;
    char id[33]{};
    if (!get_run || !get_run(site, id, sizeof(id))) return {};
    std::string result(id, 32);
    return result.find_first_not_of("0123456789abcdef") == result.npos ? result : std::string{};
}

fs::path native_path(const NativeString* value) {
    if (!value || !value->data || !value->size || value->size > 32767) return {};
    const std::string_view path(value->data, value->size);
    if (path.find('\0') != path.npos) return {};
    return fs::u8path(path).lexically_normal();
}

template<size_t index>
int run_site(uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d, uintptr_t e, uintptr_t f,
             uintptr_t g, uintptr_t h, uintptr_t i, uintptr_t j, uintptr_t k, uintptr_t l,
             uintptr_t m, uintptr_t n, uintptr_t o, uintptr_t p, uintptr_t q) {
    const auto run = reinterpret_cast<Run>(original_run[index]);
    if (!installed || session) return run(a, b, c, d, e, f, g, h, i, j, k, l, m, n, o, p, q);
    Session current;
    session = &current;
    struct ResetSession { ~ResetSession() { session = nullptr; } } reset;
    return run(a, b, c, d, e, f, g, h, i, j, k, l, m, n, o, p, q);
}

void load_site(uintptr_t site, uintptr_t settings, uintptr_t source, uintptr_t progress) {
    if (installed && session) {
        auto selection = save_records_ready ? cash_control::take_new_save_cash() : std::nullopt;
        *session = {};
        session->site = site;
        session->fresh = selection.has_value();
        session->save_cash = std::move(selection);
    }
    reinterpret_cast<LoadSite>(original_site)(site, settings, source, progress);
    if (installed && session) {
        session->fresh = false;
        if (manageable_site(site)) session->mode = Mode::loading;
    }
}

void apply_save(uintptr_t site, uintptr_t state, uintptr_t overlay, float scale, uintptr_t origin) {
    const auto apply = reinterpret_cast<ApplySave>(original_apply);
    if (!installed || !save_records_ready || !session || session->site != site || !manageable_site(site)) {
        apply(site, state, overlay, scale, origin);
        return;
    }
    auto& range = *reinterpret_cast<NativeRange*>(state + loaded_strings_offset);
    std::vector<NativeString> game_rows;
    bool filtered = false;
    try {
        if (range.end < range.first || range.capacity < range.end ||
            (range.end - range.first) % sizeof(NativeString) != 0 ||
            (range.end - range.first) / sizeof(NativeString) > 65'536)
            throw std::runtime_error("Invalid native save strings");
        std::optional<cash_control::SaveCash> restored;
        const auto* rows = reinterpret_cast<const NativeString*>(range.first);
        const auto count = (range.end - range.first) / sizeof(NativeString);
        game_rows.reserve(count);
        for (size_t i = 0; i < count; ++i) {
            const std::string_view record(rows[i].data, rows[i].size);
            if (record.substr(0, cash_control::save_cash_prefix.size()) != cash_control::save_cash_prefix) {
                game_rows.push_back(rows[i]);
                continue;
            }
            filtered = true;
            if (session->fresh || session->restore_failed) continue;
            try {
                if (restored) throw std::runtime_error("Duplicate save cash settings");
                restored = cash_control::decode_save_cash(record);
            } catch (const std::exception& error) {
                session->restore_failed = true;
                framework::log(LogLevel::error, "cash", "%s", error.what());
            }
        }
        if (!session->fresh) session->save_cash = std::move(restored);
    } catch (const std::exception& error) {
        session->restore_failed = true;
        framework::log(LogLevel::error, "cash", "Could not restore the save's cash account: %s", error.what());
    }
    if (!filtered) {
        apply(site, state, overlay, scale, origin);
        return;
    }
    const auto first = reinterpret_cast<uintptr_t>(game_rows.data());
    const auto end = first + game_rows.size() * sizeof(NativeString);
    struct RestoreRange {
        NativeRange& current;
        NativeRange original;
        ~RestoreRange() { current = original; }
    } restore{range, range};
    range = {first, end, end};
    apply(site, state, overlay, scale, origin);
}

template<size_t index>
bool collect_save(uintptr_t site, uintptr_t path, uintptr_t state) {
    const bool result = reinterpret_cast<CollectSave>(original_collect[index])(site, path, state);
    if (!result || !installed || !save_records_ready || !session || session->site != site || !manageable_site(site))
        return result;
    if (session->restore_failed) return false;
    if (session->save_cash) {
        if (session->mode == Mode::failed) return false;
        try {
            const auto record = cash_control::encode_save_cash(*session->save_cash);
            const NativeString row{record.data(), record.size(), {}};
            append_string(reinterpret_cast<NativeRange*>(state + collected_strings_offset), &row);
        } catch (const std::exception& error) {
            framework::log(LogLevel::error, "cash", "Could not write the save's cash settings: %s", error.what());
            return false;
        }
    }
    return true;
}

double load_credits() {
    const double legacy = reinterpret_cast<LoadCredits>(original_credits)();
    if (!installed || !session || session->mode != Mode::loading) return legacy;
    if (session->restore_failed) {
        session->mode = Mode::failed;
        return 0;
    }
    fs::path local_map;
    cash_control::MapCash map_cash;
    const auto root = pricing_site::local_root();
    if (!session->save_cash) {
        try {
            local_map = cash_control::cash_map_path(pricing_site::native_filename(session->site), root);
            map_cash = cash_control::read_map_cash(local_map);
        } catch (const std::exception& error) {
            framework::log(LogLevel::warning, "cash", "Could not read the map's cash settings: %s", error.what());
        }
    }
    if (!(session->save_cash ? session->save_cash->isolated() : map_cash.enabled)) {
        session->mode = Mode::unmanaged;
        return legacy;
    }
    try {
        const auto player = fs::canonical(native_path(profile_directory()));
        if (!fs::is_directory(player) || _wcsicmp(player.filename().c_str(), L"player") != 0 ||
            !fs::equivalent(player.parent_path().parent_path(), root))
            throw std::runtime_error("Could not identify this game's player profile");
        session->profile_file = player / L"owned.toml";
        const ProfileLock lock(session->profile_file);
        if (const auto& cash = session->save_cash) {
            session->key = "save/" + cash->wallet_id;
            session->saved_balance = cash_control::read_cash(session->profile_file).balance(session->key);
            session->mode = Mode::active;
            // Only commit the new wallet when the game saves the profile. The terrain record can
            // supply its seed if it was written before the profile or this is another profile.
            return session->saved_balance.value_or(cash->starting_cash);
        }
        if constexpr (framework::release_features::linked_maps) {
            auto vehicle_group = use_vehicle_groups && map_cash.group.empty()
                ? cash_control::vehicle_cash_group(session->site) : std::string{};
            if (use_vehicle_groups && vehicle_group.empty()) vehicle_group = map_cash.workshop_vehicle_group;
            const auto group = cash_control::group_key(map_cash.group, vehicle_group);
            session->key = cash_control::wallet_key(local_map, group);
            if (!vehicle_group.empty() && map_cash.group.empty()) {
                if (const auto run = linked_vehicle_run(session->site); !run.empty()) session->key += "/run/" + run;
            }
        } else {
            session->key = cash_control::wallet_key(local_map, {});
        }
        const double balance = cash_control::open_wallet(session->profile_file, session->key, local_map, map_cash.starting_cash);
        session->saved_balance = balance;
        session->mode = Mode::active;
        return balance;
    } catch (const std::exception& error) {
        session->mode = Mode::failed;
        framework::log(LogLevel::error, "cash", "Could not open the wallet: %s", error.what());
        return 0;
    }
}

size_t write_scoped_bytes(const void* buffer, size_t element, size_t count, void* file) {
    const auto write = reinterpret_cast<WriteBytes>(original_bytes);
    if (!pending || buffer != pending->source || element != 1 || count != pending->size)
        return write(buffer, element, count, file);
    if (pending->wrote) return 0;
    const auto data = pending->replacement;
    pending->wrote = write(data.data(), 1, data.size(), file) == data.size();
    return pending->wrote ? count : 0;
}

bool save_profile(const NativeString* path, const char* native_data, size_t size) {
    const auto write = reinterpret_cast<WriteProfile>(original_write);
    if (!installed || !session || session->mode == Mode::unmanaged)
        return write(path, native_data, size);
    if (session->mode != Mode::active || pending) return false;
    try {
        const auto destination = native_path(path);
        if (!native_data || !size || size > max_native_payload || !destination.is_absolute() ||
            _wcsicmp(destination.filename().c_str(), L"owned.toml") != 0 ||
            !fs::equivalent(destination.parent_path(), session->profile_file.parent_path()))
            throw std::runtime_error("Unexpected native wallet save destination");

        const ProfileLock lock(session->profile_file);
        auto current = cash_control::read_cash(session->profile_file);
        if (current.balance(session->key) != session->saved_balance)
            throw std::runtime_error("Another session changed this wallet");
        const auto contents = cash_control::profile_payload({native_data, size}, current, session->key);
        PendingWrite receipt{native_data, size, contents};
        bool committed;
        {
            pending = &receipt;
            struct ResetWrite { ~ResetWrite() { pending = nullptr; } } reset;
            // Let other profile hooks validate the native payload before substituting the staged bytes.
            committed = write(path, native_data, size) && receipt.wrote;
        }
        if (!committed) throw std::runtime_error("The native profile writer did not commit the wallet");
        session->saved_balance = current.balance(session->key);
        cash_control::write_wallet_backup(session->profile_file, current.balances);
        return true;
    } catch (const std::exception& error) {
        framework::log(LogLevel::error, "cash", "Could not commit the wallet: %s", error.what());
        return false;
    }
}

int32_t balance_slot(uintptr_t site, double** balance) {
    if (!balance) return CC_CASH_UNAVAILABLE;
    *balance = nullptr;
    if (!installed || !session || session->site != site || session->mode == Mode::unmanaged) return CC_CASH_UNMANAGED;
    if (session->mode != Mode::active || !manageable_site(site)) return CC_CASH_UNAVAILABLE;
    auto* amount = reinterpret_cast<double*>(site + money_offset);
    if (!std::isfinite(*amount)) return CC_CASH_UNAVAILABLE;
    *balance = amount;
    return CC_CASH_ACTIVE;
}

constexpr CCCashApi cash_api{CC_CASH_API_V1, sizeof(CCCashApi), &balance_slot};

std::string register_group(const fs::path& path, std::string_view vehicle_group) {
    const auto map = cash_control::cash_map_path(path, pricing_site::local_root());
    const auto settings = cash_control::read_map_cash(map);
    if (!settings.enabled) return {};
    if (!use_vehicle_groups) vehicle_group = {};
    else if (vehicle_group.empty()) vehicle_group = settings.workshop_vehicle_group;
    return cash_control::group_key(settings.group, vehicle_group);
}

bool show_cash_register() {
    using RegisterEnabled = int32_t (*)();
    auto other = GetModuleHandleW(L"paid_vehicles.dll");
    if (!other) other = GetModuleHandleW(L"paid_vehicles.1.dll");
    const auto enabled = other ? reinterpret_cast<RegisterEnabled>(GetProcAddress(other, "PVShowsRegisterGroups")) : nullptr;
    return !enabled || !enabled();
}

bool initialize(const MLApi& api) {
    if (!native_build::supported(api)) return false;
    constexpr uint8_t directory_signature[]{0x53,0x48,0x83,0xEC,0x30,0x0F,0xB6,0x05};
    constexpr uint8_t balance_store[]{0xC4,0xC1,0x7B,0x11,0x84,0x24,0xE8,0x0F,0x01,0x00};
    if (std::memcmp(api.game + profile_directory_rva, directory_signature, sizeof directory_signature) ||
        std::memcmp(api.game + 0x9095A7, balance_store, sizeof balance_store)) return false;
    profile_directory = reinterpret_cast<ProfileDirectory>(api.game + profile_directory_rva);
    if constexpr (framework::release_features::linked_maps) {
        char setting[16]{};
        api.Setting(mod_id, "use vehicle ownership groups", setting, sizeof setting);
        use_vehicle_groups = std::strcmp(setting, "off") != 0;
    }

    installed = api.HookCall(mod_id, 0x930614, 0x909040, reinterpret_cast<void*>(&run_site<0>), &original_run[0]) &&
        api.HookCall(mod_id, 0x933B5A, 0x909040, reinterpret_cast<void*>(&run_site<1>), &original_run[1]) &&
        api.HookCall(mod_id, 0x9091DF, 0xF5D1B0, reinterpret_cast<void*>(&load_site), &original_site) &&
        api.HookCall(mod_id, 0x909591, 0xB112D0, reinterpret_cast<void*>(&load_credits), &original_credits) &&
        api.HookCall(mod_id, 0xB0F899, 0x846C50, reinterpret_cast<void*>(&save_profile), &original_write) &&
        api.HookCall(mod_id, 0x846CA5, 0x1956C50, reinterpret_cast<void*>(&write_scoped_bytes), &original_bytes);
    return installed;
}

bool initialize_save_settings(const MLApi& api) {
    constexpr uint8_t append_signature[]{0x41,0x57,0x41,0x56,0x57,0x56,0x53,0x48,0x83,0xEC,0x30,0x48,0x8B,0x71,0x08};
    if (std::memcmp(api.game + append_string_rva, append_signature, sizeof append_signature)) return false;
    append_string = reinterpret_cast<AppendString>(api.game + append_string_rva);
    save_records_ready = api.HookCall(mod_id, 0xF71224, 0x1092A30, reinterpret_cast<void*>(&apply_save), &original_apply) &&
        api.HookCall(mod_id, 0x1090DCA, 0x108BBA0, reinterpret_cast<void*>(&collect_save<0>), &original_collect[0]) &&
        api.HookCall(mod_id, 0x10914A3, 0x108BBA0, reinterpret_cast<void*>(&collect_save<1>), &original_collect[1]);
    if (save_records_ready) cash_control::enable_new_save_settings();
    return save_records_ready;
}
} // namespace

extern "C" __declspec(dllexport) const CCCashApi* CCGetCashApi(uint32_t version) {
    return version == CC_CASH_API_V1 ? &cash_api : nullptr;
}

extern "C" __declspec(dllexport) int32_t CCGetRegisterGroup(const wchar_t* map, const char* vehicle_group,
                                                          char* key, size_t capacity) {
    if (!framework::release_features::linked_maps || !installed || !map || !key || !capacity) return 0;
    try {
        const auto group = register_group(map, vehicle_group ? vehicle_group : "");
        if (group.empty() || group.size() >= capacity) return 0;
        std::memcpy(key, group.c_str(), group.size() + 1);
        return 1;
    } catch (const std::exception&) {
        return 0;
    }
}

BOOL WINAPI DllMain(HINSTANCE, DWORD reason, LPVOID reserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        if (const auto* api = MLBind(); api && native_build::supported(*api)) {
            framework::start_session_log(*api, mod_id, "0.2.10");
            if (!initialize(*api)) framework::log(LogLevel::error, "startup", "Required cash hooks are unavailable");
            else {
                if (!initialize_save_settings(*api))
                    framework::log(LogLevel::error, "startup", "New Save cash settings hooks are unavailable");
                if (!cash_control::initialize_editor(*api, use_vehicle_groups))
                    framework::log(LogLevel::error, "startup", "Cash Control editor hooks are unavailable");
                if constexpr (framework::release_features::linked_maps) {
                    if (!framework::site_register::initialize(*api, mod_id, [](const fs::path& path) {
                            try { return framework::site_register::GroupKeys{register_group(path, {}), {}}; }
                            catch (const std::exception&) { return framework::site_register::GroupKeys{}; }
                        }, &show_cash_register))
                        framework::log(LogLevel::error, "startup", "Cash Control Site Register markers are unavailable");
                }
            }
        }
    } else if (reason == DLL_PROCESS_DETACH && !reserved) {
        framework::close_session_log();
    }
    return TRUE;
}
