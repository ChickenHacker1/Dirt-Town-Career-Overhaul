#include "../mod.cpp"

#include <cassert>
#include <deque>
#include <thread>
#include <fstream>
#include <iostream>

namespace {
std::string player_path;
NativeString player_string{};
bool writer_ok = true;
std::string serialized;
std::vector<uint32_t> events;
Command native_command{};
std::vector<NativeString> loaded_rows;
std::string loaded_marker;
bool load_legacy=false;
RunDraft* approved_choice;
int32_t naming_result = DT_NEW_SAVE_NAME_IDLE;
std::optional<GroupChoice> attach_on_save;
LSContext last_context{};
std::wstring save_name;

void observe_test(uint32_t event, const LSContext* ctx, void*) {
    assert(ctx->state == LS_READY || event == LS_LAUNCH_FAILED || event == LS_LAUNCH_CANCELED);
    events.push_back(event);
}

Command* fake_menu(Command* out, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t) {
    *out = native_command;
    out->text = out->storage;
    return out;
}

std::vector<NativeString> collected_rows;
std::deque<std::string> collected;

void fake_reserve(NativeRange* range, size_t capacity) {
    assert(range->count == range->capacity && capacity > range->count);
    collected_rows.resize(capacity);
    range->first = reinterpret_cast<uintptr_t>(collected_rows.data());
    range->capacity = capacity;
}

void fake_construct(NativeString* row, const char* data, size_t size) {
    assert(row->data == row->storage);
    auto& collected_marker=collected.emplace_back(data,size);
    *row = {collected_marker.data(), size, {}};
}

enum class WriteFault { none, changed, lost, duplicate, truncated, index, substituted };
WriteFault write_fault{};
bool fake_write(const NativeString* path, const char* data, size_t size) {
    if (!writer_ok) return false;
    std::string bytes(data,size);
    if(write_fault!=WriteFault::none) {
        const auto pos=bytes.find("sm_data:");
        assert(pos!=bytes.npos);
        const auto length=static_cast<unsigned char>(bytes[pos-1]);
        if(write_fault==WriteFault::changed) bytes[pos+length-1]^=1;
        if(write_fault==WriteFault::lost) bytes.erase(pos-1,length+1);
        if(write_fault==WriteFault::duplicate) bytes.insert(pos-1,bytes.substr(pos-1,length+1));
        if(write_fault==WriteFault::truncated) bytes.resize(bytes.size()-4);
    }
    std::ofstream out(fs::u8path(std::string(path->data, path->size)), std::ios::binary);
    return static_cast<bool>(out.write(bytes.data(),bytes.size()));
}

void fake_apply(uintptr_t, uintptr_t state, uintptr_t, float, uintptr_t) {
    const auto& range = *reinterpret_cast<NativeRange*>(state + loaded_offset);
    assert(range.count == 1 && range.capacity == 1);
    const auto& row = *reinterpret_cast<const NativeString*>(range.first);
    assert(std::string_view(row.data, row.size) == "stock");
}

void fake_load(uintptr_t site, uintptr_t, uintptr_t, uintptr_t) {
    if (loaded_marker.empty()&&!load_legacy) return;
    alignas(NativeRange) char snapshot[loaded_offset + sizeof(NativeRange)]{};
    loaded_rows = {{"stock", 5, {}}, {loaded_marker.data(), loaded_marker.size(), {}}};
    if(load_legacy) loaded_rows.resize(1);
    const auto start = reinterpret_cast<uintptr_t>(loaded_rows.data());
    auto& range = *reinterpret_cast<NativeRange*>(snapshot + loaded_offset);
    range = {start, loaded_rows.size(), loaded_rows.size()};
    apply(site, reinterpret_cast<uintptr_t>(snapshot), 0, 0.f, 0);
    assert(range.first == start && range.count == loaded_rows.size() && range.capacity == loaded_rows.size());
}

int fake_play(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t,
              uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t) {
    alignas(uintptr_t) char world[read_only_offset + 1]{};
    const auto site = reinterpret_cast<uintptr_t>(world);
    load(site, 0, 0, 0);
    ready_profile();
    assert(sm::ctx.ready);
    frame(site);
    LSContext context{};
    if constexpr(sm::linking) { assert(LSGetApi(1)->context(&context) == LS_OK); }
    else context=session->context;
    assert(context.state == static_cast<uint32_t>(attach_on_save || (!approved_choice && loaded_marker.empty())
        ? LS_UNLINKED : LS_READY));
    session->pending_choice = attach_on_save;
    serialized.clear();
    alignas(NativeRange) char snapshot[collected_offset + sizeof(NativeRange)]{};
    auto& range = *reinterpret_cast<NativeRange*>(snapshot + collected_offset);
    collected_rows = {{"stock", 5, {}}};
    range = {reinterpret_cast<uintptr_t>(collected_rows.data()), 1, 1};
    assert(collect<0>(site, 0, reinterpret_cast<uintptr_t>(snapshot)));
    assert(std::string_view(collected_rows[0].data, collected_rows[0].size) == "stock");
    serialized = "DIGSAVEG";
    for (size_t row=1;row<range.count;++row) {
        const auto& item = collected_rows[row];
        serialized += static_cast<char>(item.size);
        serialized.append(item.data, item.size);
    }
    assert(sm::identify(serialized).play==sm::ctx.playthrough);
    if (!find_marker(serialized)) {
        assert(context.state == LS_UNLINKED && !attach_on_save);
        last_context = context;
        return 0;
    }
    const auto marker = find_marker(serialized);
    assert(marker);
    const auto output = Registry(session->profile).saves() / save_name;
    const auto bytes = output.u8string();
    const NativeString path{bytes.data(), bytes.size(), {}};
    const auto registry = Registry(session->profile);
    const auto count = [&] {
        auto runs=registry.read();
        if(!runs.count(marker->run)||!runs.at(marker->run).slots.count(marker->member)) return size_t(0);
        return runs.at(marker->run).slots.at(marker->member).checkpoints.size();
    };
    const auto before = count();
    writer_ok = false;
    assert(!write(&path, serialized.data(), serialized.size()) && count() == before);
    frame(site);
    if (attach_on_save) assert(session->context.state == LS_UNLINKED);
    writer_ok = true;
    assert(write(&path, serialized.data(), serialized.size()));
    frame(site);
    last_context = session->context;
    assert(last_context.state == LS_READY && last_context.run == marker->run &&
           last_context.checkpoint == marker->checkpoint);
    return 0;
}

void run_native(const fs::path& map) {
    const auto name = map.u8string();
    const NativeString path{name.data(), name.size(), {}};
    panel::Draft draft{};
    if(approved_choice) {
        draft.sections.push_back({&run_provider,approved_choice});
        panel::launching=&draft;
    }
    play(0, 0, reinterpret_cast<uintptr_t>(&path), 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
    panel::launching=nullptr;
}
}

#include "../../cash-control/package/cash_control/cash_control_api.h"
#include "mission_port.inl"

int main(int argc, char** argv) {
    if (argc == 2) {
        // A renamed legacy DLL must still fail the same-module provider check.
        MLApi mock{};
        loader = &mock;
        installed = panel::installed = true;
        assert(LoadLibraryW(fs::absolute(argv[1]).c_str()));
        check_conflicts();
        assert(!installed && !panel::installed);
        std::puts("Legacy Land Ownership writer rejected.");
        return 0;
    }
    if (argc == 6) {
        const auto fleet = !strcmp(argv[3],"-") ? fs::path{} : fs::absolute(argv[3]);
        return mission_port(fs::absolute(argv[1]),fs::absolute(argv[2]),fleet,fs::absolute(argv[4]),fs::absolute(argv[5]));
    }
    if (argc == 5) return mission_port(fs::absolute(argv[1]),fs::absolute(argv[2]),fs::absolute(argv[3]),fs::absolute(argv[4]));
    if (argc == 4) return mission_port(fs::absolute(argv[1]),fs::absolute(argv[2]),fs::absolute(argv[3]));
    if (argc == 3) return mission_port(fs::absolute(argv[1]), fs::absolute(argv[2]));
    const auto root = fs::absolute("build/runtime-fixtures") / fs::u8path(new_id());
    Registry registry(root);
    fs::create_directories(root / "player");
    fs::create_directories(root / "linked-saves");
    fs::create_directories(registry.saves());
    const auto quarry_file = root / L"sites/Quarry/Quarry.toml";
    const auto valley_file = root / L"sites/Valley/Valley.toml";
    for (const auto& map : {quarry_file, valley_file}) {
        fs::create_directories(map.parent_path());
        std::ofstream(map) << "# linked saves runtime test\n";
    }
    player_path = (root / "player").u8string();
    player_string = {player_path.data(), player_path.size(), {}};
    player_directory = []() -> const NativeString* { return &player_string; };
    static MLApi fixture{};
    loader = &fixture;
    installed = true;
    original_menu = reinterpret_cast<void*>(&fake_menu);
    original_play = reinterpret_cast<void*>(&fake_play);
    original_credits = reinterpret_cast<void*>(+[]() {return 0.0;});
    original_load = reinterpret_cast<void*>(&fake_load);
    original_apply = reinterpret_cast<void*>(&fake_apply);
    original_collect[0] = reinterpret_cast<void*>(+[](uintptr_t, uintptr_t, uintptr_t) { return true; });
    original_write = reinterpret_cast<void*>(&fake_write);
    reserve_strings = &fake_reserve;
    construct_string = &fake_construct;
    assert(!LSGetApi(0) && !LSGetApi(2));
    const auto* consumer = LSGetApi(1);


    const auto quarry = quarry_file.wstring();
    const auto valley = valley_file.wstring();
    struct Row { board::PathString path; char other[24]; };
    static_assert(sizeof(Row) == board::path_stride);
    Row paths[]{{{quarry.data(), quarry.size()}, {}}, {{valley.data(), valley.size()}, {}}};
    const auto start = reinterpret_cast<uintptr_t>(paths);
    const NativeList path_range{start, 2};
    const auto native_paths = reinterpret_cast<uintptr_t>(&path_range);
    Command output{};
    menu(&output, 0, native_paths, 0, 0, 0, 0);
    if constexpr(!sm::linking) {
        assert(!consumer);
        DTRegisterNewSaveSettings(&panel::runtime);
        assert(panel::registered.empty()&&!panel::register_section(&run_provider,50));
        panel::register_paths=native_paths;
        panel::begin_draft(0,panel::new_action);
        assert(!panel::draft);
        panel::begin_draft(0,panel::host_new_action);
        assert(panel::draft&&panel::draft->sections.empty());
        panel::resolve_draft(panel::Choice::cancel);
        assert(!panel::draft&&!panel::approved);
        panel::register_paths=0;
        native_command.action=1;
        menu(&output,0,native_paths,0,0,0,0);
        assert(output.action==1);
        run_native(quarry);
        assert(!find_marker(serialized)&&registry.read().empty());
        const auto file=registry.saves()/"old.save";
        const auto path=file.u8string();
        NativeString save{path.data(),path.size(),{}};
        alignas(NativeList) char site[site_stride]{};
        *reinterpret_cast<NativeList*>(site+save_list_offset)={reinterpret_cast<uintptr_t>(&save),1};
        NativeList board{reinterpret_cast<uintptr_t>(site),1};
        const auto marker=Marker{new_id(),new_id(),new_id()}.encode();
        std::string converted_play;
        for(bool blocked : {false,true}) {
            const std::string payload=blocked?marker:"stock";
            std::ofstream(file,std::ios::binary)<<"DIGSAVEG"<<char(payload.size())<<payload;
            for(unsigned action : {2u,4u}) {
                native_command.action=action;
                menu(&output,0,native_paths,reinterpret_cast<uintptr_t>(&board),0,0,0);
                assert(output.action==(blocked?0:action));
                if(!blocked) {
                    load_legacy=true;
                    run_native(quarry);
                    load_legacy=false;
                    const auto play_id=sm::identify(serialized).play;
                    assert(!play_id.empty() && selected_save.source.file.empty());
                    if(converted_play.empty()) converted_play=play_id;
                    else assert(converted_play==play_id);
                } else assert(selected_save.source.file.empty());
            }
        }
        assert(read_marker(file).has_value());
        // Old marker files stay untouched even when selected as a write destination.
        const auto snap=sm::identify(serialized);
        sm::Store db(root);
        bool refused=false;
        try { sm::prepare(db,snap,file,serialized.size()); }
        catch(const std::exception& e) { refused=std::string_view(e.what())==sm::unsupported_save; }
        assert(refused&&read_marker(file)->encode()==marker);
        native_command={};
    } else {
    assert(consumer && consumer->size == sizeof(LSApi));
    uint64_t subscription;
    assert(consumer->subscribe(observe_test, nullptr, &subscription) == LS_OK);

    assert(registry.members().empty());
    native_command.action = 1;
    menu(&output, 0, native_paths, 0, 0, 0, 0);
    run_native(quarry); // Ordinary New never enrolls by itself.
    assert(last_context.state == LS_UNLINKED && registry.read().empty());

    const auto* settings = DTGetNewSaveRuntime(DT_NEW_SAVE_RUNTIME_V1);
    DTRegisterNewSaveSettings(settings);
    panel::register_paths=native_paths;
    assert(!panel::starts_new_save(2)&&!panel::starts_new_save(4));
    panel::begin_draft(0,panel::host_new_action);
    assert(panel::draft&&panel::draft->sections.empty());
    panel::resolve_draft(panel::Choice::cancel);
    assert(!panel::draft&&!panel::approved);
    panel::begin_draft(0,panel::new_action);
    assert(panel::draft&&panel::draft->sections.size()==1);
    panel::resolve_draft(panel::Choice::start);
    assert(panel::approved);
    panel::begin_draft(1,panel::host_new_action);
    assert(!panel::approved&&panel::draft);
    panel::resolve_draft(panel::Choice::cancel);
    panel::register_paths=0;
    approved_choice = static_cast<RunDraft*>(run_provider.begin(quarry.c_str()));
    panel::Draft draw{};
    draw.sections.push_back({&run_provider,approved_choice});
    panel::drawing=&draw;
    assert(approved_choice && approved_choice->choice.groups.empty() && !consumer->new_save_linked());
    DTNewSaveWidgets widgets{};
    widgets.size = sizeof widgets;
    widgets.text = +[](const char*) {};
    widgets.action_button = +[](const char*, int32_t) -> int32_t { return 0; };
    widgets.name_dialog = +[](const char* button, const char* title, const char* field, const char* confirm,
                              char* out, size_t capacity) -> int32_t {
        assert(std::string_view(button) == "Create New Group" && std::string_view(title) == "Name the new Group");
        assert(std::string_view(field) == "Group name" && std::string_view(confirm) == "Create");
        assert(capacity >= sizeof "Mining career");
        strcpy_s(out, capacity, "Mining career");
        return naming_result;
    };
    naming_result = DT_NEW_SAVE_NAME_OPEN;
    assert(run_provider.draw(approved_choice, &widgets) && !consumer->new_save_linked());
    naming_result = DT_NEW_SAVE_NAME_CANCELED;
    assert(run_provider.draw(approved_choice, &widgets) && !consumer->new_save_linked());
    naming_result = DT_NEW_SAVE_NAME_CONFIRMED;
    assert(run_provider.draw(approved_choice, &widgets) && consumer->new_save_linked());
    assert(registry.read().empty()); // Editing the draft has no on-disk effect.
    save_name = L"Quarry.save";
    run_native(quarry);
    panel::drawing=nullptr;
    run_provider.destroy(std::exchange(approved_choice, nullptr));
    const Id group = last_context.group, run = last_context.run, quarry_member = last_context.member;
    const auto quarry_checkpoint = registry.saves() / save_name;
    const auto first = read_marker(quarry_checkpoint);
    assert(first && registry.read().at(run).name == "Mining career");
    const std::vector<uint32_t> expected{LS_CONTEXT_READY, LS_SITE_OPENED, LS_CHECKPOINT_COMMITTED, LS_SITE_CLOSED};
    assert(events == expected);

    // Join a group from the paused playthrough of an unconfigured map.
    auto pending = group_choices(root);
    assert(pending.groups.size() == 1 && pending.groups[0].first == run);
    pending.selected = 1;
    attach_on_save = pending;
    save_name = L"Valley.save";
    run_native(valley);
    attach_on_save.reset();
    assert(run == last_context.run && quarry_member != last_context.member);
    assert(registry.read().at(run).slots.size() == 2);

    // Another save of Quarry may join the same group without changing either checkpoint.
    approved_choice = static_cast<RunDraft*>(run_provider.begin(quarry.c_str()));
    draw.sections[0].state=approved_choice; panel::drawing=&draw;
    assert(approved_choice && approved_choice->choice.groups[0].first == run);
    widgets.choice = +[](const char* label, const char* const* options, size_t count, size_t* selected) -> int32_t {
        assert(std::string_view(label) == "Existing group" && count == 2);
        assert(std::string_view(options[0]) == "Choose an existing group" &&
               std::string_view(options[1]) == "Mining career");
        *selected = 1;
        return 1;
    };
    naming_result = DT_NEW_SAVE_NAME_CANCELED;
    assert(run_provider.draw(approved_choice, &widgets) && consumer->new_save_linked());
    assert(!approved_choice->choice.creating && approved_choice->choice.selected == 1);
    save_name = L"Quarry.2.save";
    run_native(quarry);
    panel::drawing=nullptr;
    run_provider.destroy(std::exchange(approved_choice, nullptr));
    assert(run == last_context.run && quarry_member != last_context.member);
    assert(registry.read().at(run).slots.size() == 3);
    assert(read_marker(quarry_checkpoint)->checkpoint == first->checkpoint);
    assert(registry.members().empty()); // Enrollment never preconfigures a map.

    // Rebuild the register and resume the exact first save of Quarry through the API.
    const auto quarry_path = quarry_checkpoint.u8string();
    const auto other_path = (registry.saves() / L"Quarry.2.save").u8string();
    alignas(NativeString) char saves[save_stride * 2]{};
    *reinterpret_cast<NativeString*>(saves) = {other_path.data(), other_path.size(), {}};
    *reinterpret_cast<NativeString*>(saves + save_stride) = {quarry_path.data(), quarry_path.size(), {}};
    alignas(NativeList) char sites[site_stride * 2]{};
    const auto save_address = reinterpret_cast<uintptr_t>(saves);
    *reinterpret_cast<NativeList*>(sites + save_list_offset) = {save_address, 2};
    const auto site_address = reinterpret_cast<uintptr_t>(sites);
    NativeList native_board{site_address, 2};
    const auto board_address = reinterpret_cast<uintptr_t>(&native_board);
    native_command.action = 0;
    native_command.flags = 1;
    refresh_at = 0;
    browser = {};
    menu(&output, 0, native_paths, board_address, 0, 0, 0);
    LSLaunch resume{};
    resume.kind = LS_RESUME;
    copy(resume.group, group);
    copy(resume.run, run);
    copy(resume.member, quarry_member);
    copy(resume.checkpoint, first->checkpoint);
    uint64_t request;
    assert(consumer->launch(&resume, &request) == LS_OK);
    menu(&output, 0, native_paths, board_address, 0, 0, 0);
    assert(output.action == 4 && output.site == 0 && output.save == 1 && output.flags == 0);
    native_command.action=2;
    native_command.save=1;
    menu(&output,0,native_paths,board_address,0,0,0);
    assert(output.action==0);
    native_command.action=0;
    assert(consumer->launch(&resume,&request)==LS_OK);
    menu(&output,0,native_paths,board_address,0,0,0);
    loaded_marker = first->encode();
    save_name = L"Quarry.save";
    run_native(quarry);
    assert(registry.read().at(run).slots.at(quarry_member).checkpoints.size() == 2);
    assert(consumer->unsubscribe(subscription) == LS_OK);
    const auto renamed=registry.saves()/"Renamed.save";
    fs::rename(quarry_checkpoint,renamed);
    refresh(native_paths);
    Request renamed_request{};
    auto newest=resume;
    copy(newest.checkpoint,last_context.checkpoint);
    assert(resolve(newest,renamed_request)==LS_OK&&renamed_request.checkpoint==renamed);
    assert(consumer->rename_run(run.c_str(),"Fleet One")==LS_OK);
    assert(consumer->archive_run(run.c_str(),1)==LS_OK);
    assert(consumer->archive_run(run.c_str(),0)==LS_OK);
    }
    // Exercise both checkpoint collection hooks and the asynchronous completion handoff.
    original_collect[1]=original_collect[0];
    Session state{};
    state.profile=root; state.map=quarry_file;
    session=&state;
    alignas(uintptr_t) unsigned char site_bytes[read_only_offset+8]{};
    state.site=reinterpret_cast<uintptr_t>(site_bytes);
    sm::start(root);
    site_bytes[online_offset]=site_bytes[0x15B39]=1;
    ready_profile();
    assert(sm::ctx.ready&&sm::ctx.role==SM_HOST);
    alignas(NativeRange) char snapshot[collected_offset+sizeof(NativeRange)]{};
    auto& range=*reinterpret_cast<NativeRange*>(snapshot+collected_offset);
    assert(collect<1>(state.site,0,reinterpret_cast<uintptr_t>(snapshot)));
    assert(range.count==1);
    auto& record=*reinterpret_cast<NativeString*>(range.first);
    std::string packet="DIGSAVEG";
    packet+=static_cast<char>(record.size);packet.append(record.data,record.size);
    const auto path_bytes=(registry.saves()/"host.save").u8string();
    NativeString test_path{path_bytes.data(),path_bytes.size(),{}};
    std::thread worker([&] {assert(write(&test_path,packet.data(),packet.size()));});
    worker.join();
    assert(!sm::ctx.checkpoint[0]);
    frame(state.site);
    assert(sm::identify(packet).checkpoint==sm::ctx.checkpoint);
    sm::close();sm::start(root);
    state.context={};
    loaded_marker.assign(record.data,record.size);
    fake_load(state.site,0,0,0);
    ready_profile();
    assert(sm::ctx.ready&&sm::identify(packet).play==sm::ctx.playthrough);
    sm::close();sm::start(root/"peer");
    site_bytes[0x15B39]=0;
    fake_load(state.site,0,0,0);
    ready_profile();
    assert(sm::ctx.ready&&sm::ctx.role==SM_GUEST&&!*sm::ctx.playthrough);
    range={};
    assert(collect<0>(state.site,0,reinterpret_cast<uintptr_t>(snapshot))&&range.count==0);
    sm::close();session=nullptr;
    std::cout<<"Launch guards, asynchronous save, host reload and guest isolation passed.\n";
    if constexpr(sm::linking) std::cout << "Linked Saves player enrollment, late adoption, same-map isolation, and native resume passed.\n";
}
