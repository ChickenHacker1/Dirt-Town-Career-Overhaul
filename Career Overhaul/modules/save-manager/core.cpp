#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <objbase.h>

#include "storage.hpp"

#include <algorithm>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <system_error>

#pragma comment(lib, "Ole32.lib")

namespace linked_saves {
namespace {
constexpr uintmax_t max_registry_size = 8 * 1024 * 1024;

[[noreturn]] void invalid() { throw std::runtime_error("Invalid Linked Saves registry"); }

bool component(std::string_view text) {
    return !text.empty() && text != "." && text != ".." &&
           text.find_first_of("/\\:\"<>|?*\r\n") == text.npos && text.find('\0') == text.npos &&
           text.back() != ' ' && text.back() != '.';
}

std::istringstream open_data(const fs::path& file) {
    const auto bytes = sm::linked_read(file);
    if (!bytes) return {};
    if (bytes->empty() || bytes->size() > max_registry_size) invalid();
    return std::istringstream(*bytes);
}

void replace_data(const fs::path& file, const std::string& bytes) {
    if (bytes.size() > max_registry_size) invalid();
    sm::linked_write(file, bytes);
}

class Lock {
    std::unique_lock<std::recursive_mutex> local{sm::writer};
public:
    explicit Lock(const fs::path& dir) {
        fs::create_directories(dir);
        const auto file = dir / L"registry.lock";
        for (unsigned attempt = 0; attempt < 20; ++attempt) {
            handle = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
                                 FILE_ATTRIBUTE_NORMAL, nullptr);
            if (handle != INVALID_HANDLE_VALUE) return;
            if (GetLastError() != ERROR_SHARING_VIOLATION) break;
            Sleep(10);
        }
        throw std::runtime_error("Could not lock the Linked Saves registry");
    }
    ~Lock() { CloseHandle(handle); }
    Lock(const Lock&) = delete;
    Lock& operator=(const Lock&) = delete;
private:
    HANDLE handle;
};
}

bool valid_id(std::string_view text) {
    return text.size() == 32 && text.find_first_not_of("0123456789abcdef") == text.npos;
}

bool valid_group_name(std::string_view name) {
    return !name.empty() && name.size() < LS_NAME_CAPACITY &&
           std::none_of(name.begin(), name.end(), [](unsigned char c) { return c < 32 || c == 127; }) &&
           name.find_first_not_of(' ') != name.npos;
}

static bool save_map_path(const fs::path& map) {
    return map.is_absolute() && map.native().size() <= 32767 && _wcsicmp(map.extension().c_str(), L".toml") == 0 &&
           map.native().find_first_of(L"\r\n") == std::wstring::npos &&
           map.native().find(L'\0') == std::wstring::npos;
}

Id new_id() {
    GUID guid{};
    if (FAILED(CoCreateGuid(&guid))) throw std::runtime_error("Could not create a save ID");
    constexpr char hex[] = "0123456789abcdef";
    Id result;
    for (const auto byte : reinterpret_cast<const unsigned char(&)[16]>(guid)) {
        result += hex[byte >> 4];
        result += hex[byte & 15];
    }
    return result;
}

std::string Marker::encode() const {
    return std::string(marker_prefix) + run + ':' + member + ':' + checkpoint;
}

std::optional<Marker> Marker::decode(std::string_view text) {
    if (text.size() != marker_size || text.substr(0, marker_prefix.size()) != marker_prefix) return {};
    text.remove_prefix(marker_prefix.size());
    if (text[32] != ':' || text[65] != ':' || !valid_id(text.substr(0, 32)) ||
        !valid_id(text.substr(33, 32)) || !valid_id(text.substr(66))) return {};
    return Marker{Id(text.substr(0, 32)), Id(text.substr(33, 32)), Id(text.substr(66))};
}

std::optional<Marker> find_marker(std::string_view bytes) {
    std::optional<Marker> found;
    for (auto offset = bytes.find(marker_prefix, 1); offset != bytes.npos;
         offset = bytes.find(marker_prefix, offset + 1)) {
        if (static_cast<unsigned char>(bytes[offset - 1]) != marker_size) continue;
        auto item = Marker::decode(bytes.substr(offset, marker_size));
        if (!item || found) return {};
        found = std::move(item);
    }
    return found;
}

std::optional<Marker> read_marker(const fs::path& file) {
    if (!fs::is_regular_file(fs::symlink_status(file))) return {};
    // Refuse a file that Dirt Town is still writing.
    const auto input = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                   FILE_ATTRIBUTE_NORMAL, nullptr);
    if (input == INVALID_HANDLE_VALUE) return {};
    struct Close { HANDLE file; ~Close() { CloseHandle(file); } } close{input};
    LARGE_INTEGER size;
    if (!GetFileSizeEx(input, &size) || size.QuadPart <= static_cast<LONGLONG>(marker_size)) return {};
    char magic[8];
    DWORD read = 0;
    if (!ReadFile(input, magic, sizeof magic, &read, nullptr) || read != sizeof magic ||
        std::string_view(magic, sizeof magic) != "DIGSAVEG") return {};
    const auto count = static_cast<DWORD>(std::min<LONGLONG>(size.QuadPart, 1024 * 1024));
    LARGE_INTEGER offset{};
    offset.QuadPart = size.QuadPart - count;
    if (!SetFilePointerEx(input, offset, nullptr, FILE_BEGIN)) return {};
    std::string bytes(count, '\0');
    if (!ReadFile(input, bytes.data(), count, &read, nullptr) || read != count) return {};
    return find_marker(bytes);
}

Registry::Registry(fs::path path) : profile(std::move(path)) {}

std::vector<Member> Registry::members() const {
    auto input = open_data(directory() / L"groups.txt");
    std::vector<Member> result;
    if (input.str().empty()) return result;
    std::string version;
    if (!(input >> version) || version != "linked-saves-groups-1")
        throw std::runtime_error("Expected linked-saves-groups-1 in groups.txt");
    std::map<Id, bool> ids;
    for (std::string group, member, map; input >> group;) {
        if (!(input >> member >> std::quoted(map)) || !valid_id(group) || !valid_id(member) ||
            !component(map) || !ids.emplace(member, true).second || result.size() >= 4096)
            throw std::runtime_error("Invalid or duplicate member in Linked Saves groups.txt");
        auto stem = fs::u8path(map);
        auto path = profile / L"sites" / stem / (stem.native() + L".toml");
        for (const auto& existing : result)
            if (_wcsicmp(existing.map.c_str(), path.c_str()) == 0)
                throw std::runtime_error("A map appears more than once in Linked Saves groups.txt");
        result.push_back({std::move(group), std::move(member), std::move(path)});
    }
    if (!input.eof() || input.bad()) invalid();
    return result;
}

fs::path Registry::editable_map(const fs::path& file) const {
    const auto path = file.lexically_normal();
    const auto sites = profile / L"sites";
    const auto map_folder = path.parent_path();
    if (!path.is_absolute() || _wcsicmp(map_folder.parent_path().c_str(), sites.c_str()) != 0 ||
        _wcsicmp(path.extension().c_str(), L".toml") != 0 ||
        _wcsicmp(path.stem().c_str(), map_folder.filename().c_str()) != 0 ||
        !component(map_folder.filename().u8string())) return {};
    std::error_code error;
    if (!fs::is_regular_file(fs::symlink_status(path, error)) || error) return {};
    const auto canonical = fs::canonical(path, error);
    return !error && _wcsicmp(canonical.c_str(), path.c_str()) == 0 ? canonical : fs::path{};
}

Member Registry::add_map(const fs::path& map, const Id& group) {
    const Lock lock(directory());
    const auto local = editable_map(map);
    if (local.empty()) throw std::runtime_error("Save the map as a local site before linking it.");

    auto configured = members();
    const auto already = std::find_if(configured.begin(), configured.end(), [&](const Member& entry) {
        return _wcsicmp(entry.map.c_str(), local.c_str()) == 0;
    });
    if (already != configured.end()) {
        if (already->group == group) return *already;
        throw std::runtime_error("This map already belongs to a group. Reopen Linked Saves to see it.");
    }
    if (!group.empty() && std::none_of(configured.begin(), configured.end(), [&](const Member& entry) {
        return entry.group == group;
    })) throw std::runtime_error("That group is no longer available. Reopen Linked Saves and choose a group.");
    if (configured.size() >= 4096) throw std::runtime_error("Linked Saves has reached the limit for configured maps.");
    const Member added{group.empty() ? new_id() : group, new_id(), local};
    configured.push_back(added);
    std::ostringstream data;
    data << "linked-saves-groups-1\n";
    for (const auto& entry : configured)
        data << entry.group << ' ' << entry.id << ' ' << std::quoted(entry.map.parent_path().filename().u8string()) << '\n';
    replace_data(directory() / L"groups.txt", data.str());
    return added;
}

Runs Registry::read() const {
    auto input = open_data(directory() / L"runs.txt");
    Runs runs;
    if (input.str().empty()) return runs;
    std::string version;
    if (!(input >> version) || (version != "linked-saves-runs-1" && version != "linked-saves-runs-2")) invalid();
    for (std::string type; input >> type;) {
        if (type == "run") {
            Run run{};
            if (!(input >> run.group >> run.id >> run.number >> run.archived >> std::quoted(run.name)) ||
                !valid_id(run.group) || !valid_id(run.id) || !run.number || run.name.size() >= LS_NAME_CAPACITY ||
                !runs.emplace(run.id, run).second) invalid();
        } else if (type == "slot") {
            Id run, member;
            bool started;
            if (!(input >> run >> member >> started) || !runs.count(run) || !valid_id(member) ||
                !runs.at(run).slots.emplace(member, Slot{member, started, {}}).second) invalid();
        } else if (type == "save") {
            Id run, member;
            Checkpoint checkpoint{};
            if (!(input >> run >> member >> checkpoint.id >> checkpoint.order >> std::quoted(checkpoint.file)) ||
                !runs.count(run) || !runs.at(run).slots.count(member) || !valid_id(checkpoint.id) ||
                !checkpoint.order || !component(checkpoint.file)) invalid();
            auto& slot = runs.at(run).slots.at(member);
            if (!slot.started || (!slot.checkpoints.empty() && slot.checkpoints.back().order >= checkpoint.order))
                invalid();
            slot.checkpoints.push_back(std::move(checkpoint));
        } else if (type == "site" && version == "linked-saves-runs-2") {
            Id run, member;
            std::string map;
            if (!(input >> run >> member >> std::quoted(map)) || !runs.count(run) ||
                !runs.at(run).slots.count(member)) invalid();
            auto& slot = runs.at(run).slots.at(member);
            auto path = fs::u8path(map).lexically_normal();
            if (!slot.map.empty() || !save_map_path(path)) invalid();
            slot.map = std::move(path);
        } else invalid();
    }
    if (!input.eof() || input.bad()) invalid();
    for (const auto& [id, run] : runs)
        if (run.slots.empty()) invalid();
    return runs;
}

void Registry::write(const Runs& runs) const {
    std::ostringstream data;
    const bool enrolled = std::any_of(runs.begin(), runs.end(), [](const auto& pair) {
        const auto& slots = pair.second.slots;
        return std::any_of(slots.begin(), slots.end(), [](const auto& slot) { return !slot.second.map.empty(); });
    });
    data << (enrolled ? "linked-saves-runs-2\n" : "linked-saves-runs-1\n");
    for (const auto& [id, run] : runs) {
        data << "run " << run.group << ' ' << id << ' ' << run.number << ' ' << run.archived << ' '
             << std::quoted(run.name) << '\n';
        for (const auto& [member, slot] : run.slots) {
            data << "slot " << id << ' ' << member << ' ' << slot.started << '\n';
            if (!slot.map.empty())
                data << "site " << id << ' ' << member << ' ' << std::quoted(slot.map.u8string()) << '\n';
            for (const auto& checkpoint : slot.checkpoints)
                data << "save " << id << ' ' << member << ' ' << checkpoint.id << ' ' << checkpoint.order << ' '
                     << std::quoted(checkpoint.file) << '\n';
        }
    }
    replace_data(directory() / L"runs.txt", data.str());
}

Id Registry::start(const Id& group, const Id& member) {
    const Lock lock(directory());
    auto runs = read();
    Run run{group, new_id(), 1, {}, false, {}};
    for (const auto& [id, previous] : runs)
        if (group == previous.group) {
            if (previous.number == UINT64_MAX) invalid();
            run.number = std::max(run.number, previous.number + 1);
        }
    run.name = "Run " + std::to_string(run.number);
    for (const auto& entry : members())
        if (entry.group == group) run.slots.emplace(entry.id, Slot{entry.id, entry.id == member, {}});
    if (!run.slots.count(member)) throw std::runtime_error("Map is no longer in the Linked Saves group");
    runs.emplace(run.id, run);
    write(runs);
    return run.id;
}

Enrollment Registry::enroll(const fs::path& map, const Id& target, const std::string& new_group_name) {
    const auto path = map.lexically_normal();
    if (!save_map_path(path)) throw std::runtime_error("The current site could not be identified.");
    if (target.empty() == new_group_name.empty() || (target.empty() && !valid_group_name(new_group_name)))
        throw std::runtime_error("Choose an existing group or enter a name for a new group.");
    const Lock lock(directory());
    auto runs = read();
    auto selected = runs.find(target);
    if (target.empty()) {
        const auto id = new_id();
        selected = runs.emplace(id, Run{id, id, 1, new_group_name, false, {}}).first;
    } else if (selected == runs.end() || selected->second.archived) {
        throw std::runtime_error("That linked save group is no longer available.");
    }
    auto& run = selected->second;
    const auto member = new_id();
    run.slots.emplace(member, Slot{member, true, {}, path});
    write(runs);
    return {run.group, run.id, member};
}

void Registry::begin_visit(const Id& run, const Id& member) {
    const Lock lock(directory());
    auto runs = read();
    auto& record = runs.at(run);
    if (record.archived) throw std::runtime_error("This slot cannot start fresh");
    const auto existing = record.slots.find(member);
    if (existing != record.slots.end() && !existing->second.map.empty())
        throw std::runtime_error("Open a checkpoint for this linked save.");
    const auto configured = members();
    if (std::none_of(configured.begin(), configured.end(), [&](const Member& entry) {
        return entry.id == member && entry.group == record.group;
    })) throw std::runtime_error("Map is no longer in the Linked Saves group");
    auto& slot = record.slots.try_emplace(member, Slot{member, false, {}}).first->second;
    if (!slot.checkpoints.empty()) throw std::runtime_error("This slot cannot start fresh");
    if (slot.started) return;
    slot.started = true;
    write(runs);
}

bool Registry::commit(const Marker& marker, const fs::path& file, const fs::path& enrollment, const std::string& name) {
    if (file.parent_path() != saves() || !component(file.filename().u8string())) return false;
    const Lock lock(directory());
    auto runs = read();
    if (!enrollment.empty()) {
        if (!valid_id(marker.run) || !valid_id(marker.member) || !save_map_path(enrollment)) invalid();
        if (!runs.count(marker.run)) {
            if (!valid_group_name(name)) invalid();
            runs.emplace(marker.run,Run{marker.run, marker.run, 1, name, false, {}});
        }
        auto& group = runs.at(marker.run);
        if (group.archived) invalid();
        auto& entry = group.slots.try_emplace(marker.member,Slot{marker.member,true,{},enrollment}).first->second;
        if (entry.map != enrollment) invalid();
    }
    const auto run = runs.find(marker.run);
    if (run == runs.end()) return false;
    const auto slot = run->second.slots.find(marker.member);
    if (slot == run->second.slots.end() || !slot->second.started) return false;
    auto& checkpoints = slot->second.checkpoints;
    for (const auto& checkpoint : checkpoints)
        if (checkpoint.id == marker.checkpoint) return false;
    const auto order = checkpoints.empty() ? 1 : checkpoints.back().order + 1;
    if (!order) invalid();
    checkpoints.push_back({marker.checkpoint, file.filename().u8string(), order});
    write(runs);
    return true;
}

int32_t Registry::manage(const Id& id, const std::string* name, const bool* archived) {
    const Lock lock(directory());
    auto runs = read();
    auto run = runs.find(id);
    if (run == runs.end()) return LS_NOT_FOUND;
    if (name) run->second.name = *name;
    if (archived) run->second.archived = *archived;
    write(runs);
    return LS_OK;
}
}
