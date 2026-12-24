#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace cash_control {

using Wallets = std::map<std::string, double, std::less<>>;

struct ProfileCash {
    double legacy = 0;
    Wallets balances;
    std::optional<double> balance(std::string_view key) const;
};

struct MapCash {
    bool enabled = false;
    std::string group;
    double starting_cash = 0;
    std::string workshop_vehicle_group;
};

struct GroupCashEdit {
    std::string key;
    std::optional<double> loaded;
    double starting_cash = 0;
};

inline constexpr size_t cash_group_limit = 64;
bool valid_cash_group(std::string_view group);
bool valid_starting_cash(double amount);
std::filesystem::path cash_map_path(const std::filesystem::path& filename, const std::filesystem::path& root);
MapCash read_map_cash(const std::filesystem::path& local_map);
std::string vehicle_cash_group(uintptr_t site);
std::string group_key(std::string_view group, std::string_view vehicle_group);
std::optional<double> read_group_cash(const std::filesystem::path& local_map, std::string_view key);
void save_map_cash(const std::filesystem::path& local_map, const MapCash& loaded, const MapCash& draft,
                   const GroupCashEdit& group = {});
std::string wallet_key(const std::filesystem::path& local_map, std::string_view group);
ProfileCash read_cash(const std::filesystem::path& profile_file);
// The caller holds the profile lock so only the first site to open a wallet can seed it.
double open_wallet(const std::filesystem::path& profile_file, const std::string& key,
                   const std::filesystem::path& local_map, double starting_cash);
std::string profile_payload(std::string_view native_payload, ProfileCash& cash, std::string_view key);
void write_wallet_backup(const std::filesystem::path& profile_file, const Wallets& balances) noexcept;

} // namespace cash_control
