#define NOMINMAX
#include <windows.h>
#include "wallets.hpp"
#include "framework/release_features.hpp"
#include "framework/session_log.hpp"
#include "framework/native_site.hpp"
#include "vendor/toml.hpp"
#include <array>
#include <cmath>
#include <fstream>
#include <iterator>
#include <limits>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <system_error>
#include <utility>
#include <vector>

namespace cash_control {
namespace fs = std::filesystem;
namespace {
constexpr std::uintmax_t max_file_size = 8 * 1024 * 1024;
constexpr std::uintmax_t max_map_file_size = 64 * 1024;
constexpr std::string_view cash_group_prefix = "group/";
constexpr std::string_view vehicle_group_prefix = "paid-vehicles/";
constexpr std::string_view local_wallet_prefix = "local/";
constexpr std::string_view workshop_wallet_prefix = "workshop/";
constexpr std::string_view cash_comment = "# cash-control:";
constexpr std::string_view utf8_bom = "\xef\xbb\xbf";

fs::path backup_path(const fs::path& profile) { return profile.parent_path() / L"cash-control-balances.toml"; }

fs::path map_cash_path(fs::path map) { return map.replace_extension(L".cash-control.toml"); }
fs::path map_profile(const fs::path& map) { return map.parent_path().parent_path().parent_path(); }
fs::path sites_path(const fs::path& map) { return map_profile(map) / L"sites"; }
fs::path group_cash_path(const fs::path& map) { return sites_path(map) / L"cash-control-groups.toml"; }

std::string workshop_item(const fs::path& map) {
    if (_wcsicmp(map.parent_path().parent_path().filename().c_str(), L"workshop") != 0) return {};
    const auto item = map.parent_path().filename().u8string();
    if (item.empty() || item.find_first_not_of("0123456789") != item.npos) return {};
    return item;
}

bool workshop_layout(const fs::path& map, const fs::path& root) {
    return root.is_absolute() && map.is_absolute() &&
           _wcsicmp(map.extension().c_str(), L".toml") == 0 &&
           _wcsicmp(map.filename().c_str(), L"workshop.toml") != 0 && !workshop_item(map).empty() &&
           _wcsicmp(map_profile(map).parent_path().c_str(), root.c_str()) == 0;
}

toml::table read_optional(const fs::path& file, std::uintmax_t max_size = max_file_size,
                          std::optional<std::string>* original = nullptr) {
    const auto status = fs::symlink_status(file);
    if (!fs::exists(status)) return {};
    if (!fs::is_regular_file(status) || fs::file_size(file) > max_size)
        throw std::runtime_error("Expected a regular Cash Control data file of supported size");
    std::ifstream input(file, std::ios::binary);
    if (!input) throw std::runtime_error("Could not read Cash Control data file");
    if (original) {
        original->emplace(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
        if (input.bad()) throw std::runtime_error("Could not read Cash Control data file");
        return toml::parse(**original, file.u8string());
    }
    return toml::parse(input, file.u8string());
}

struct CommentLine {
    size_t begin;
    size_t end;
    std::string_view value;
};

std::vector<CommentLine> cash_comment_lines(std::string_view text) {
    std::vector<CommentLine> lines;
    size_t offset = text.substr(0, utf8_bom.size()) == utf8_bom ? utf8_bom.size() : 0;
    bool seen_author = false;
    while (offset < text.size()) {
        const auto newline = text.find('\n', offset);
        const auto end = newline == text.npos ? text.size() : newline + 1;
        const auto line = text.substr(offset, end - offset);
        const auto start = line.find_first_not_of(" \t\r\n");
        if (start != line.npos && line[start] != '#') {
            // Dirt Town can insert its single-line author setting before the map's original text.
            constexpr std::string_view author = "author = \"";
            const auto setting = line.substr(start, line.find_last_not_of(" \t\r\n") - start + 1);
            if (seen_author || setting.substr(0, author.size()) != author ||
                setting.substr(author.size(), 2) == "\"\"" || setting.size() <= author.size() || setting.back() != '"') break;
            seen_author = true;
        }
        if (start != line.npos && line.substr(start, cash_comment.size()) == cash_comment)
            lines.push_back({offset, end, line.substr(start + cash_comment.size())});
        offset = end;
    }
    return lines;
}

std::optional<toml::table> embedded_map_cash(const fs::path& map, std::string_view text) {
    const auto lines = cash_comment_lines(text);
    if (lines.empty()) return {};
    std::string contents;
    for (const auto& line : lines) {
        contents.append(line.value);
        if (line.value.empty() || line.value.back() != '\n') contents.push_back('\n');
    }
    return toml::parse(contents, map.u8string());
}

std::string read_map_header(const fs::path& map) {
    std::ifstream input(map, std::ios::binary);
    if (!input) throw std::runtime_error("Could not read the map's TOML file.");
    std::string text(max_map_file_size, '\0');
    input.read(text.data(), static_cast<std::streamsize>(text.size()));
    if (input.bad()) throw std::runtime_error("Could not read the map's TOML header.");
    text.resize(static_cast<size_t>(input.gcount()));
    if (!input.eof()) {
        // Drop a partial final line if the buffer ends inside a long map row.
        const auto last = text.rfind('\n');
        text.resize(last == text.npos ? 0 : last + 1);
    }
    return text;
}

toml::table legacy_map_cash(const fs::path& map) {
    return workshop_item(map).empty() ? read_optional(map_cash_path(map), max_map_file_size) : toml::table{};
}

toml::table map_cash_settings(const fs::path& map) {
    auto embedded = embedded_map_cash(map, read_map_header(map));
    return embedded ? std::move(*embedded) : legacy_map_cash(map);
}

std::string read_map_text(const fs::path& map) {
    if (fs::file_size(map) > std::numeric_limits<DWORD>::max() - max_map_file_size)
        throw std::runtime_error("The map's TOML file is too large to update.");
    std::ifstream input(map, std::ios::binary);
    if (!input) throw std::runtime_error("Could not read the map's TOML file.");
    const std::string text{std::istreambuf_iterator<char>(input), {}};
    if (input.bad()) throw std::runtime_error("Could not read the map's TOML file.");
    return text;
}

MapCash parse_map_cash(const toml::table& data) {
    if (data.empty()) return {};
    const auto enabled = data["enabled"].value_exact<bool>();
    if (!enabled && data.contains("enabled")) throw std::runtime_error("Cash Control enabled must be a boolean.");
    if ((enabled.value_or(false) || data.contains("version")) && data["version"].value_exact<int64_t>() != 1)
        throw std::runtime_error("Unsupported Cash Control map version.");
    const auto group = data["group"].value_exact<std::string>();
    if (data.contains("group") && (!group || !valid_cash_group(*group)))
        throw std::runtime_error("Invalid Cash Control group name.");
    const auto starting_cash = data["starting_cash"].value<double>();
    if (data.contains("starting_cash") && (!starting_cash || !valid_starting_cash(*starting_cash)))
        throw std::runtime_error("Starting cash must be a finite, non-negative amount.");
    return {enabled.value_or(false), group.value_or(std::string{}), starting_cash.value_or(0), {}};
}

struct GroupCash {
    double amount;
    int64_t revision;
};

std::optional<GroupCash> stored_group_cash(const toml::table& registry, std::string_view key) {
    if (registry.empty()) return {};
    const auto* amounts = registry["starting_cash"].as_table();
    if (registry["version"].value_exact<int64_t>() != 1 || !amounts)
        throw std::runtime_error("Unsupported Cash Control group settings.");
    if (!amounts->contains(key)) return {};
    const auto value = (*amounts)[key].value<double>();
    if (!value || !valid_starting_cash(*value)) throw std::runtime_error("Invalid starting cash in the group settings.");
    const auto revision = registry["starting_cash_revisions"][key].value_exact<int64_t>().value_or(0);
    return GroupCash{*value, revision};
}

std::optional<GroupCash> map_group_cash(const toml::table& data, std::string_view key) {
    const auto* group = data["group_settings"].as_table();
    if (!group || (*group)["key"].value_exact<std::string>() != key) return {};
    const auto amount = (*group)["starting_cash"].value<double>();
    const auto revision = (*group)["revision"].value_exact<int64_t>();
    if (!amount || !valid_starting_cash(*amount) || !revision || *revision <= 0) return {};
    return GroupCash{*amount, *revision};
}

bool set_map_group_cash(toml::table& data, std::string_view key, const GroupCash& cash) {
    const auto old = map_group_cash(data, key);
    if (old && old->amount == cash.amount && old->revision == cash.revision) return false;
    data.insert_or_assign("group_settings", toml::table{
        {"key", key}, {"revision", cash.revision}, {"starting_cash", cash.amount}});
    return true;
}

std::string authored_vehicle_group(fs::path map) {
    map.replace_extension(L".paid-vehicles.toml");
    const auto pricing = read_optional(map, 1024 * 1024);
    if (pricing["version"].value_exact<int64_t>() != 1 || pricing["map_only_ownership"].value_exact<bool>() != true)
        return {};
    return pricing["ownership_group"].value_exact<std::string>().value_or(std::string{});
}

std::string workshop_vehicle_group(const toml::table& settings) {
    const auto key = settings["group_settings"]["key"].value_exact<std::string>().value_or(std::string{});
    if (key.compare(0, vehicle_group_prefix.size(), vehicle_group_prefix) != 0) return {};
    const auto id = key.substr(vehicle_group_prefix.size());
    return group_key({}, id) == key ? id : std::string{};
}

struct GroupMember {
    toml::table settings;
    std::optional<std::string> original;
};

using GroupMembers = std::map<fs::path, GroupMember>;

GroupMembers installed_group_members(const fs::path& local_map, std::string_view key, bool keep_original = false) {
    const auto profile = map_profile(local_map);
    const auto sites = sites_path(local_map);
    const auto root = profile.parent_path();
    const bool uses_vehicle_group = key.substr(0, vehicle_group_prefix.size()) == vehicle_group_prefix;
    GroupMembers members;
    const auto add_member = [&](const fs::path& filename) {
        const auto map = cash_map_path(filename, root);
        if (map.empty() || map_profile(map) != profile) return;
        try {
            GroupMember member;
            member.settings = map_cash_settings(map);
            if (member.settings.empty()) return;
            const auto settings = parse_map_cash(member.settings);
            const bool workshop = !workshop_item(map).empty();
            const auto vehicle_group = uses_vehicle_group && settings.group.empty()
                ? (workshop ? workshop_vehicle_group(member.settings) : authored_vehicle_group(map)) : std::string{};
            if (group_key(settings.group, vehicle_group) != key) return;
            if (keep_original && !workshop) member.original = read_map_text(map);
            members.emplace(map, std::move(member));
        } catch (const std::exception& error) {
            framework::log(framework::LogLevel::warning, "cash", "Could not read cash settings for a group member: %s", error.what());
        }
    };
    if (fs::is_directory(sites)) {
        for (const auto& folder : fs::directory_iterator(sites)) {
            auto filename = folder.path() / folder.path().filename();
            filename += L".toml";
            add_member(filename);
        }
    }
    const auto workshop = profile / L"workshop";
    if (fs::is_directory(workshop)) {
        for (const auto& item : fs::directory_iterator(workshop)) {
            if (!item.is_directory()) continue;
            for (const auto& file : fs::directory_iterator(item.path())) add_member(file.path());
        }
    }
    return members;
}

std::optional<GroupCash> resolve_group_cash(const GroupMembers& members, std::string_view key,
                                            std::optional<GroupCash> cash) {
    for (const auto& [path, member] : members) {
        const auto portable = map_group_cash(member.settings, key);
        if (portable && (!cash || portable->revision > cash->revision)) cash = portable;
        if (!cash && member.settings.contains("starting_cash"))
            cash = GroupCash{parse_map_cash(member.settings).starting_cash, 0};
    }
    return cash;
}

double credits(const toml::table& profile) {
    if (!profile.contains("credits")) return 0;
    const auto amount = profile["credits"].value<double>();
    if (!amount || !std::isfinite(*amount)) throw std::runtime_error("Invalid profile credits");
    return *amount;
}

Wallets read_balances(const toml::table& data) {
    const auto* balances = data["balances"].as_table();
    if (data["version"].value_exact<int64_t>() != 1 || !balances)
        throw std::runtime_error("Unsupported Cash Control balance data");
    Wallets result;
    for (const auto& [key, row] : *balances) {
        const auto amount = row.value<double>();
        if (key.str().empty() || !amount || !std::isfinite(*amount))
            throw std::runtime_error("Invalid Cash Control balance entry");
        result.emplace(key.str(), *amount);
    }
    return result;
}

ProfileCash parse_profile_cash(const toml::table& profile, const fs::path& profile_file) {
    if (!profile.empty() && profile["start"].value_exact<int64_t>() != 1)
        throw std::runtime_error("Unsupported native player profile");
    ProfileCash result;
    result.legacy = credits(profile);
    if (const auto* scoped = profile["cash_control"].as_table()) {
        result.balances = read_balances(*scoped);
    } else {
        if (profile.contains("cash_control")) throw std::runtime_error("Invalid Cash Control profile table");
        const auto backup = read_optional(backup_path(profile_file));
        if (!backup.empty()) result.balances = read_balances(backup);
    }
    return result;
}

toml::table balance_table(const Wallets& balances) {
    toml::table entries;
    for (const auto& [key, amount] : balances) entries.insert(key, amount);
    return toml::table{{"version", 1}, {"balances", std::move(entries)}};
}

std::string encode(const toml::table& table) {
    std::ostringstream output;
    output << toml::toml_formatter{table} << '\n';
    auto payload = output.str();
    if (payload.size() > max_file_size) throw std::runtime_error("Cash Control data exceeds the profile size limit");
    return payload;
}

void replace_file(const fs::path& path, const std::string& contents) {
    auto temp = path;
    temp += L".tmp-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64());
    const auto file = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) throw std::system_error(GetLastError(), std::system_category());
    DWORD written = 0;
    const bool complete = WriteFile(file, contents.data(), static_cast<DWORD>(contents.size()), &written, nullptr) &&
                          written == contents.size() && FlushFileBuffers(file);
    const auto write_error = complete ? ERROR_SUCCESS : ERROR_WRITE_FAULT;
    CloseHandle(file);
    if (complete && MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return;
    const auto error = complete ? GetLastError() : write_error;
    DeleteFileW(temp.c_str());
    throw std::system_error(error, std::system_category(), "Could not replace the Cash Control file");
}

struct CashFileEdit {
    fs::path path;
    std::optional<std::string> original;
    std::string updated;
};

std::string encode_map_cash(std::string_view original, const toml::table& data) {
    const auto contents = encode(data);
    if (contents.size() > max_map_file_size / 2) throw std::runtime_error("Map cash settings exceed the file size limit.");
    const auto first_newline = original.find('\n');
    const auto newline = first_newline != original.npos && first_newline > 0 && original[first_newline - 1] == '\r'
        ? "\r\n" : "\n";
    size_t offset = original.substr(0, utf8_bom.size()) == utf8_bom ? utf8_bom.size() : 0;
    std::string result(original.substr(0, offset));
    std::istringstream stream(contents);
    for (std::string line; std::getline(stream, line);) {
        result.append(cash_comment);
        result.append(" ").append(line).append(newline);
    }
    if (result.size() > max_map_file_size) throw std::runtime_error("Map cash settings exceed the file size limit.");
    for (const auto& line : cash_comment_lines(original)) {
        result.append(original.substr(offset, line.begin - offset));
        offset = line.end;
    }
    result.append(original.substr(offset));
    return result;
}

void save_cash_files(const std::vector<CashFileEdit>& edits) {
    auto written = edits.begin();
    try {
        for (; written != edits.end(); ++written) replace_file(written->path, written->updated);
    } catch (...) {
        while (written != edits.begin()) {
            --written;
            try {
                if (written->original) replace_file(written->path, *written->original);
                else fs::remove(written->path);
            } catch (const std::exception& error) {
                framework::log(framework::LogLevel::error, "cash", "Could not restore cash settings after a failed save: %s", error.what());
            }
        }
        throw;
    }
}
} // namespace

std::optional<double> ProfileCash::balance(std::string_view key) const {
    const auto found = balances.find(key);
    if (found == balances.end()) return {};
    return found->second;
}

bool valid_cash_group(std::string_view group) {
    return group.size() <= cash_group_limit &&
           group.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") == group.npos;
}

bool valid_starting_cash(double amount) { return std::isfinite(amount) && amount >= 0; }

fs::path cash_map_path(const fs::path& filename, const fs::path& root) {
    const auto local = pricing_site::local_map(filename, root);
    if (!local.empty()) return local;
    const auto path = filename.lexically_normal();
    if (!workshop_layout(path, root)) return {};
    std::error_code error;
    if (!fs::is_regular_file(fs::symlink_status(path, error)) || error) return {};
    const auto canonical_root = fs::canonical(root, error);
    if (error) return {};
    const auto canonical_map = fs::canonical(path, error);
    return !error && workshop_layout(canonical_map, canonical_root) ? canonical_map : fs::path{};
}

MapCash read_map_cash(const fs::path& local_map) {
    if (local_map.empty()) return {};
    const auto data = map_cash_settings(local_map);
    auto settings = parse_map_cash(data);
    if (!workshop_item(local_map).empty()) settings.workshop_vehicle_group = workshop_vehicle_group(data);
    return settings;
}

std::string vehicle_cash_group(uintptr_t site) {
    auto module = GetModuleHandleW(L"paid_vehicles.dll");
    if (!module) module = GetModuleHandleW(L"paid_vehicles.1.dll");
    if (!module) return {};
    using ResolveGroup = int32_t (*)(uintptr_t, char*, size_t);
    const auto resolve = reinterpret_cast<ResolveGroup>(GetProcAddress(module, "PVGetCashGroup"));
    if (!resolve) return {};
    std::array<char, 33> id{};
    if (resolve(site, id.data(), id.size()) != 1 || id.back()) return {};
    return id.data();
}

std::string group_key(std::string_view group, std::string_view vehicle_group) {
    if (!group.empty()) return std::string(cash_group_prefix) + std::string(group);
    if (vehicle_group.size() == 32 && vehicle_group.find_first_not_of("0123456789abcdef") == vehicle_group.npos)
        return std::string(vehicle_group_prefix) + std::string(vehicle_group);
    return {};
}

std::optional<double> read_group_cash(const fs::path& local_map, std::string_view key) {
    if (key.empty()) return {};
    const auto stored = stored_group_cash(read_optional(group_cash_path(local_map)), key);
    const auto resolved = resolve_group_cash(installed_group_members(local_map, key), key, stored);
    if (resolved) return resolved->amount;
    return {};
}

void save_map_cash(const fs::path& local_map, const MapCash& loaded, const MapCash& draft, const GroupCashEdit& group) {
    if (local_map.empty() || !workshop_item(local_map).empty())
        throw std::runtime_error("Save a local copy of the map before changing its cash settings.");
    if (!valid_cash_group(draft.group)) throw std::runtime_error("Invalid Cash Control group name.");
    if (!valid_starting_cash(draft.starting_cash) || (!group.key.empty() && !valid_starting_cash(group.starting_cash)))
        throw std::runtime_error("Starting cash must be a finite, non-negative amount.");
    const auto registry_path = group_cash_path(local_map);
    auto lock_path = registry_path;
    lock_path += L".lock";
    const auto handle = CreateFileW(lock_path.c_str(), GENERIC_WRITE | DELETE, 0, nullptr, CREATE_NEW,
                                    FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (handle == INVALID_HANDLE_VALUE) throw std::runtime_error("Could not lock the cash settings. Check folder access and retry.");
    const std::unique_ptr<void, decltype(&CloseHandle)> lock(handle, &CloseHandle);

    auto original_map = read_map_text(local_map);
    auto embedded = embedded_map_cash(local_map, original_map);
    const bool has_embedded = embedded.has_value();
    auto data = has_embedded ? std::move(*embedded) : legacy_map_cash(local_map);
    const auto latest = parse_map_cash(data);
    if (latest.enabled != loaded.enabled || latest.group != loaded.group || latest.starting_cash != loaded.starting_cash)
        throw std::runtime_error("Cash settings changed on disk. Reopen Cash Control to reload them.");

    bool map_changed = (!has_embedded && !data.empty()) || draft.enabled != latest.enabled ||
                       draft.group != latest.group || draft.starting_cash != latest.starting_cash;
    std::vector<CashFileEdit> edits;
    std::optional<CashFileEdit> registry_edit;
    if (!group.key.empty()) {
        std::optional<std::string> original_registry;
        auto registry = read_optional(registry_path, max_file_size, &original_registry);
        const auto stored = stored_group_cash(registry, group.key);
        auto members = installed_group_members(local_map, group.key, true);
        const auto current = resolve_group_cash(members, group.key, stored);
        const auto current_amount = current ? std::optional<double>{current->amount} : std::nullopt;
        if (current_amount != group.loaded)
            throw std::runtime_error("The group's starting cash changed on disk. Reopen Cash Control to reload it.");

        GroupCash preset{group.starting_cash, current ? current->revision : 0};
        if (preset.revision <= 0 || current_amount != group.starting_cash) {
            if (preset.revision == std::numeric_limits<int64_t>::max())
                throw std::runtime_error("The group's starting cash revision limit has been reached.");
            preset.revision = preset.revision <= 0 ? 1 : preset.revision + 1;
        }
        map_changed = set_map_group_cash(data, group.key, preset) || map_changed;
        members.erase(local_map);
        for (auto& [peer_path, member] : members) {
            if (!member.original) continue;
            if (set_map_group_cash(member.settings, group.key, preset) || cash_comment_lines(*member.original).empty()) {
                const auto updated = encode_map_cash(*member.original, member.settings);
                edits.push_back({peer_path, std::move(member.original), updated});
            }
        }
        if (!stored || stored->amount != preset.amount || stored->revision != preset.revision) {
            if (registry.empty()) registry = toml::table{{"version", 1}, {"starting_cash", toml::table{}}};
            if (!registry.contains("starting_cash_revisions")) registry.insert("starting_cash_revisions", toml::table{});
            auto* revisions = registry["starting_cash_revisions"].as_table();
            if (!revisions) throw std::runtime_error("Invalid Cash Control group revisions.");
            registry["starting_cash"].as_table()->insert_or_assign(group.key, preset.amount);
            revisions->insert_or_assign(group.key, preset.revision);
            registry_edit = CashFileEdit{registry_path, std::move(original_registry), encode(registry)};
        }
    } else if (framework::release_features::linked_maps && data.contains("group_settings")) {
        data.erase("group_settings");
        map_changed = true;
    }

    if (map_changed) {
        data.insert_or_assign("version", 1);
        data.insert_or_assign("enabled", draft.enabled);
        if (draft.group.empty()) data.erase("group");
        else data.insert_or_assign("group", draft.group);
        if (data.contains("starting_cash") || draft.starting_cash != 0)
            data.insert_or_assign("starting_cash", draft.starting_cash);
        auto updated = encode_map_cash(original_map, data);
        edits.push_back({local_map, std::move(original_map), std::move(updated)});
    }
    if (registry_edit) edits.push_back(std::move(*registry_edit));
    save_cash_files(edits);
}

std::string wallet_key(const fs::path& local_map, std::string_view group) {
    if (!group.empty()) return std::string(group);
    const auto item = workshop_item(local_map);
    if (!item.empty()) return std::string(workshop_wallet_prefix) + item;
    return std::string(local_wallet_prefix) + local_map.stem().u8string();
}

ProfileCash read_cash(const fs::path& profile_file) {
    return parse_profile_cash(read_optional(profile_file), profile_file);
}

double open_wallet(const fs::path& profile_file, const std::string& key, const fs::path& local_map, double starting_cash) {
    auto profile = read_optional(profile_file);
    auto cash = parse_profile_cash(profile, profile_file);
    if (const auto saved = cash.balance(key)) return *saved;

    const bool grouped = key.compare(0, cash_group_prefix.size(), cash_group_prefix) == 0 ||
                         key.compare(0, vehicle_group_prefix.size(), vehicle_group_prefix) == 0;
    const auto starting_key = std::string_view(key).substr(0, key.find("/run/"));
    const auto seed = grouped ? read_group_cash(local_map, starting_key).value_or(0) : starting_cash;
    // Commit the initial balance before play starts so a second site cannot seed the same wallet.
    cash.balances.emplace(key, seed);
    if (profile.empty()) profile.insert("start", 1);
    profile.insert_or_assign("cash_control", balance_table(cash.balances));
    replace_file(profile_file, encode(profile));
    write_wallet_backup(profile_file, cash.balances);
    return seed;
}

std::string profile_payload(std::string_view native_payload, ProfileCash& cash, std::string_view key) {
    auto profile = toml::parse(native_payload);
    if (profile["start"].value_exact<int64_t>() != 1 || (profile.contains("classes") && !profile["classes"].is_array()))
        throw std::runtime_error("Unexpected native ownership payload");
    cash.balances.insert_or_assign(std::string(key), credits(profile));
    profile.insert_or_assign("credits", cash.legacy);
    profile.insert_or_assign("cash_control", balance_table(cash.balances));
    return encode(profile);
}

void write_wallet_backup(const fs::path& profile_file, const Wallets& balances) noexcept {
    try {
        replace_file(backup_path(profile_file), encode(balance_table(balances)));
    } catch (const std::exception& error) {
        framework::log(framework::LogLevel::warning, "cash", "Wallet saved, but its recovery copy could not be written: %s", error.what());
    }
}
} // namespace cash_control
