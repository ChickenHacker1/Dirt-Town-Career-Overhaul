#pragma once

#include "package/save_manager/linked_saves_api.h"

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace linked_saves {
namespace fs = std::filesystem;
using Id = std::string;

struct Marker {
    Id run, member, checkpoint;
    std::string encode() const;
    static std::optional<Marker> decode(std::string_view);
};
inline constexpr std::string_view marker_prefix = "linked_saves:1:";
bool valid_id(std::string_view);
Id new_id();
std::optional<Marker> read_marker(const fs::path&);
std::optional<Marker> find_marker(std::string_view bytes);

struct Member {
    Id group, id;
    fs::path map;
    bool enrolled = false;
};
struct Checkpoint {
    Id id;
    std::string file;
    uint64_t order;
};
struct Slot {
    Id member;
    bool started = false;
    std::vector<Checkpoint> checkpoints;
    fs::path map{}; // Explicit player-enrolled saves carry their own map identity.
};
struct Run {
    Id group, id;
    uint64_t number;
    std::string name;
    bool archived = false;
    std::map<Id, Slot> slots;
};
using Runs = std::map<Id, Run>;
struct Enrollment {
    Id group, run, member;
};
bool valid_group_name(std::string_view);

class Registry {
public:
    explicit Registry(fs::path profile);
    const fs::path profile;
    std::vector<Member> members() const;
    fs::path editable_map(const fs::path&) const;
    Member add_map(const fs::path&, const Id& group = {});
    Runs read() const;
    Id start(const Id& group, const Id& member);
    Enrollment enroll(const fs::path& map, const Id& run, const std::string& new_group_name);
    void begin_visit(const Id& run, const Id& member);
    bool commit(const Marker&, const fs::path& file, const fs::path& enrollment = {}, const std::string& name = {});
    int32_t manage(const Id& run, const std::string* name, const bool* archived);
    fs::path saves() const { return profile / L"saves"; }
private:
    void write(const Runs&) const;
    fs::path directory() const { return profile / L"save-manager"; }
};

inline constexpr size_t marker_size = marker_prefix.size() + 3 * 32 + 2;
static_assert(marker_size < 128);
}
