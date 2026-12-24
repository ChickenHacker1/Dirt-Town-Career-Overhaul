#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <modloader.h>

#include "checkpoints.hpp"
#include "new_save.hpp"
#include "editor.hpp"
#include "../framework/site_register.hpp"
#include "new_save_client.hpp"

#include <atomic>
#include <array>
#include <cstring>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <tuple>
#include <utility>

extern "C" __declspec(dllexport) const LSApi* LSGetApi(uint32_t requested);

namespace {
using namespace linked_saves;
namespace gui = framework::gui;
namespace board = framework::site_register::detail;
constexpr char mod_id[] = "save_manager";
constexpr char section_id[] = "linked_saves";
constexpr char version[] = "0.1.13";
constexpr uintptr_t selected_offset = 0x178;
constexpr uintptr_t save_list_offset = 0xA0;
constexpr uintptr_t site_stride = 0xE8;
constexpr uintptr_t save_stride = 0x100;
constexpr uintptr_t loaded_offset = 0x3A8;
constexpr uintptr_t collected_offset = 0x3C8;
constexpr uintptr_t online_offset = 0x163B8;
constexpr uintptr_t editor_offset = 0x10740;
constexpr uintptr_t read_only_offset = 0x163BA;

struct Command {
    unsigned action, padding;
    size_t site, save;
    char* text;
    size_t text_size;
    char storage[16];
    uint64_t detail;
    uint8_t flags;
};
static_assert(sizeof(Command) == 0x48 && offsetof(Command, flags) == 0x40);

struct NativeString { const char* data; size_t size; char storage[16]; };
// Build 27535554 stores element counts in both the register and checkpoint lists.
struct NativeList { uintptr_t first; size_t count; };
struct NativeRange { uintptr_t first; size_t count, capacity; };
static_assert(sizeof(NativeString) == 0x20 && sizeof(NativeRange) == 0x18);
using Menu = Command* (*)(Command*, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t);
using Play = int (*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t,
                     uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t);
using Load = void (*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t);
using Apply = void (*)(uintptr_t, uintptr_t, uintptr_t, float, uintptr_t);
using Collect = bool (*)(uintptr_t, uintptr_t, uintptr_t);
using Write = bool (*)(const NativeString*, const char*, size_t);
using Pause = int (*)(uintptr_t, unsigned, uintptr_t, bool, unsigned, unsigned,
                      uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, bool,
                      uintptr_t, uintptr_t, unsigned, uintptr_t);

const MLApi* loader;
void* original_menu;
void* original_play;
void* original_secondary;
void* original_credits;
namespace panel = framework::gui::new_save::detail;
void* original_load;
void* original_apply;
void* original_collect[2];
void* original_write;
void* original_pause;
void (*reserve_strings)(NativeRange*, size_t);
void (*construct_string)(NativeString*, const char*, size_t);
void (*destroy_string)(NativeString*);
const NativeString* (*player_directory)();
std::atomic<bool> installed{false};
std::atomic<DWORD> gameplay_thread{0};

struct Request {
    LSLaunch selection;
    uint64_t id;
    fs::path profile, map, checkpoint;
};
struct GroupChoice {
    std::vector<std::pair<Id, std::string>> groups;
    std::array<char, LS_NAME_CAPACITY> name{};
    std::array<char, LS_NAME_CAPACITY> name_draft{};
    size_t selected = 0;
    bool creating = false;

    bool valid() const {
        return creating ? valid_group_name(name.data()) : selected > 0 && selected <= groups.size();
    }
    bool empty() const { return !creating && selected == 0; }
    Enrollment add(Registry& registry, const fs::path& map) const {
        return creating ? registry.enroll(map, {}, name.data()) :
                          registry.enroll(map, groups.at(selected - 1).first, {});
    }
};
struct Session {
    LSContext context{};
    uintptr_t site = 0;
    bool opened = false, information = false, recovery = false;
    fs::path profile, map;
    sm::LegacySource source;
    std::optional<GroupChoice> pause_choice, pending_choice;
    std::optional<Enrollment> pending_member;
};
struct Observation { uint64_t id; LSObserver callback; void* user; };
using Completion=sm::Receipt;
struct Register {
    fs::path profile;
    std::vector<fs::path> maps;
    std::vector<Member> members;
    Runs runs;
    std::map<std::string, Marker> saves;
};
std::optional<Request> queued, accepted;
struct SaveSelection {
    fs::path map;
    sm::LegacySource source;
};
SaveSelection selected_save;
Session* session;
Register browser;
std::mutex completion_mutex;
std::vector<Completion> completions;
std::vector<Observation> observers;
uint64_t next_handle = 0;
bool dispatching = false;
bool picker = false;
std::string notice;
uint64_t refresh_at = 0;

void include_unvisited_maps(Register& snapshot) {
    // A new member can be selected before its slot is written on first visit.
    for (auto& [id, run] : snapshot.runs)
        for (const auto& member : snapshot.members)
            if (run.group == member.group && !member.enrolled)
                run.slots.try_emplace(member.id, Slot{member.id, false, {}});
}

void include_enrolled_maps(Register& snapshot) {
    snapshot.members.erase(std::remove_if(snapshot.members.begin(), snapshot.members.end(),
        [](const Member& member) { return member.enrolled; }), snapshot.members.end());
    for (const auto& [id, run] : snapshot.runs)
        for (const auto& [member, slot] : run.slots)
            if (!slot.map.empty()) snapshot.members.push_back({run.group, member, slot.map, true});
    include_unvisited_maps(snapshot);
}

void log(const char* message) {
    if (loader && loader->Log) loader->Log(mod_id, "%s", message);
}

template<size_t N>
void copy(char (&target)[N], std::string_view source) {
    const auto bytes = std::min(source.size(), N - 1);
    if (bytes) std::memcpy(target, source.data(), bytes);
    target[bytes] = '\0';
}

bool same_path(const fs::path& a, const fs::path& b) {
    return !a.empty() && !b.empty() && _wcsicmp(a.c_str(), b.c_str()) == 0;
}

fs::path native_path(uintptr_t address) {
    NativeString raw{};
    if (!board::read(address, &raw, sizeof raw) || !raw.data || !raw.size || raw.size > 32767) return {};
    std::string bytes(raw.size, '\0');
    if (!board::read(reinterpret_cast<uintptr_t>(raw.data), bytes.data(), bytes.size()) ||
        bytes.find('\0') != bytes.npos) return {};
    return fs::u8path(bytes).lexically_normal();
}

fs::path active_profile() {
    const auto path = native_path(reinterpret_cast<uintptr_t>(player_directory()));
    if (path.empty()) return {};
    std::error_code error;
    auto player = fs::weakly_canonical(path, error);
    if (error || !player.is_absolute() || _wcsicmp(player.filename().c_str(), L"player") != 0) return {};
    return player.parent_path();
}

bool playable(uintptr_t site) {
    return site && !*reinterpret_cast<const uint8_t*>(site+editor_offset) &&
           !*reinterpret_cast<const uint8_t*>(site+read_only_offset);
}
unsigned role(uintptr_t site) {
    if(!*reinterpret_cast<const uint8_t*>(site+online_offset)) return SM_SOLO;
    return *reinterpret_cast<const uint8_t*>(site+0x15B39) ? SM_HOST : SM_GUEST;
}
bool is_guest(uintptr_t site) { return role(site)==SM_GUEST; }

bool manageable(uintptr_t site) {
    return site && !*reinterpret_cast<const uint8_t*>(site + online_offset) &&
           !*reinterpret_cast<const uint8_t*>(site + editor_offset) &&
           !*reinterpret_cast<const uint8_t*>(site + read_only_offset);
}

void emit(uint32_t event, const LSContext& context) {
    const bool previous = std::exchange(dispatching, true);
    for (const auto& listener : observers) {
        try { listener.callback(event, &context, listener.user); }
        catch (...) { log("A Linked Saves observer threw an exception"); }
    }
    dispatching = previous;
}

LSContext make_context(const fs::path& profile, const Run& run, const Marker& marker) {
    LSContext out{};
    out.state = LS_READY;
    copy(out.profile, profile.filename().u8string());
    copy(out.group, run.group);
    copy(out.run, marker.run);
    copy(out.member, marker.member);
    copy(out.checkpoint, marker.checkpoint);
    return out;
}

void drain_commits() {
    std::vector<Completion> events;
    {
        const std::lock_guard lock(completion_mutex);
        events.swap(completions);
    }
    for(auto& event:events) {
        if(!session||!same_path(session->profile,event.root)||event.session!=sm::ctx.session) continue;
        try {
            if(!event.error.empty()&&loader->Toast) loader->Toast(event.error.c_str());
            if(!event.success) {
                sm::notify(SM_CHECKPOINT_FAILED,event.checkpoint.c_str());
                continue;
            }
            sm::set_id(sm::ctx.checkpoint,event.checkpoint);
            sm::live.checkpoint=event.checkpoint;
            if constexpr(sm::linking) if(!event.run.empty()) {
                const auto runs=Registry(event.root).read();
                const auto& run=runs.at(event.run);
                sm::link(run.group,event.run,event.member);
                auto& ctx=session->context;
                if(session->pending_member) {
                    ctx=make_context(event.root,run,{event.run,event.member,event.checkpoint});
                    ctx.launch_kind=session->pending_choice->creating?LS_NEW_RUN:LS_FIRST_VISIT;
                    session->pending_member.reset(); session->pending_choice.reset();
                    emit(LS_CONTEXT_READY,ctx);
                    if(loader->Toast) loader->Toast("Save added to its linked save group.");
                }
                copy(ctx.checkpoint,event.checkpoint);
                emit(LS_CHECKPOINT_COMMITTED,ctx);
                if(same_path(event.root,browser.profile)) {
                    browser.runs=runs;
                    include_enrolled_maps(browser);
                    browser.saves[event.file]={event.run,event.member,event.checkpoint};
                }
            }
            sm::notify(SM_CHECKPOINT_COMMITTED,event.checkpoint.c_str());
        } catch(const std::exception& e) { sm::stop(e.what());log(e.what()); }
    }
}

const Member* find_member(const Register& snapshot, std::string_view group, std::string_view member) {
    for (const auto& entry : snapshot.members)
        if (entry.group == group && entry.id == member) return &entry;
    return nullptr;
}

const Member* map_member(const Register& snapshot, const fs::path& map) {
    for (const auto& entry : snapshot.members)
        if (!entry.enrolled && same_path(entry.map, map)) return &entry;
    return nullptr;
}

bool available(const Register& snapshot, const Member* member) {
    return member && std::any_of(snapshot.maps.begin(), snapshot.maps.end(),
        [&](const fs::path& map) { return same_path(map, member->map); });
}

bool matches(const Marker& marker, const Run& run, const Slot& slot, const Checkpoint& checkpoint) {
    return marker.run == run.id && marker.member == slot.member && marker.checkpoint == checkpoint.id;
}

bool present(const Register& snapshot, const Run& run, const Slot& slot, const Checkpoint& checkpoint) {
    const auto it = snapshot.saves.find(checkpoint.file);
    return it != snapshot.saves.end() && matches(it->second, run, slot, checkpoint);
}

uint32_t slot_status(const Register& snapshot, const Run& run, const Slot& slot) {
    if (!slot.started) return LS_UNVISITED;
    if (slot.checkpoints.empty()) return LS_INTERRUPTED;
    return std::any_of(slot.checkpoints.begin(), slot.checkpoints.end(),
                       [&](const Checkpoint& cp) { return present(snapshot, run, slot, cp); })
        ? LS_HAS_CHECKPOINT : LS_MISSING_CHECKPOINT;
}

void refresh(uintptr_t paths) {
    Register fresh;
    fresh.profile = active_profile();
    if (fresh.profile.empty()) { browser = {}; return; }
    NativeList maps{};
    if (board::read(paths, &maps, sizeof maps) && maps.first && maps.count <= 4096 &&
        maps.count <= (UINTPTR_MAX - maps.first) / board::path_stride) {
        const board::PathRange range{maps.first, maps.first + maps.count * board::path_stride};
        for (size_t row = 0; row < maps.count; ++row)
            fresh.maps.push_back(board::row_path(range, row).lexically_normal());
    }
    sm::recover_files(fresh.profile);
    Registry registry(fresh.profile);
    fresh.members = registry.members();
    fresh.runs = registry.read();
    const auto folder = registry.saves();
    if (!fresh.runs.empty() && fs::is_directory(folder)) {
        std::vector<std::pair<fs::file_time_type, fs::path>> recovery;
        for (const auto& file : fs::directory_iterator(folder)) {
            if (_wcsicmp(file.path().extension().c_str(), L".save") != 0) continue;
            const auto marker = read_marker(file.path());
            if (!marker || !fresh.runs.count(marker->run)) continue;
            const auto& run = fresh.runs.at(marker->run);
            const auto slot = run.slots.find(marker->member);
            if (slot == run.slots.end() || !slot->second.started) continue;
            fresh.saves.emplace(file.path().filename().u8string(), *marker);
            const auto& checkpoints = slot->second.checkpoints;
            if (std::none_of(checkpoints.begin(), checkpoints.end(),
                             [&](const Checkpoint& cp) { return cp.id == marker->checkpoint; })) {
                std::error_code error;
                const auto time = file.last_write_time(error);
                if (!error) recovery.emplace_back(time, file.path());
            }
        }
        // A native write can finish just before the game exits or the index write fails.
        std::sort(recovery.begin(), recovery.end());
        for (const auto& [time, file] : recovery) {
            const auto marker = read_marker(file);
            if (!marker) continue;
            try { registry.commit(*marker, file); }
            catch (const std::exception& error) { log(error.what()); }
        }
        if (!recovery.empty()) fresh.runs = registry.read();
    }
    include_enrolled_maps(fresh);
    // Resolve renamed checkpoints by marker, keeping the indexed path when
    // both a copy and the original survive.
    for(auto& [run_id,run]:fresh.runs) for(auto& [slot_id,slot]:run.slots)
        for(auto& cp:slot.checkpoints) {
            if(present(fresh,run,slot,cp)) continue;
            for(auto& [filename,marker]:fresh.saves)
                if(matches(marker,run,slot,cp)) {cp.file=filename;break;}
        }
    browser = std::move(fresh);
}

bool active_thread() {
    return installed && gameplay_thread.load() == GetCurrentThreadId();
}

bool valid_field(const char (&id)[LS_ID_CAPACITY]) {
    return id[LS_ID_CAPACITY - 1] == '\0' && (!*id || valid_id(id));
}

bool fields_valid(const LSLaunch& input) {
    return valid_field(input.group) && valid_field(input.run) &&
           valid_field(input.member) && valid_field(input.checkpoint);
}

bool passes(const LSEntry& row, const LSLaunch* filter) {
    return !filter || ((!*filter->group || !std::strcmp(filter->group, row.group)) &&
        (!*filter->run || !std::strcmp(filter->run, row.run)) &&
        (!*filter->member || !std::strcmp(filter->member, row.member)) &&
        (!*filter->checkpoint || !std::strcmp(filter->checkpoint, row.checkpoint)));
}

int32_t api_context(LSContext* out) {
    if (!out) return LS_INVALID_ARGUMENT;
    if (!active_thread()) return LS_UNAVAILABLE;
    *out = session ? session->context : LSContext{};
    if(session&&!sm::ctx.ready&&out->state==LS_READY)
        out->state=sm::reason.empty()?LS_RESOLVING:LS_FAILED;
    return LS_OK;
}

int32_t api_entry(uint32_t kind, const LSLaunch* filter, uint32_t index, LSEntry* out) {
    if (!out || kind < LS_GROUP || kind > LS_CHECKPOINT || (filter && !fields_valid(*filter)))
        return LS_INVALID_ARGUMENT;
    if (!active_thread() || browser.profile.empty()) return LS_UNAVAILABLE;
    auto send = [&](const LSEntry& entry) {
        if (!passes(entry, filter) || index-- != 0) return false;
        *out = entry;
        return true;
    };
    try {
        if (kind == LS_GROUP) {
            std::map<Id, bool> groups;
            for (const auto& member : browser.members) groups[member.group] |= available(browser, &member);
            for (const auto& [group, installed_map] : groups) {
                LSEntry row{};
                row.kind = kind;
                row.available = installed_map;
                copy(row.group, group);
                const auto named = browser.runs.find(group);
                if (named != browser.runs.end() && named->second.group == group)
                    copy(row.name, named->second.name);
                if (send(row)) return LS_OK;
            }
        } else {
            for (const auto& [id, run] : browser.runs) {
                LSEntry row{};
                row.kind = kind;
                row.archived = run.archived;
                row.order = run.number;
                copy(row.group, run.group);
                copy(row.run, id);
                if (kind == LS_RUN) {
                    copy(row.name, run.name);
                    row.available = std::any_of(run.slots.begin(), run.slots.end(), [&](const auto& pair) {
                        return available(browser, find_member(browser, run.group, pair.first));
                    });
                    if (send(row)) return LS_OK;
                    continue;
                }
                for (const auto& [member_id, slot] : run.slots) {
                    auto item = row;
                    const auto* member = find_member(browser, run.group, member_id);
                    copy(item.member, member_id);
                    item.available = available(browser, member);
                    item.slot_state = slot_status(browser, run, slot);
                    if (member) copy(item.name, member->map.stem().u8string());
                    if (kind == LS_SLOT) {
                        if (send(item)) return LS_OK;
                        continue;
                    }
                    for (const auto& cp : slot.checkpoints) {
                        copy(item.checkpoint, cp.id);
                        copy(item.name, cp.file);
                        item.order = cp.order;
                        item.available = available(browser, member) && present(browser, run, slot, cp);
                        if (send(item)) return LS_OK;
                    }
                }
            }
        }
    } catch (...) { return LS_IO_ERROR; }
    return LS_END;
}

int32_t resolve(const LSLaunch& input, Request& request) {
    if (!fields_valid(input) || !*input.group || !*input.member) return LS_INVALID_ARGUMENT;
    const auto* member = find_member(browser, input.group, input.member);
    if (!available(browser, member)) return LS_MAP_UNAVAILABLE;
    request = {input, 0, browser.profile, member->map, {}};
    if (member->enrolled && input.kind != LS_RESUME) return LS_CONFLICT;
    if (input.kind == LS_NEW_RUN) return !*input.run && !*input.checkpoint ? LS_OK : LS_INVALID_ARGUMENT;
    if ((input.kind != LS_FIRST_VISIT && input.kind != LS_RESUME) || !*input.run) return LS_INVALID_ARGUMENT;
    const auto run = browser.runs.find(input.run);
    if (run == browser.runs.end() || run->second.group != input.group ||
        !run->second.slots.count(input.member)) return LS_NOT_FOUND;
    if (run->second.archived) return LS_CONFLICT;
    const auto& slot = run->second.slots.at(input.member);
    if (input.kind == LS_FIRST_VISIT) {
        if (*input.checkpoint) return LS_INVALID_ARGUMENT;
        return slot.checkpoints.empty() ? LS_OK : LS_CONFLICT;
    }
    for (auto cp = slot.checkpoints.rbegin(); cp != slot.checkpoints.rend(); ++cp) {
        if (*input.checkpoint && cp->id != input.checkpoint) continue;
        if (!present(browser, run->second, slot, *cp)) continue;
        copy(request.selection.checkpoint, cp->id);
        request.checkpoint = Registry(request.profile).saves() / fs::u8path(cp->file);
        return LS_OK;
    }
    return LS_CHECKPOINT_MISSING;
}

int32_t api_launch(const LSLaunch* input, uint64_t* request_id) {
    if (!input || !request_id) return LS_INVALID_ARGUMENT;
    if (!active_thread() || browser.profile.empty()) return LS_UNAVAILABLE;
    if (dispatching || session || queued || accepted) return LS_BUSY;
    try {
        Request request{};
        const auto result = resolve(*input, request);
        if (result != LS_OK) return result;
        request.id = ++next_handle;
        *request_id = request.id;
        queued = std::move(request);
        return LS_OK;
    } catch (...) { return LS_IO_ERROR; }
}

int32_t manage(const char* id, const std::string* name, const bool* archived) {
    if (!id || !valid_id(id)) return LS_INVALID_ARGUMENT;
    if (!active_thread() || browser.profile.empty()) return LS_UNAVAILABLE;
    if (dispatching || session || queued || accepted) return LS_BUSY;
    try {
        Registry registry(browser.profile);
        const auto result = registry.manage(id, name, archived);
        if (result == LS_OK) {
            browser.runs = registry.read();
            include_enrolled_maps(browser);
        }
        return result;
    } catch (...) { return LS_IO_ERROR; }
}

int32_t api_rename(const char* id, const char* name) {
    if (!name) return LS_INVALID_ARGUMENT;
    try {
        std::string label(name);
        if (label.empty() || label.size() >= LS_NAME_CAPACITY || label.find_first_of("\r\n\t") != label.npos)
            return LS_INVALID_ARGUMENT;
        return manage(id, &label, nullptr);
    } catch (...) { return LS_IO_ERROR; }
}

int32_t api_archive(const char* id, uint32_t archive) {
    if (archive > 1) return LS_INVALID_ARGUMENT;
    const bool archived = archive != 0;
    return manage(id, nullptr, &archived);
}

int32_t api_subscribe(LSObserver observer, void* user, uint64_t* id) {
    if (!observer || !id) return LS_INVALID_ARGUMENT;
    if (!active_thread()) return LS_UNAVAILABLE;
    if (dispatching) return LS_BUSY;
    try {
        observers.push_back({++next_handle, observer, user});
        *id = next_handle;
        return LS_OK;
    } catch (...) { return LS_IO_ERROR; }
}

int32_t api_unsubscribe(uint64_t id) {
    if (!active_thread()) return LS_UNAVAILABLE;
    if (dispatching) return LS_BUSY;
    const auto item = std::find_if(observers.begin(), observers.end(), [=](const Observation& o) { return o.id == id; });
    if (item == observers.end()) return LS_NOT_FOUND;
    observers.erase(item);
    return LS_OK;
}

int32_t api_map_member(const wchar_t* site_file, LSEntry* out) {
    if (!site_file || !*site_file || !out) return LS_INVALID_ARGUMENT;
    if (!installed) return LS_UNAVAILABLE;
    try {
        const auto profile = active_profile();
        if (profile.empty()) return LS_UNAVAILABLE;
        const auto map = fs::path(site_file).lexically_normal();
        for (const auto& member : Registry(profile).members()) {
            if (!same_path(member.map, map)) continue;
            LSEntry row{};
            row.kind = LS_SLOT;
            row.available = 1;
            copy(row.group, member.group);
            copy(row.member, member.id);
            copy(row.name, member.map.stem().u8string());
            *out = row;
            return LS_OK;
        }
        return LS_NOT_FOUND;
    } catch (...) { return LS_IO_ERROR; }
}

namespace new_save = gui::new_save;
const DTNewSaveRuntime* settings_panel;

struct RunDraft {
    fs::path profile, map;
    GroupChoice choice;
};

GroupChoice group_choices(const fs::path& profile) {
    GroupChoice choice;
    for (const auto& [id, run] : Registry(profile).read())
        if (!run.archived) choice.groups.emplace_back(id, run.name);
    std::sort(choice.groups.begin(), choice.groups.end(), [](const auto& a, const auto& b) {
        return std::tie(a.second, a.first) < std::tie(b.second, b.first);
    });
    for (size_t first = 0; first < choice.groups.size();) {
        size_t end = first + 1;
        while (end < choice.groups.size() && choice.groups[end].second == choice.groups[first].second) ++end;
        if (end - first > 1)
            for (size_t i = first; i < end; ++i)
                choice.groups[i].second += " (" + choice.groups[i].first.substr(0, 8) + ")";
        first = end;
    }
    return choice;
}

bool draw_group_choice(GroupChoice& choice, const DTNewSaveWidgets& ui) {
    if (!choice.groups.empty()) {
        std::vector<const char*> labels{"Choose an existing group"};
        for (const auto& item : choice.groups) labels.push_back(item.second.c_str());
        if (ui.choice("Existing group", labels.data(), labels.size(), &choice.selected))
            choice.creating = false;
    }
    const auto result = ui.name_dialog("Create New Group", "Name the new Group", "Group name", "Create",
                                       choice.name_draft.data(), choice.name_draft.size());
    if (result == DT_NEW_SAVE_NAME_CONFIRMED && valid_group_name(choice.name_draft.data())) {
        choice.name = choice.name_draft;
        choice.selected = 0;
        choice.creating = true;
    }
    if (choice.creating) {
        const auto label = "New group " + std::string(choice.name.data());
        ui.text(label.c_str());
        if (ui.action_button("Keep this save separate", 1)) choice.creating = false;
    }
    return result != DT_NEW_SAVE_NAME_IDLE;
}

void* begin_run_choice(const wchar_t* site_file) {
    if (!site_file || !*site_file) return nullptr;
    auto profile = active_profile();
    const auto map = fs::path(site_file).lexically_normal();
    if (profile.empty() || !map.is_absolute() || _wcsicmp(map.extension().c_str(), L".toml") != 0) return nullptr;
    auto choice = group_choices(profile);
    return new RunDraft{std::move(profile), map, std::move(choice)};
}

int32_t api_new_save_linked() {
    const auto* draft = settings_panel && settings_panel->size >= sizeof(DTNewSaveRuntime) &&
                         settings_panel->settings_draft
        ? static_cast<const RunDraft*>(settings_panel->settings_draft(section_id)) : nullptr;
    return draft && draft->choice.valid();
}

const LSApi api{LS_API_VERSION, sizeof(LSApi), api_context, api_entry, api_launch, api_rename,
                api_archive, api_subscribe, api_unsubscribe, api_map_member, api_new_save_linked};

const DTNewSaveProvider run_provider{
    DT_NEW_SAVE_V1, sizeof(DTNewSaveProvider), section_id, "Linked Saves",
    +[](const wchar_t* map) -> void* {
        try { return begin_run_choice(map); }
        catch (const std::exception& error) { log(error.what()); return nullptr; }
    },
    +[](void* value, const DTNewSaveWidgets* widgets) -> int32_t {
        auto& choice = static_cast<RunDraft*>(value)->choice;
        if (widgets->size < sizeof(DTNewSaveWidgets) || !widgets->name_dialog || !widgets->action_button) {
            widgets->text("Update Dirt Town Shared GUI to add this save to a group.");
            return 1;
        }
        try {
            draw_group_choice(choice, *widgets);
            return choice.empty() || choice.valid();
        } catch (const std::exception& error) { log(error.what()); return 0; }
    },
    +[](void* value) { delete static_cast<RunDraft*>(value); }, nullptr, nullptr
};

void apply_run_choice(Session& current, const RunDraft& draft) {
    if (draft.choice.empty()) return;
    if (!same_path(current.profile, draft.profile) || !same_path(current.map, draft.map) || !draft.choice.valid())
        throw std::runtime_error("The approved group selection no longer matches this site.");
    Registry registry(current.profile);
    const auto enrolled = draft.choice.add(registry, current.map);
    auto runs = registry.read();
    current.context = make_context(current.profile, runs.at(enrolled.run),
                                   {enrolled.run, enrolled.member, {}});
    current.context.launch_kind = draft.choice.creating ? LS_NEW_RUN : LS_FIRST_VISIT;
    if (same_path(current.profile, browser.profile)) {
        browser.runs = std::move(runs);
        include_enrolled_maps(browser);
    }

}

void fail(const char* reason) {
    log(reason);
    notice = reason;
    if (session && session->context.state != LS_FAILED) {
        session->context.state = LS_FAILED;
        if constexpr(sm::linking) emit(LS_LAUNCH_FAILED, session->context);
    }
}

fs::path native_save(uintptr_t board_address, size_t map_row, size_t save_row) {
    NativeList sites{}, saves{};
    if (!board::read(board_address, &sites, sizeof sites) || !sites.first || map_row >= sites.count ||
        !board::read(sites.first + map_row * site_stride + save_list_offset, &saves, sizeof saves) ||
        !saves.first || save_row >= saves.count) return {};
    auto path = native_path(saves.first + save_row * save_stride);
    if (path.empty()) return {};
    if (_wcsicmp(path.extension().c_str(), L".save") != 0) path += L".save";
    const auto folder = Registry(browser.profile).saves();
    if (!path.is_absolute() && (!path.has_parent_path() || path.parent_path() == L"saves"))
        path = folder / path.filename();
    return same_path(path.parent_path(), folder) ? path : fs::path{};
}

bool issue(Command& out, uintptr_t address, Request& request) {
    for (size_t row = 0; row < browser.maps.size(); ++row) {
        if (!same_path(browser.maps[row], request.map)) continue;
        size_t save = 0;
        if (request.selection.kind == LS_RESUME) {
            while (save < 65536) {
                const auto path = native_save(address, row, save);
                if (path.empty()) return false;
                if (same_path(path, request.checkpoint)) break;
                ++save;
            }
            if (save == 65536) return false;
        }
        out.flags = 0;
        out.site = row;
        out.save = save;
        out.detail = out.text_size = 0;
        out.text[0] = '\0';
        out.action = request.selection.kind == LS_RESUME ? 4 : 1;
        return true;
    }
    return false;
}

void queue_from_picker(const Member& member, uint32_t kind, const Id& run = {}, const Id& checkpoint = {}) {
    LSLaunch input{};
    input.kind = kind;
    copy(input.group, member.group);
    copy(input.member, member.id);
    copy(input.run, run);
    copy(input.checkpoint, checkpoint);
    uint64_t id;
    if (api_launch(&input, &id) == LS_OK) picker = false;
    else notice = "The selected Linked Saves slot could not be opened.";
}

void draw_picker(const fs::path& map, const Member* configured, gui::PaperTypography typography) {
    const float scale = gui::paper_scale(typography);
    const gui::PaperDialog dialog("##linked_saves_host", "##linked_saves_picker", "Linked saves", 440.f * scale,
                                  typography);
    if (!dialog) return;
    static bool archived=false,naming=false;
    static std::array<char, LS_NAME_CAPACITY> rename{};
    if (dialog.close_requested() || (!naming && ImGui::IsKeyPressed(ImGuiKey_Escape, false))) {
        naming=false;
        dialog.close();
        picker = false;
        return;
    }
    ImGui::TextUnformatted(map.stem().u8string().c_str());
    naming=false;
    if(gui::paper_button(archived?"Active runs":"Archived runs")) archived=!archived;
    if (!archived && configured && gui::paper_button("New run")) queue_from_picker(*configured, LS_NEW_RUN);
    ImGui::TextWrapped("Older checkpoints restore this site's terrain. Shared career records keep their latest state.");
    const gui::PaperCard card("##linked_run_list", {0, 260.f * scale});
    if (!card) return;
    std::vector<const Run*> runs;
    for (const auto& [id, run] : browser.runs)
        if (run.archived==archived) runs.push_back(&run);
    std::sort(runs.begin(), runs.end(), [](const Run* a, const Run* b) { return a->number > b->number; });
    for (const auto* run : runs) {
        for (const auto& [member_id, slot] : run->slots) {
            if (slot.map.empty() ? !configured || member_id != configured->id || run->group != configured->group
                                 : !same_path(slot.map, map) || slot.checkpoints.empty()) continue;
            const Member member{run->group, member_id, map};
            ImGui::PushID(run->id.c_str());
            ImGui::PushID(member_id.c_str());
            ImGui::TextUnformatted(run->name.c_str());
            if (!slot.map.empty()) ImGui::TextUnformatted(slot.checkpoints.back().file.c_str());
            const auto state = slot_status(browser, *run, slot);
            if(archived) {
                if(gui::paper_button("Restore run")) {
                    Id target=run->id;
                    ImGui::PopID(); ImGui::PopID();
                    if(api_archive(target.c_str(),0)!=LS_OK) notice="Cannot restore this run.";
                    return;
                }
            } else if (state == LS_UNVISITED || state == LS_INTERRUPTED) {
                if (gui::paper_button(state == LS_UNVISITED ? "Start here" : "Retry"))
                    queue_from_picker(member, LS_FIRST_VISIT, run->id);
            } else if (state == LS_HAS_CHECKPOINT) {
                if (gui::paper_button("Continue")) queue_from_picker(member, LS_RESUME, run->id);
                if (ImGui::TreeNode("Checkpoints")) {
                    for (auto cp = slot.checkpoints.rbegin(); cp != slot.checkpoints.rend(); ++cp) {
                        if (!present(browser, *run, slot, *cp)) continue;
                        ImGui::PushID(cp->id.c_str());
                        if (gui::paper_button(cp->file.c_str())) queue_from_picker(member, LS_RESUME, run->id, cp->id);
                        ImGui::PopID();
                    }
                    ImGui::TreePop();
                }
            } else ImGui::TextUnformatted("Checkpoint missing");
            if(!archived&&ImGui::TreeNode("Manage run")) {
                const auto choice=gui::paper_name_dialog("Rename run","Rename linked run","Run name","Rename",
                                                        rename.data(),rename.size());
                naming|=choice==gui::NameDialogResult::open;
                ImGui::TextWrapped("Archiving hides every site in this run. Restore it from Archived runs.");
                const bool hide=gui::paper_button("Archive run");
                ImGui::TreePop();
                if(hide||choice==gui::NameDialogResult::confirmed) {
                    Id target=run->id;
                    ImGui::PopID(); ImGui::PopID();
                    const auto result=hide?api_archive(target.c_str(),1):api_rename(target.c_str(),rename.data());
                    if(result!=LS_OK) notice="Could not update this run.";
                    return;
                }
            }
            ImGui::PopID();
            ImGui::PopID();
            if (!picker) break;
        }
        if (!picker) break;
    }
    if (!picker) dialog.close();
}

// Delay module enumeration until the loader has finished attaching DLLs.
// A second writer for the same save records is unsupported in this build.
void check_conflicts() {
    static bool checked=false;
    if(checked) return;
    const auto modules=CreateToolhelp32Snapshot(TH32CS_SNAPMODULE,GetCurrentProcessId());
    if(modules==INVALID_HANDLE_VALUE) {
        installed=panel::installed=false;
        log("Cannot check installed save providers. Restart before loading a site.");
        return;
    }
    struct Release {HANDLE h; ~Release(){CloseHandle(h);}} release{modules};
    MODULEENTRY32W module{};module.dwSize=sizeof module;
    if(!Module32FirstW(modules,&module)) {
        installed=panel::installed=false;
        log("Cannot enumerate save providers. Restart before loading a site.");
        return;
    }
    checked=true;
    do {
        auto self=GetProcAddress(module.hModule,"LSGetApi");
        if(self==reinterpret_cast<FARPROC>(&LSGetApi)) continue;
        const auto exported=[&](const char* symbol){return GetProcAddress(module.hModule,symbol)!=nullptr;};
        // Identify a port by the provider exported by that same DLL, even if
        // the loader renamed it. A legacy mission writer still conflicts.
        auto get=reinterpret_cast<SMGetProviderFn>(GetProcAddress(module.hModule,"SMGetProvider"));
        const SMProvider* provider=get?get(&sm::api):nullptr;
        const bool missions=exported("DMGetMissionApi");
        const bool mission_provider=provider&&provider->size>=sizeof(SMProvider)&&provider->module_id&&
            !strcmp(provider->module_id,"dynamic_missions")&&provider->data_version==2&&
            provider->scope_mask==((1u<<SM_CHECKPOINT)|(1u<<SM_PLAYTHROUGH))&&provider->effect&&
            provider->validate&&provider->restore&&provider->collect&&provider->migrate&&provider->observe;
        const bool land=exported("LO_GetApi");
        const bool land_provider=provider&&provider->size>=sizeof(SMProviderWithSite)&&provider->module_id&&
            !strcmp(provider->module_id,"land_ownership")&&provider->data_version==2&&
            provider->scope_mask==((1u<<SM_CHECKPOINT)|(1u<<SM_PLAYTHROUGH)|(1u<<SM_PROFILE))&&
            provider->effect&&provider->validate&&provider->restore&&provider->collect&&
            provider->migrate&&provider->observe;
        const bool vehicles=exported("PVGetOwnershipApi");
        const bool fleet_provider=provider&&provider->size>=sizeof(SMProvider)&&provider->module_id&&
            !strcmp(provider->module_id,"paid_vehicles")&&provider->data_version==2&&
            provider->scope_mask==((1u<<SM_CHECKPOINT)|(1u<<SM_PROFILE)|(1u<<SM_PLAYTHROUGH))&&
            provider->effect&&provider->validate&&
            provider->restore&&provider->collect&&provider->migrate&&provider->observe;
        auto wallet_api=reinterpret_cast<SMGetWalletFn>(GetProcAddress(module.hModule,"SMGetWallet"));
        const auto* wallet=wallet_api?wallet_api(SM_API_VERSION):nullptr;
        const bool cash=exported("CCGetCashApi");
        const bool cash_provider=cash&&wallet&&wallet->size>=sizeof(SMWallet)&&wallet->open&&
            wallet->flush&&wallet->snapshot&&provider&&provider->size>=sizeof(SMProvider)&&
            provider->module_id&&!strcmp(provider->module_id,"cash_control")&&provider->data_version==2&&
            provider->scope_mask==(sm::linking?15u:11u)&&provider->validate&&provider->restore&&provider->collect&&
            provider->migrate&&provider->observe;
        if(self||exported("DTGetNewSaveRuntime")||exported("SMGetApi")||
            ((cash||wallet_api)&&!cash_provider)||(vehicles&&!fleet_provider)||(land&&!land_provider)||
            (missions&&!mission_provider)||(get&&sm::register_provider(provider)!=SM_OK)) {
            installed=false;
            panel::installed=false;
            const char* problem=land&&!land_provider
                ?"Save Manager disabled. Update Land Ownership to 0.1.41 or later and restart."
                :"Save Manager disabled. Check installed save providers and restart.";
            log(problem);
            if(loader->Toast) loader->Toast(problem);
            return;
        }
        if(cash_provider) sm::wallet=wallet;
    } while(Module32NextW(modules,&module));
}

Command* linked_menu(Command* out, Command* result, uintptr_t address) {
    if (accepted) {
        auto expired = std::exchange(accepted, {});
        LSContext context{};
        context.request_id = expired->id;
        context.launch_kind = expired->selection.kind;
        copy(context.group, expired->selection.group);
        copy(context.run, expired->selection.run);
        copy(context.member, expired->selection.member);
        emit(LS_LAUNCH_CANCELED, context);
    }
    if (queued && (!out->action || out->action == 1)) {
        auto request = std::exchange(queued, {});
        Request verified{};
        if (same_path(request->profile, browser.profile) && resolve(request->selection, verified) == LS_OK &&
            issue(*out, address, verified)) {
            verified.id = request->id;
            accepted = std::move(verified);
            return result;
        }
        out->action = 0;
        LSContext failed{};
        failed.state = LS_FAILED;
        failed.request_id = request->id;
        failed.launch_kind = request->selection.kind;
        copy(failed.group, request->selection.group);
        copy(failed.run, request->selection.run);
        copy(failed.member, request->selection.member);
        emit(LS_LAUNCH_FAILED, failed);
        notice = "The requested site or checkpoint is no longer in the Site Register.";
    }
    if (out->action) { picker = false; return result; }
    int selected = -1;
    board::read(address + selected_offset, &selected, sizeof selected);
    const auto map = selected >= 0 && static_cast<size_t>(selected) < browser.maps.size()
        ? browser.maps[selected] : fs::path{};
    const auto* member = map_member(browser, map);
    const bool has_linked_saves = !map.empty() &&
        (member || std::any_of(browser.members.begin(), browser.members.end(), [&](const Member& entry) {
            return same_path(entry.map, map);
        }));
    const auto captured = gui::capture(*loader);
    const gui::FrameScope frame(captured);
    if (!frame) return result;
    const auto typography = gui::paper_typography(captured);
    if (has_linked_saves && !picker) {
        const auto& viewport = *ImGui::GetMainViewport();
        const auto scale = gui::paper_scale(typography);
        ImGui::SetNextWindowPos({viewport.WorkPos.x + viewport.WorkSize.x - 170.f * scale,
                                viewport.WorkPos.y + viewport.WorkSize.y - 64.f * scale});
        const gui::PaperWindow button("##linked_saves_button", ImGuiWindowFlags_NoDecoration |
            ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
            ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBackground, typography);
        if (button && gui::paper_button("Linked saves")) picker = true;
    }
    if (has_linked_saves && picker) draw_picker(map, member, typography);
    if (!has_linked_saves) picker = false;
    if (!notice.empty() && loader->Toast) {
        loader->Toast(notice.c_str());
        notice.clear();
    }
    return result;
}

Command* menu(Command* out, uintptr_t renderer, uintptr_t paths, uintptr_t address,
              uintptr_t a, uintptr_t b, uintptr_t c) {
    selected_save={}; // Returning to the register expires a canceled launch.
    if(installed) check_conflicts();
    auto* result = panel::installed ? reinterpret_cast<Command*>(panel::draw_menu(
        reinterpret_cast<panel::Command*>(out),renderer,paths,address,a,b,c)) :
        reinterpret_cast<Menu>(original_menu)(out, renderer, paths, address, a, b, c);
    if (!installed || !result) return result;
    gameplay_thread = GetCurrentThreadId();
    try {
        drain_commits();
        const auto now = GetTickCount64();
        if (now >= refresh_at || out->action == 1 || queued) {
            refresh_at = now + 1000;
            if constexpr(sm::linking) refresh(paths);
            else {
                const auto root=active_profile();
                if(!root.empty()) sm::recover_files(root);
            }
        }
        if(out->action==2||(!sm::linking&&out->action==4)) {
            browser.profile=active_profile();
            const auto file=native_save(address,out->site,out->save);
            if(browser.profile.empty()||file.empty()||!fs::is_regular_file(file)||
               sm::restricted_file(file,browser.profile)) {
                out->action=0;
                if(loader->Toast) loader->Toast(sm::unsupported_save);
            } else {
                NativeList maps{};
                if(board::read(paths,&maps,sizeof maps)&&maps.first&&out->site<maps.count&&
                   maps.count<=(UINTPTR_MAX-maps.first)/board::path_stride) {
                    const board::PathRange range{maps.first,maps.first+maps.count*board::path_stride};
                    selected_save={board::row_path(range,out->site).lexically_normal(),sm::LegacySource::select(file)};
                }
            }
        }
        if constexpr(sm::linking) return linked_menu(out,result,address);
    } catch (const std::exception& error) {
        if(out->action==2||(!sm::linking&&out->action==4)) {
            out->action=0;
            if(loader->Toast) loader->Toast("Could not verify this save. Check the profile and try again.");
        }
        if constexpr(sm::linking) if(out->action == 1 && out->site < browser.maps.size() &&
            map_member(browser, browser.maps[out->site])) out->action = 0;
        queued.reset();
        accepted.reset();
        log(error.what());
    }
    return result;
}

template<bool secondary=false>
int play(uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d, uintptr_t e, uintptr_t f, uintptr_t g,
         uintptr_t h, uintptr_t i, uintptr_t j, uintptr_t k, uintptr_t l, uintptr_t m, uintptr_t n,
         uintptr_t o, uintptr_t p, uintptr_t q) {
    const auto next = reinterpret_cast<Play>(secondary ? original_secondary : original_play);
    if(installed) check_conflicts();
    if (!installed || session) return next(a,b,c,d,e,f,g,h,i,j,k,l,m,n,o,p,q);
    gameplay_thread = GetCurrentThreadId();
    Session current;
    session = &current;
    struct Reset { ~Reset() { session = nullptr; refresh_at = 0; } } reset;
    const auto request = std::exchange(accepted, {});
    auto selection=std::exchange(selected_save,{});
    try {
        current.profile = active_profile();
        sm::require(!current.profile.empty(),"Cannot identify Dirt Town profile");
        sm::start(current.profile);
        sm::recover_files(current.profile);
        current.map = native_path(c);
        if(same_path(selection.map,current.map)) current.source=std::move(selection.source);
        if constexpr(sm::linking) if(request) {
            current.context.state = LS_RESOLVING;
            current.context.request_id = request->id;
            current.context.launch_kind = request->selection.kind;
            copy(current.context.profile, current.profile.filename().u8string());
            copy(current.context.group, request->selection.group);
            copy(current.context.run, request->selection.run);
            copy(current.context.member, request->selection.member);
            copy(current.context.checkpoint, request->selection.checkpoint);
            if (!same_path(current.profile, request->profile) || !same_path(current.map, request->map))
                fail("The native launch did not match the Linked Saves selection.");
        }
    } catch (const std::exception& error) { fail(error.what()); }
    const int result = (!secondary && panel::installed ? &panel::run_site : next)(a,b,c,d,e,f,g,h,i,j,k,l,m,n,o,p,q);
    drain_commits();
    if constexpr(sm::linking) {
        if (current.opened) emit(LS_SITE_CLOSED, current.context);
        else if (current.context.state == LS_RESOLVING) fail("The linked site did not finish opening.");
    }
    sm::close();
    return result;
}

double ready_profile() {
    auto result=reinterpret_cast<double(*)()>(original_credits)();
    if(!installed||!session||!playable(session->site)) return result;
    try {
        auto& ctx=session->context;
        const auto local=role(session->site);
        if(local==SM_GUEST) {
            ctx={}; session->pending_choice.reset();session->pending_member.reset();
        } else {
            sm::require(ctx.state!=LS_FAILED&&ctx.state!=LS_RESOLVING,"Save identity unavailable.");
            if constexpr(sm::linking) if(ctx.state==LS_READY&&sm::live.play.empty()) {
                sm::Store db(session->profile);
                auto prior=db.sql("SELECT id FROM plays WHERE run=? AND member=?",{ctx.run,ctx.member});
                sm::require(prior.size()<=1,"Ambiguous linked playthrough");
                if(!prior.empty()) sm::live.play=prior[0][0];
            }
            if constexpr(sm::linking) if(!sm::live.play.empty()&&ctx.state==LS_UNLINKED) {
                sm::Store db(session->profile);
                auto membership=db.sql("SELECT run,member FROM plays WHERE id=? AND run!=''",{sm::live.play});
                if(!membership.empty()) {
                    const auto runs=Registry(session->profile).read();
                    const auto& row=membership.front();
                    const auto& run=runs.at(row[0]);
                    sm::require(!run.archived&&run.slots.count(row[1]),"Unavailable linked playthrough");
                    ctx=make_context(session->profile,run,{row[0],row[1],sm::live.checkpoint});
                    ctx.launch_kind=LS_RESUME;
                }
            }
        }
        sm::active_site=session->site;
        sm::global.slot=reinterpret_cast<const double*>(session->site+0x114D0);
        sm::resolve(local,ctx.group,ctx.run,ctx.member,&result,session->source);
        if constexpr(sm::linking) if(ctx.state==LS_READY) emit(LS_CONTEXT_READY,ctx);
    } catch(const std::exception& e) {
        if(sm::wallet||sm::global.slot) {
            sm::identity_valid=false; // No valid native balance was installed. Require a fresh load.
            result=0;
        }
        sm::stop(e.what());log(e.what());
        if(loader->Toast) loader->Toast(e.what());
    }
    return result;
}

void load(uintptr_t site, uintptr_t settings, uintptr_t source, uintptr_t progress) {
    if (installed && session) session->site = site;
    if constexpr(sm::linking) if(installed && session) {
        auto& context = session->context;
        try {
            if (context.state == LS_UNLINKED) {
                if (const auto* draft = static_cast<const RunDraft*>(gui::new_save::find_local_launch_draft(section_id)))
                    apply_run_choice(*session, *draft);
            }
            if (context.state == LS_RESOLVING && context.launch_kind != LS_RESUME) {
                Registry registry(session->profile);
                if (context.launch_kind == LS_NEW_RUN) copy(context.run, registry.start(context.group, context.member));
                else registry.begin_visit(context.run, context.member);
                browser.runs = registry.read();
                include_enrolled_maps(browser);
                context.state = LS_READY;

            }
        } catch (const std::exception& error) { fail(error.what()); }
    }
    reinterpret_cast<Load>(original_load)(site, settings, source, progress);
}

size_t record_count(const NativeRange& range) {
    if ((!range.first && range.capacity) || range.count > range.capacity || range.count > sm::native_limit)
        throw std::runtime_error("Invalid native checkpoint strings");
    return range.count;
}

void apply(uintptr_t site, uintptr_t state, uintptr_t overlay, float scale, uintptr_t origin) {
    const auto next = reinterpret_cast<Apply>(original_apply);
    if (!installed || !session || session->site!=site || !playable(site))
        return next(site, state, overlay, scale, origin);
    sm::resumed=true;
    auto& range = *reinterpret_cast<NativeRange*>(state + loaded_offset);
    struct Restore { NativeRange& current; NativeRange previous; ~Restore() { current = previous; } } restore{range, range};
    std::vector<NativeString> rows;
    try {
        const size_t count = record_count(range);
        std::optional<Marker> marker;
        bool found = false, invalid_marker = false;
        const auto* first = reinterpret_cast<const NativeString*>(range.first);
        sm::Decoder decoder;
        std::vector<std::string_view> managed;
        std::vector<std::string_view> mission_rows, fleet_rows, cash_rows, land_rows;
        constexpr std::string_view mission_prefix="dynamic_missions:";
        rows.reserve(count);
        for (size_t idx = 0; idx < count; ++idx) {
            const std::string_view text(first[idx].data, first[idx].size);
            if(text.substr(0,8)=="sm_save:"||text.substr(0,8)=="sm_data:") {
                managed.push_back(text);continue;
            }
            if (sm::land_row(text)) {
                land_rows.push_back(text);
                continue;
            }
            if (sm::cash_row(text)) {
                cash_rows.push_back(text);
                continue;
            }
            if (sm::fleet_row(text)) {
                fleet_rows.push_back(text);
                continue;
            }
            if (text.substr(0,mission_prefix.size())==mission_prefix) {
                mission_rows.push_back(text);
                continue;
            }
            if (text.substr(0, marker_prefix.size()) != marker_prefix) { rows.push_back(first[idx]); continue; }
            auto decoded = Marker::decode(text);
            if (found || !decoded) invalid_marker = true;
            found = true;
            marker = std::move(decoded);
        }
        if (rows.size()!=count) {
            range = {reinterpret_cast<uintptr_t>(rows.data()), rows.size(), rows.size()};
        }
        for(auto row:managed) decoder.take(row);
        sm::live=decoder.finish();
        sm::import_missions(sm::live,mission_rows);
        sm::import_fleet(sm::live,fleet_rows);
        sm::import_land(sm::live,land_rows);
        if(!cash_rows.empty()) {
            sm::require(cash_rows.size()==1&&cash_rows.front().size()<=256&&
                sm::live.records.emplace(std::make_pair("cash_control","account"),
                    sm::Record{"cash_control","account",1,std::string(cash_rows.front())}).second,
                "Conflicting legacy cash settings");
        }
        sm::require(sm::linking||!found,sm::unsupported_save);
        if(marker&&!sm::live.checkpoint.empty()) sm::require(marker->checkpoint==sm::live.checkpoint,"Mismatched checkpoint IDs");
        // Imported configured member IDs can repeat across runs. Resolve the pair
        // only after profile and role resolution, never while loading a guest.
        
        auto& context = session->context;
        if constexpr(sm::linking) if(context.state != LS_FAILED && (found || context.launch_kind == LS_RESUME)) {
            if (!marker || invalid_marker || context.state == LS_READY)
                throw std::runtime_error("Unexpected Linked Saves checkpoint marker");
            if (context.state == LS_RESOLVING && (marker->run != context.run || marker->member != context.member ||
                                                  marker->checkpoint != context.checkpoint))
                throw std::runtime_error("Loaded checkpoint differs from the Linked Saves selection");
            Registry registry(session->profile);
            const auto runs = registry.read();
            const auto run = runs.find(marker->run);
            if (run == runs.end() || run->second.archived || !run->second.slots.count(marker->member))
                throw std::runtime_error("Checkpoint's linked run is unavailable");
            const auto& slot = run->second.slots.at(marker->member);
            if (slot.map.empty()) {
                const auto members = registry.members();
                if (std::none_of(members.begin(), members.end(), [&](const Member& item) {
                    return item.group == run->second.group && item.id == marker->member && same_path(item.map, session->map);
                })) throw std::runtime_error("Checkpoint's linked map is unavailable");
            } else if (!same_path(slot.map, session->map))
                throw std::runtime_error("Checkpoint belongs to a different site.");
            auto ready = make_context(session->profile, run->second, *marker);
            ready.request_id = context.request_id;
            ready.launch_kind = LS_RESUME;
            context = ready;

        }
    } catch (const std::exception& error) { fail(error.what()); }
    next(site, state, overlay, scale, origin);
}

#include "checkpoint_hooks.inl"

void frame(uintptr_t site) {
    if (!installed || !session || session->site != site || !sm::on_thread()) return;
    if(sm::ctx.ready&&role(site)!=sm::ctx.role) {
        sm::identity_valid=false;
        sm::stop("Network role changed. Reopen the site.");
    }
    if(sm::ctx.ready&&!sm::flush_wallet()) {
        if(sm::ctx.ready) sm::stop("Wallet write failed. Check the profile and retry verification.");
        if(loader->Toast) loader->Toast(sm::reason.c_str());
    }
    if constexpr(sm::linking) if(!session->opened && sm::ctx.ready && manageable(site) && session->context.state == LS_READY) {
        session->opened = true;
        emit(LS_SITE_OPENED, session->context);
        log("Linked site opened");
    }
    drain_commits();
}

void draw_pause_choice(gui::PaperTypography type) {
    const gui::PaperDialog dialog("##linked_enroll_host", "##linked_enroll", "Add to Linked Save",
                                  420.f * gui::paper_scale(type), type);
    if (!dialog) return;
    auto& choice = *session->pause_choice;
    static const DTNewSaveWidgets widgets = [] {
        DTNewSaveWidgets result{};
        result.text = +[](const char* text) { ImGui::TextWrapped("%s", text); };
        result.text_field = +[](const char* label, char* text, size_t capacity, uint32_t) -> int32_t {
            return gui::paper_text_field(label, text, capacity);
        };
        result.choice = +[](const char* label, const char* const* rows, size_t count, size_t* selected) -> int32_t {
            return gui::paper_choice_field(label, rows, count, *selected);
        };
        result.action_button = +[](const char* label, int32_t enabled) -> int32_t {
            ImGui::BeginDisabled(!enabled);
            const bool clicked = gui::paper_button(label);
            ImGui::EndDisabled();
            return clicked;
        };
        result.name_dialog = +[](const char* button, const char* title, const char* field, const char* confirm,
                                 char* draft, size_t capacity) -> int32_t {
            return static_cast<int32_t>(gui::paper_name_dialog(button, title, field, confirm, draft, capacity));
        };
        return result;
    }();
    const bool naming = draw_group_choice(choice, widgets);
    ImGui::TextWrapped("Save this site after choosing a group to finish adding this playthrough.");
    gui::paper_rule();
    if (dialog.close_requested() || (!naming && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ||
        gui::paper_button("Cancel")) {
        dialog.close();
        session->pause_choice.reset();
        return;
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(!choice.valid());
    const bool confirm = gui::paper_button("Add on next save", {}, gui::PaperAction::primary);
    ImGui::EndDisabled();
    if (confirm) {
        session->pending_choice = std::exchange(session->pause_choice, std::nullopt);
        dialog.close();
    }
}

#include "information.inl"

int draw_pause(uintptr_t site, unsigned a, uintptr_t b, bool c, unsigned d, unsigned e,
               uintptr_t f, uintptr_t g, uintptr_t h, uintptr_t i, uintptr_t j, bool k,
               uintptr_t l, uintptr_t m, unsigned n, uintptr_t o) {
    const auto next = reinterpret_cast<Pause>(original_pause);
    const auto stock = [&] { return next(site, a,b,c,d,e,f,g,h,i,j,k,l,m,n,o); };
    if (!installed || !session || session->site != site ||
        session->profile.empty() || session->map.empty() || !playable(site)) return stock();
    try {
        if ((sm::linking && session->pause_choice) || session->information) {
            const auto capture = gui::capture(*loader);
            const gui::FrameScope scope(capture);
            if (scope) {
                if(session->information) draw_information(gui::paper_typography(capture));
                else if constexpr(sm::linking) draw_pause_choice(gui::paper_typography(capture));
                return 0;
            }
        }
        const int action = stock();
        if (action != 0) return action;
        const auto capture = gui::capture(*loader);
        const gui::FrameScope scope(capture);
        if (!scope) return action;
        const auto typography = gui::paper_typography(capture);
        const auto& viewport = *ImGui::GetMainViewport();
        ImGui::SetNextWindowPos({viewport.WorkPos.x + viewport.WorkSize.x - 12.f * gui::paper_scale(typography),
                                viewport.WorkPos.y + 12.f * gui::paper_scale(typography)}, ImGuiCond_Always, {1, 0});
        const gui::PaperWindow button("##sm_pause_button", ImGuiWindowFlags_NoDecoration |
            ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoFocusOnAppearing, typography);
        if (button) {
            if constexpr(sm::linking) if(session->pending_choice) {
                ImGui::TextUnformatted("Save this site to finish linking");
                if (!session->pending_member && gui::paper_button("Cancel linking")) session->pending_choice.reset();
            }
            if(gui::paper_button("Save Manager")) {
                session->recovery=!sm::ctx.ready && !sm::reason.empty();
                session->information=true;
            }
        }
        return action;
    } catch (const std::exception& error) {
        log(error.what());
        if (loader->Toast) loader->Toast(error.what());
        session->pause_choice.reset();
        session->information=false;
        return 0;
    }
}

bool initialize(const MLApi& ml) {
    if (!gui::detail::game_is(ml, "8bc760ee0dcf") || !ml.HookCall || !ml.Subscribe) return false;
    constexpr uint8_t profile_signature[]{0x53,0x48,0x83,0xEC,0x30,0x0F,0xB6,0x05};
    constexpr uint8_t balance_store[]{0xC4,0xC1,0x7B,0x11,0x86,0xD0,0x14,0x01,0x00};
    constexpr uint8_t reserve_signature[]{0x41,0x54,0x55,0x57,0x56,0x53,0x48,0x83,0xEC,0x20,0x48,0x89,0xD0,0x48,0x89,0xCE};
    constexpr uint8_t destroy_signature[]{0x48,0x8b,0x01,0x48,0x83,0xc1,0x10,0x48,0x39,0xc8,0x74,0x0c};
    constexpr uint8_t construct_signature[]{0x56,0x53,0x48,0x83,0xEC,0x38,0x48,0x89,0xCE,0x4C,0x89,0xC3};
    if (std::memcmp(ml.game + 0x801790, profile_signature, sizeof profile_signature) ||
        std::memcmp(ml.game + 0x96A4A2, balance_store, sizeof balance_store) ||
        std::memcmp(ml.game + 0x1AA6580, reserve_signature, sizeof reserve_signature) ||
        std::memcmp(ml.game + 0x1CB3910, destroy_signature, sizeof destroy_signature) ||
        std::memcmp(ml.game + 0x1CB3CE0, construct_signature, sizeof construct_signature)) return false;
    player_directory = reinterpret_cast<decltype(player_directory)>(ml.game + 0x801790);
    reserve_strings = reinterpret_cast<decltype(reserve_strings)>(ml.game + 0x1AA6580);
    destroy_string = reinterpret_cast<decltype(destroy_string)>(ml.game + 0x1CB3910);
    construct_string = reinterpret_cast<decltype(construct_string)>(ml.game + 0x1CB3CE0);
    if(!ml.HookCall(mod_id, 0x99206C, 0x969D30, reinterpret_cast<void*>(&play<false>), &original_play) ||
       !ml.HookCall(mod_id, 0x99878A, 0x969D30, reinterpret_cast<void*>(&play<true>), &original_secondary) ||
       !ml.HookCall(mod_id, 0x96A478, 0xB704A0, reinterpret_cast<void*>(&ready_profile), &original_credits)) return false;
    const bool hooks =
           ml.HookCall(mod_id, 0x96A039, 0xFBA340, reinterpret_cast<void*>(&load), &original_load) &&
           ml.HookCall(mod_id, 0xFD1281, 0x10E3150, reinterpret_cast<void*>(&apply), &original_apply) &&
           ml.HookCall(mod_id, 0x10E0365, 0x10DB020, reinterpret_cast<void*>(&collect<0>), &original_collect[0]) &&
           ml.HookCall(mod_id, 0x10E0A73, 0x10DB020, reinterpret_cast<void*>(&collect<1>), &original_collect[1]) &&
           ml.HookCall(mod_id, 0x50F788, 0x8AD9A0, reinterpret_cast<void*>(&write), &original_write) &&
           ml.HookCall(mod_id, 0x93F0A7, 0x12E7070, reinterpret_cast<void*>(&menu), &original_menu) &&
           ml.Subscribe(mod_id, ML_FRAME, reinterpret_cast<void*>(&frame));
    if(!hooks) return false;
    panel::original_menu=original_menu;
    panel::original_run=original_play;
    return gui::new_save::install(ml,mod_id);
}
}

extern "C" __declspec(dllexport) const LSApi* LSGetApi(uint32_t requested) {
    return sm::linking && requested == LS_API_VERSION && installed ? &api : nullptr;
}

extern "C" __declspec(dllexport) void DTRegisterNewSaveSettings(const DTNewSaveRuntime* runtime) {
    if constexpr(sm::linking) if(installed && runtime==&panel::runtime) {
        settings_panel = runtime;
        new_save::register_section(runtime, run_provider, 50);
    }
}

extern "C" __declspec(dllexport) const SMApi* SMGetApi(uint32_t requested) {
    return requested==SM_API_VERSION&&installed?&sm::api:nullptr;
}

extern "C" __declspec(dllexport) const DTNewSaveRuntime* DTGetNewSaveRuntime(uint32_t requested) {
    return requested==DT_NEW_SAVE_RUNTIME_V1&&installed?&panel::runtime:nullptr;
}

BOOL WINAPI DllMain(HINSTANCE, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        loader = MLBind();
        if (loader) {
            installed = initialize(*loader);
            if(installed) DTRegisterNewSaveSettings(&panel::runtime);
            if (loader->Log) loader->Log(mod_id, "Save Manager %s %s", version, installed ? "ready" : "unavailable");
            if (installed && !loader->HookCall(mod_id, 0x12BA003, 0x12B2A30, reinterpret_cast<void*>(&draw_pause),
                                                &original_pause) && loader->Log)
                loader->Log(mod_id, "Save Manager pause controls unavailable");
            if constexpr(sm::linking) if(installed && !linked_saves::editor::initialize(*loader, &active_profile, +[] { refresh_at = 0; }) &&
                loader->Log)
                loader->Log(mod_id, "Linked Saves map editor controls unavailable");
        }
    }
    return TRUE;
}
