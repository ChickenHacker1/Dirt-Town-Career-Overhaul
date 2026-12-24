// Separate process. Run the real mission DLL against this manager's native
// adapters, a mapped (never executed) game image and an isolated profile.
#include "../../dynamic-missions/package/dynamic_missions/dynamic_missions_api.h"

#include "../../land-ownership/package/land_ownership/land_ownership_api.h"

void port_log(const char*, const char*, ...) {}

int mission_port(const fs::path& game, const fs::path& dll, const fs::path& vehicles = {}, const fs::path& cash = {}, const fs::path& land = {}) {
    auto file = CreateFileW(game.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    assert(file != INVALID_HANDLE_VALUE);
    auto mapping = CreateFileMappingW(file, nullptr, PAGE_READONLY | SEC_IMAGE_NO_EXECUTE, 0, 0, nullptr);
    assert(mapping);
    MLApi ml{};
    ml.game = static_cast<uint8_t*>(MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0));
    assert(ml.game);
    ml.game_id = "8bc760ee0dcf";
    ml.version = ML_API_VERSION;
    ml.engine = 1;
    ml.Log = port_log;
    static bool backup_warning=false;
    static std::string capacity_warning;
    ml.Toast=[](const char* text) {
        if(std::string_view(text).find("rotating backup")!=std::string_view::npos) backup_warning=true;
        if(std::string_view(text).find("Checkpoint too large")!=std::string_view::npos) capacity_warning=text;
    };
    static void (*land_tick)(uintptr_t);
    static void (*on_load)(uintptr_t), (*on_tick)(uintptr_t);
    static void (*pay)(uintptr_t, size_t);
    static int payments;
    static bool ambiguous;
    static void (*mission_frame)(uintptr_t);
    ml.Subscribe = [](const char* name, int event, void* callback) {
        if (!strcmp(name,"dynamic_missions")) mission_frame=reinterpret_cast<void(*)(uintptr_t)>(callback);
        return int(event == ML_FRAME);
    };
    ml.loader_version="4.1.3";
    ml.Setting=[](const char*,const char*,char*,int) {return 0;};
    ml.ImGui=[](MLImGui*) {return 1;}; // No GUI in this test. Avoid the retail context fallback.
    ml.MachineName=[](uintptr_t machine,char* out,int size) {
        return int(machine==42 && strcpy_s(out,size,"dm_10")==0);
    };
    static bool (*profile_write)(const NativeString*,const char*,size_t);
    static size_t (*profile_bytes)(const void*,size_t,size_t,void*);
    static std::string profile_data;
    static bool refuse_profile;
    ml.HookCall = [](const char* module, uint32_t call, uint32_t, void* fn, void** original) {
        assert(call != 0xFD1281 && call != 0x10E0365 && call != 0x10E0A73);
        if (!strcmp(module,"land_ownership")) {
            assert(call!=0x99206C && call!=0x96A4AB && call!=0xB6EA59);
            if (call==0x11B0B16) land_tick=reinterpret_cast<void(*)(uintptr_t)>(fn);
            *original = reinterpret_cast<void*>(+[](uintptr_t) {});
            return 1;
        }
        if (call == 0xFCF1CD) on_load = reinterpret_cast<void(*)(uintptr_t)>(fn);
        if (call == 0x11B0B16) on_tick = reinterpret_cast<void(*)(uintptr_t)>(fn);
        *original = reinterpret_cast<void*>(+[](uintptr_t) {});
        if (!strcmp(module,"cash_control")) {
            assert(call!=0x99206C && call!=0x99878A && call!=0x96A039 && call!=0x96A478);
            if (call==0xB6EA59) {
                profile_write=reinterpret_cast<decltype(profile_write)>(fn);
                *original=reinterpret_cast<void*>(+[](const NativeString*,const char* data,size_t size) {
                    return !refuse_profile && profile_bytes(data,1,size,nullptr)==size;
                });
            }
            if (call==0x8AD9F5) {
                profile_bytes=reinterpret_cast<decltype(profile_bytes)>(fn);
                *original=reinterpret_cast<void*>(+[](const void* data,size_t element,size_t count,void*) {
                    profile_data.assign(static_cast<const char*>(data),element*count);
                    return count;
                });
            }
        }
        if (call == 0xE9A6E6) {
            pay = reinterpret_cast<void(*)(uintptr_t,size_t)>(fn);
            *original = reinterpret_cast<void*>(+[](uintptr_t world, size_t) {
                ++payments;
                if (!ambiguous) *reinterpret_cast<double*>(world+0x114D0) += 25.50;
            });
        }
        return 1;
    };
    auto fixture = LoadLibraryW(fs::absolute("build/port/version.dll").c_str());
    assert(fixture);
    auto bind = reinterpret_cast<void(*)(const MLApi*)>(GetProcAddress(fixture, "DTBindFixtureApi"));
    assert(bind);
    bind(&ml);
    const auto root = fs::absolute("build/port") / new_id();
    assert(SetEnvironmentVariableW(L"APPDATA", root.c_str()));
    HMODULE paid = nullptr;
    using WorldFn=int(*)(uintptr_t,int);
    WorldFn world_action = nullptr;
    if (!vehicles.empty()) {
        paid=LoadLibraryW(vehicles.c_str());
        assert(paid);
        world_action=reinterpret_cast<WorldFn>(GetProcAddress(paid,"World"));
        if(world_action) reinterpret_cast<void(*)(const MLApi*)>(GetProcAddress(paid,"BindWorld"))(&ml);
    }
    auto money = cash.empty() ? nullptr : LoadLibraryW(cash.c_str());
    assert(cash.empty() || (money && profile_write && profile_bytes));
    auto missions = LoadLibraryW(dll.c_str());
    assert(missions && on_load && on_tick);
    auto get = reinterpret_cast<DMGetMissionApiFn>(GetProcAddress(missions,"DMGetMissionApi"));
    assert(get);
    auto jobs = get(DM_MISSION_API_V2);
    assert(jobs);
    auto parcels = land.empty() ? nullptr : LoadLibraryW(land.c_str());
    assert(land.empty() || (parcels && land_tick));
    loader = &ml;
    installed = panel::installed = true;
    gameplay_thread = GetCurrentThreadId();
    check_conflicts();
    assert(installed && sm::providers.count("dynamic_missions"));
    assert(!parcels || sm::providers.count("land_ownership"));
    panel::discover_sections();
    if constexpr(!sm::linking) {
        for(const auto& entry:panel::registered) assert(strcmp(entry.provider->module_id,"linked_saves"));
    }
    const DTNewSaveProvider* fleet_options = nullptr;
    for (const auto& entry : panel::registered)
        if (!strcmp(entry.provider->module_id,"paid_vehicles")) fleet_options=entry.provider;
    const DTNewSaveProvider* cash_options = nullptr;
    for (const auto& entry : panel::registered)
        if (!strcmp(entry.provider->module_id,"cash_control")) cash_options=entry.provider;
    if (money) assert(sm::wallet && sm::providers.count("cash_control") && cash_options);
    const DTNewSaveProvider* options = nullptr;
    for (const auto& entry : panel::registered)
        if (!strcmp(entry.provider->module_id,"dynamic_missions")) options = entry.provider;
    assert(options);
    if (paid) {
        assert(sm::providers.count("paid_vehicles") && mission_frame);
        assert(std::any_of(panel::registered.begin(),panel::registered.end(),[](const auto& entry){
            return !strcmp(entry.provider->module_id,"paid_vehicles");
        }));
    }

    static size_t expected_stock;
    original_apply = reinterpret_cast<void*>(+[](uintptr_t, uintptr_t state, uintptr_t, float, uintptr_t) {
        const auto& range = *reinterpret_cast<NativeRange*>(state + loaded_offset);
        assert(range.count == expected_stock && range.capacity == range.count);
        const auto* first = reinterpret_cast<const NativeString*>(range.first);
        for (size_t i = 0; i < range.count; ++i)
            assert(std::string_view(first[i].data, first[i].size) == "stock");
    });
    static double native_credits;
    if (money) native_credits=500;
    original_credits = reinterpret_cast<void*>(+[] { return native_credits; });
    original_collect[0] = original_collect[1] = reinterpret_cast<void*>(+[](uintptr_t,uintptr_t,uintptr_t){return true;});
    original_write = reinterpret_cast<void*>(&fake_write);
    reserve_strings = fake_reserve;
    construct_string = fake_construct;
    Session current{};
    session = &current;
    current.profile = root / "Dirt Town" / "fixture";
    current.map = current.profile / "sites/Quarry/Quarry.toml";
    fs::create_directories(current.map.parent_path());
    fs::create_directories(current.profile / "player");
    fs::create_directories(current.profile / "saves");
    std::ofstream(current.map) << "# test\n";
    const auto name = current.map.u8string();
    alignas(16) uint8_t world[0x18000]{}, mission[0xD0]{};
    const auto site = current.site = reinterpret_cast<uintptr_t>(world);
    *reinterpret_cast<NativeString*>(world+0x5D20) = {name.data(),name.size(),{}};
    *reinterpret_cast<int*>(mission+0xC8) = 10;
    alignas(16) uint8_t task[0x1E0]{};
    *reinterpret_cast<float*>(task+0x1D4) = 25.50f;
    *reinterpret_cast<NativeRange*>(world+0x5F38) = {reinterpret_cast<uintptr_t>(task),1,1};
    *reinterpret_cast<NativeRange*>(world+0x5F78) = {reinterpret_cast<uintptr_t>(mission),1,1};
    auto source_path=current.profile/"saves"/"original.save";
    std::string terrain="terrain A";
    const auto open = [&](const std::vector<std::string>& data, bool vanilla = false, bool add_stock = true, bool new_fleet = false, const char* starting = nullptr) {
        current.context = {};
        current.source={};
        sm::start(current.profile);
        if (!data.empty()) {
            alignas(16) char state[loaded_offset+sizeof(NativeRange)]{};
            expected_stock = std::count(data.begin(), data.end(), "stock");
            loaded_rows.clear();
            if (!expected_stock && add_stock) {
                loaded_rows.push_back({"stock",5,{}});
                ++expected_stock;
            }
            for (auto& row : data) loaded_rows.push_back({row.data(),row.size(),{}});
            if(std::none_of(data.begin(),data.end(),[](const auto& r){return r.compare(0,8,"sm_save:")==0;})) {
                std::ofstream source(source_path,std::ios::binary);
                source<<"DIGSAVEG"<<terrain;
                for(const auto& row:loaded_rows) source<<char(row.size)<<std::string_view(row.data,row.size);
                source.close();
                assert(source);
                current.source=sm::LegacySource::select(source_path);
            }
            auto& range = *reinterpret_cast<NativeRange*>(state+loaded_offset);
            range = {reinterpret_cast<uintptr_t>(loaded_rows.data()),loaded_rows.size(),loaded_rows.size()};
            apply(site,reinterpret_cast<uintptr_t>(state),0,0,0);
            assert(range.count == loaded_rows.size());
        }
        panel::Draft draft{};
        if (vanilla) {
            auto* choice = options->begin(current.map.c_str());
            DTNewSaveWidgets ui{};
            ui.size = sizeof ui;
            ui.checkbox = [](const char*,int32_t* value) -> int32_t { assert(*value); *value = 0; return 1; };
            assert(choice && options->draw(choice,&ui));
            draft.sections.push_back({options,choice});
            panel::launching = &draft;
        }
        if (new_fleet) {
            assert(fleet_options && !vanilla);
            auto* choice=fleet_options->begin(current.map.c_str());
            DTNewSaveWidgets ui{};
            ui.size=sizeof ui;
            ui.text=[](const char* text){assert(text && *text);};
            ui.checkbox=[](const char* label,int32_t* value)->int32_t {
                if (!strcmp(label,"Isolate this save's fleet")) *value=1;
                return 1;
            };
            ui.text_field=[](const char* label,char* value,size_t size,uint32_t)->int32_t {
                if (!strcmp(label,"Resale percentage")) strcpy_s(value,size,"33");
                return 1;
            };
            assert(choice && fleet_options->draw(choice,&ui));
            draft.sections.push_back({fleet_options,choice});
            panel::launching=&draft;
        }
        if (starting) {
            static const char* amount;
            amount=starting;
            auto* choice=cash_options->begin(current.map.c_str());
            DTNewSaveWidgets ui{};
            ui.size=sizeof ui;
            ui.text=[](const char*){};
            ui.checkbox=[](const char* label,int32_t* value)->int32_t {
                assert(!strcmp(label,"Isolate this save's cash account"));
                *value=!!*amount;
                return 1;
            };
            ui.text_field=[](const char*,char* value,size_t size,uint32_t)->int32_t {
                if(*amount) strcpy_s(value,size,amount);
                return 1;
            };
            assert(choice && cash_options->draw(choice,&ui));
            draft.sections.push_back({cash_options,choice});
            panel::launching=&draft;
        }
        on_load(site);
        assert(jobs->decide_offer(site,10,DM_OFFER_ACCEPTED)==DM_RESULT_UNAVAILABLE);
        const auto loaded=ready_profile();
        *reinterpret_cast<double*>(site+0x114D0)=loaded;
        panel::launching=nullptr;
        for (auto& section:draft.sections) section.provider->destroy(section.state);
        if (!sm::ctx.ready) return;
        if (land_tick) land_tick(site);
        if (world_action) assert(world_action(site,0));
        if (sm::ctx.role != SM_SOLO) {
            assert(jobs->decide_offer(site,10,DM_OFFER_ACCEPTED)==DM_RESULT_UNAVAILABLE);
            return;
        }
        for (int i=0;i<1000;++i) {
            on_tick(site);
            if (jobs->visit_offers(site,[](const DMMissionOffer*,void*){},nullptr)==DM_RESULT_OK) return;
            Sleep(2);
        }
        assert(false);
    };
    const auto save = [&](bool async, const char* filename, size_t stock = 0) {
        alignas(16) char state[collected_offset+sizeof(NativeRange)]{};
        const auto addr = reinterpret_cast<uintptr_t>(state);
        auto& range = *reinterpret_cast<NativeRange*>(state+collected_offset);
        if (stock) {
            collected_rows.assign(stock, NativeString{"stock",5,{}});
            range = {reinterpret_cast<uintptr_t>(collected_rows.data()),stock,stock};
        }
        assert(async ? collect<1>(site,0,addr) : collect<0>(site,0,addr));
        std::vector<std::string> rows;
        std::string packet = "DIGSAVEG";
        for (size_t i=0;i<range.count;++i) {
            const auto& row = reinterpret_cast<NativeString*>(range.first)[i];
            rows.emplace_back(row.data,row.size);
            assert(rows.back().find("dynamic_missions:")!=0 && !sm::cash_row(rows.back()));
            packet += static_cast<char>(row.size);
            packet.append(row.data,row.size);
        }
        if(write_fault==WriteFault::substituted) {
            // Same identity, internally valid checksum, different provider value.
            sm::Decoder decoder;
            for(const auto& row:rows) decoder.take(row);
            auto altered=decoder.finish();
            auto& value=altered.records.at({"dynamic_missions","state"}).value;
            assert(!value.empty());
            value.front()^=1;
            packet="DIGSAVEG"+altered.packed();
        }
        auto path = (current.profile/"saves"/filename).u8string();
        NativeString dest{path.data(),path.size(),{}};
        const std::string previous=sm::ctx.checkpoint;
        const bool success=writer_ok && write_fault==WriteFault::none;
        auto send = [&] { assert(write(&dest,packet.data(),packet.size())==success); };
        if (async) { std::thread worker(send); worker.join(); } else send();
        frame(site);
        if (!success) {
            assert(previous==sm::ctx.checkpoint);
            rows.clear();
        } else assert(sm::identify(packet).checkpoint==sm::ctx.checkpoint);
        return rows;
    };
    const auto status = [&] {
        int value = -1;
        assert(jobs->visit_offers(site,[](const DMMissionOffer* row,void* out){
            assert(row->mission_id==10);
            *static_cast<int*>(out)=row->state;
        },&value)==DM_RESULT_OK);
        return value;
    };
    if (parcels) {
#include "land_port.inl"
        return 0;
    }
    if (money) {
#include "cash_port.inl"
        return 0;
    }
    if (paid) {
#include "vehicle_port.inl"
        return 0;
    }
    open({"dynamic_missions:2:decisions","dynamic_missions:2:10:unlocked","dynamic_missions:2:offer_pacing:4200"});
    assert(status()==DM_OFFER_PENDING);
    const auto pending = save(false,"before.save");
    const auto original=sm::disk_identity(current.profile/"saves/before.save").checkpoint;
    const auto reopen=[&] {
        std::ifstream file(current.profile/"saves/before.save",std::ios::binary);
        std::string data{std::istreambuf_iterator<char>(file),{}};
        assert(data.substr(0,8)=="DIGSAVEG");
        std::vector<std::string> rows;
        for(size_t pos=8;pos<data.size();) {
            const auto count=static_cast<unsigned char>(data[pos++]);
            assert(pos+count<=data.size());
            rows.push_back(data.substr(pos,count));
            pos+=count;
        }
        assert(rows==pending);
        sm::close();
        sm::recover_files(current.profile);
        open(rows);
        assert(sm::ctx.ready && sm::ctx.checkpoint==original && status()==DM_OFFER_PENDING);
        assert(sm::Store(current.profile).sql("SELECT id FROM checkpoints").size()==1);
        assert(!fs::exists(sm::home(current.profile)/"backups/2/complete.txt"));
    };
    for(bool async:{false,true}) {
        for(auto fault:{WriteFault::changed,WriteFault::lost,WriteFault::duplicate,WriteFault::truncated,
                        WriteFault::substituted,WriteFault::index}) {
            assert(jobs->decide_offer(site,10,DM_OFFER_ACCEPTED)==DM_RESULT_OK);
            if(fault==WriteFault::index)
                sm::Store(current.profile).sql("CREATE TRIGGER reject_index BEFORE INSERT ON checkpoints BEGIN SELECT RAISE(ABORT,'index failed'); END");
            write_fault=fault;
            assert(save(async,"before.save").empty());
            write_fault=WriteFault::none;
            if(fault==WriteFault::index) sm::Store(current.profile).sql("DROP TRIGGER reject_index");
            reopen();
        }
    }
    assert(sm::Store(current.profile).sql("SELECT id FROM pending_data").empty());
    std::puts("Both save paths rejected changed, lost, duplicate, truncated and substituted data and index failure. Previous mission reopened each time.");
    assert(jobs->decide_offer(site,10,DM_OFFER_ACCEPTED)==DM_RESULT_OK);
    assert(pay);
    pay(site,0);
    pay(site,0);
    assert(payments==1 && *reinterpret_cast<double*>(world+0x114D0)==25.50);
    // The next rotation cannot create its slot. The checkpoint itself must
    // remain committed and the failure must be reported as backup-only.
    const auto obstruction=sm::home(current.profile)/"backups/2";
    std::ofstream(obstruction)<<"backup test";
    const auto accepted_rows = save(true,"after.save");
    assert(backup_warning && !accepted_rows.empty());
    fs::remove(obstruction);
    std::puts("Post-commit backup failure reported separately.");
    sm::close();
    open(pending);
    assert(status()==DM_OFFER_PENDING);
    assert(jobs->decide_offer(site,10,DM_OFFER_ACCEPTED)==DM_RESULT_OK);
    pay(site,0);
    assert(payments==1);
    int64_t receipt = 0;
    assert(sm::api.read("dynamic_missions",SM_PLAYTHROUGH,"payment.10.0",
        [](const SMRecord* r,void* out)->int32_t {
            assert(r->length==sizeof(int64_t));
            std::memcpy(out,r->bytes,r->length);
            return SM_OK;
        },&receipt)==SM_OK && receipt==2550);
    sm::close();
    open(accepted_rows);
    assert(status()==DM_OFFER_ACCEPTED);
    sm::close();
    open({},true);
    assert(status()==-1);
    const auto vanilla = save(false,"vanilla.save");
    sm::close();
    open(vanilla);
    assert(status()==-1);
    sm::close();
    world[online_offset]=world[0x15B39]=1;
    open(accepted_rows);
    pay(site,0);
    assert(payments==1);
    const auto hosted = save(true,"host.save");
    sm::close();
    world[0x15B39]=0;
    open(hosted);
    assert(sm::ctx.role==SM_GUEST && sm::live.records.empty());
    sm::close();
    world[online_offset]=0;
    open(hosted);
    assert(status()==DM_OFFER_ACCEPTED);
    sm::close();
    open({"dynamic_missions:2:decisions","dynamic_missions:2:10:accepted"});
    pay(site,0);
    assert(payments==2); // Another playthrough of the same map.
    sm::close();
    open({"dynamic_missions:1:Quarry:10:rejected","dynamic_missions:1:Other:10:accepted"});
    assert(status()==DM_OFFER_REJECTED);
    sm::close();
    // The old mission reader used the editor's 4096-row limit on a shared
    // save array. Exercise both the legacy import and the managed re-save.
    {
        std::vector<std::array<uint8_t,0xD0>> many(1024);
        std::vector<std::string> legacy{"dynamic_missions:2:decisions"};
        std::string expected = "decisions\n";
        for (int id = 0; id < 1024; ++id) {
            std::memcpy(many[id].data()+0xC8,&id,sizeof id);
            const auto line = std::to_string(id)+":rejected";
            legacy.push_back("dynamic_missions:2:"+line);
            expected += line+"\n";
        }
        auto& native = *reinterpret_cast<NativeRange*>(world+0x5F78);
        const auto previous = native;
        native = {reinterpret_cast<uintptr_t>(many.data()),many.size(),many.size()};
        const auto verify = [&] {
            assert(sm::ctx.ready);
            size_t seen = 0;
            assert(jobs->visit_offers(site,[](const DMMissionOffer* job,void* arg) {
                auto& index = *static_cast<size_t*>(arg);
                assert(job->mission_id==static_cast<int>(index) && job->state==DM_OFFER_REJECTED);
                ++index;
            },&seen)==DM_RESULT_OK && seen==1024);
            assert(sm::live.records.at({"dynamic_missions","state"}).value==expected);
        };
        sm::Snapshot managed;
        size_t managed_count = 0;
        for (size_t total : {4096u,4097u,65536u}) {
            auto input = legacy;
            input.resize(total,"stock");
            open(input);
            verify();
            if (!managed_count) managed_count = save(false,"measure.save").size();
            assert(managed_count < total);
            const auto rows = save(total!=4096,"boundary.save",total-managed_count);
            assert(rows.size()==total);
            sm::close();
            open(rows);
            verify();
            std::printf("%zu shared rows, 1024/1024 decisions on legacy import and managed reload.\n",total);
            if (total==65536) {
                managed = sm::live;
                alignas(16) char state[collected_offset+sizeof(NativeRange)]{};
                auto& range = *reinterpret_cast<NativeRange*>(state+collected_offset);
                collected_rows.assign(total, NativeString{"stock",5,{}});
                range={reinterpret_cast<uintptr_t>(collected_rows.data()),total,total};
                assert(!collect<0>(site,0,reinterpret_cast<uintptr_t>(state)));
                assert(!collect<1>(site,0,reinterpret_cast<uintptr_t>(state)));
                assert(range.count==total);
                bool rejected = false;
                try { record_count({range.first,total+1,total+1}); } catch (...) { rejected = true; }
                assert(rejected);
            }
            sm::close();
        }
        // Hold the job count constant and vary the mission payload itself.
        std::vector<std::string> dense{"dynamic_missions:2:decisions"};
        std::string compact = "decisions\n";
        for (int id = 0; id < 1024; ++id) {
            for (auto suffix : {":accepted",":vehicle_skipped",":awaiting_submission",":payout:250"}) {
                const auto line = std::to_string(id)+suffix;
                dense.push_back("dynamic_missions:2:"+line);
                compact += line+"\n";
            }
        }
        managed.records.at({"dynamic_missions","state"}).value = compact;
        auto encoded = managed.encode();
        const auto encoded_count = encoded.size();
        assert(encoded_count<4096);
        for (size_t total : {4096u,4097u}) {
            encoded.resize(total,"stock");
            open(encoded);
            assert(sm::ctx.ready && sm::live.records.at({"dynamic_missions","state"}).value==compact);
            const auto saved = save(total==4097,"dense.save",total-encoded_count);
            assert(saved.size()==total);
            sm::close();
            open(saved);
            assert(sm::ctx.ready && sm::live.records.at({"dynamic_missions","state"}).value==compact);
            sm::close();

            auto input = dense;
            input.resize(total); // 4096 omits only the final optional payout.
            size_t bytes = 0;
            for (const auto& row : input) bytes += row.size()+1;
            assert(bytes>=131072);
            notice.clear();
            open(input, false, false);
            assert(loaded_rows.size()==total && notice=="Legacy mission data exceeds the checkpoint limit");
            assert(!sm::ctx.ready && !collect<0>(site,0,0) && !collect<1>(site,0,0));
            std::printf("%zu shared rows: dense managed state (%zu bytes) restored, legacy import (%zu bytes) blocked.\n",
                        total, compact.size(), bytes);
            sm::close();
        }
        native = previous;
    }

    open({"dynamic_missions:2:decisions","dynamic_missions:2:10:garbled"});
    assert(!sm::ctx.ready);
    assert(!collect<0>(site,0,0) && !collect<1>(site,0,0));
    sm::close();
    open({"dynamic_missions:2:decisions","dynamic_missions:2:10:accepted"});
    ambiguous = true;
    pay(site,0);
    assert(payments==2 && sm::ctx.ready); // Same legacy terrain as the earlier paid job.
    sm::close();
    terrain="distinct terrain for the interrupted payment";
    open({"dynamic_missions:2:decisions","dynamic_missions:2:10:accepted"});
    pay(site,0);
    assert(payments==3 && !sm::ctx.ready);
    assert(sm::api.recover()==SM_RECOVERY && payments==3);
    assert(!collect<0>(site,0,0) && !collect<1>(site,0,0));
    sm::close();
    session=nullptr;
    std::puts("Mission DLL migration, settings, manual and async save, rewind, payment replay, hosted reload, guest and corruption checks passed.");
    return 0;
}
