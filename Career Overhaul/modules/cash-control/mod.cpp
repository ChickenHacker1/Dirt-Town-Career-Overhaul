#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <modloader.h>

#include <bcrypt.h>
#pragma comment(lib, "bcrypt.lib")
#include "../save-manager/package/save_manager/save_manager_api.h"
#include "editor.hpp"
#include "linked_saves.hpp"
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
constexpr uintptr_t money_offset = 0x114D0;
constexpr size_t max_native_payload = 8 * 1024 * 1024;
struct NativeString { const char* data; size_t size; char storage[16]; };
using WriteProfile = bool (*)(const NativeString*, const char*, size_t);
using WriteBytes = size_t (*)(const void*, size_t, size_t, void*);

void* original_write;
void* original_bytes;
bool use_vehicle_groups = true;
std::atomic<bool> installed{false};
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
    return site && !native_build::guest(site) &&
           !*reinterpret_cast<const uint8_t*>(site + native_build::editor_mode_offset) &&
           !*reinterpret_cast<const uint8_t*>(site + native_build::read_only_world_offset);
}

fs::path native_path(const NativeString* value) {
    if (!value || !value->data || !value->size || value->size > 32767) return {};
    const std::string_view path(value->data, value->size);
    if (path.find('\0') != path.npos) return {};
    return fs::u8path(path).lexically_normal();
}

#include "managed_wallet.inl"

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
    if (!installed || !account.started) return write(path, native_data, size);
    if (pending || !available()) return false;
    try {
        const auto destination = native_path(path);
        if (!native_data || !size || size > max_native_payload || !destination.is_absolute() ||
            _wcsicmp(destination.filename().c_str(), L"owned.toml") != 0 ||
            !fs::equivalent(destination.parent_path(), account.profile_file.parent_path()))
            throw std::runtime_error("Unexpected native wallet save destination");

        const ProfileLock lock(account.profile_file);
        auto current = cash_control::read_cash(account.profile_file);
        const bool scoped = account.scope != SM_CHECKPOINT;
        if (!scoped && current.balances.empty()) return write(path, native_data, size);
        if (!fs::exists(account.profile_file)) current.legacy = account.global;
        const auto contents = cash_control::profile_payload({native_data, size}, current, scoped);
        if (flush_balance() != SM_OK) return false;
        PendingWrite receipt{native_data, size, contents};
        bool committed;
        {
            pending = &receipt;
            struct ResetWrite { ~ResetWrite() { pending = nullptr; } } reset;
            // Let other profile hooks validate the native payload before substituting the staged bytes.
            committed = write(path, native_data, size) && receipt.wrote;
        }
        if (!committed) throw std::runtime_error("The native profile writer did not commit the wallet");
        return true;
    } catch (const std::exception& error) {
        framework::log(LogLevel::error, "cash", "Could not commit the wallet: %s", error.what());
        return false;
    }
}

int32_t balance_slot(uintptr_t site, double** balance) {
    if (!balance) return CC_CASH_UNAVAILABLE;
    *balance = nullptr;
    if (!available() || account.site != site) return CC_CASH_UNAVAILABLE;
    if (account.scope == SM_CHECKPOINT) return CC_CASH_UNMANAGED;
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
    constexpr uint8_t balance_store[]{0xC4,0xC1,0x7B,0x11,0x86,0xD0,0x14,0x01,0x00};
    if (std::memcmp(api.game + 0x96A4A2, balance_store, sizeof balance_store)) return false;
    if constexpr (framework::release_features::linked_maps) {
        char setting[16]{};
        api.Setting(mod_id, "use vehicle ownership groups", setting, sizeof setting);
        use_vehicle_groups = std::strcmp(setting, "off") != 0;
    }

    installed = api.HookCall(mod_id, 0xB6EA59, 0x8AD9A0, reinterpret_cast<void*>(&save_profile), &original_write) &&
        api.HookCall(mod_id, 0x8AD9F5, 0x19CFED0, reinterpret_cast<void*>(&write_scoped_bytes), &original_bytes);
    return installed;
}

} // namespace

extern "C" __declspec(dllexport) const SMProvider* SMGetProvider(const SMApi* runtime) {
    if (!installed || !runtime || runtime->version != SM_API_VERSION || runtime->size < sizeof(SMApiWithLaunch) ||
        !runtime->read || !runtime->commit || !runtime->context || !runtime->generate_id ||
        !reinterpret_cast<const SMApiWithLaunch*>(runtime)->launch_info) return nullptr;
    manager = reinterpret_cast<const SMApiWithLaunch*>(runtime);
    cash_control::enable_new_save_settings();
    return &provider;
}

extern "C" __declspec(dllexport) const SMWallet* SMGetWallet(uint32_t version) {
    return installed && version == SM_API_VERSION ? &wallet : nullptr;
}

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
            framework::start_session_log(*api, mod_id, "0.3.6");
            if (!initialize(*api)) framework::log(LogLevel::error, "startup", "Required cash hooks are unavailable");
            else {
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
