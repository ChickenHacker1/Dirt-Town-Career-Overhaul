// Included by mod.cpp inside the native adapter namespace.
void append_row(NativeRange& range,const std::string& bytes) {
    const auto count=record_count(range);
    sm::require(count<sm::native_limit && bytes.size()<128,"Checkpoint row limit");
    if(count==range.capacity) reserve_strings(&range,count?std::min<size_t>(sm::native_limit,count*2):1);
    auto& row=reinterpret_cast<NativeString*>(range.first)[count];
    row.data=row.storage;
    construct_string(&row,bytes.data(),bytes.size());
    ++range.count;
}

// Native collection can copy old provider keys from owned.toml.
// Compact in place, transferring heap ownership and rebasing inline strings.
bool legacy_row(const NativeString& row) {
    const std::string_view text(row.data,row.size);
    return sm::land_row(text)||sm::fleet_row(text)||sm::cash_row(text);
}
void strip_legacy_rows(NativeRange& range) {
    const auto count=record_count(range);
    auto* rows=reinterpret_cast<NativeString*>(range.first);
    size_t kept=0;
    for(size_t i=0;i<count;++i) {
        auto& row=rows[i];
        if(legacy_row(row)) {
            destroy_string(&row);
            continue;
        }
        if(kept!=i) {
            rows[kept]=row;
            if(row.data==row.storage) rows[kept].data=rows[kept].storage;
        }
        ++kept;
    }
    range.count=kept;
}

template<size_t index>
bool collect(uintptr_t site,uintptr_t path,uintptr_t state) {
    const auto next=reinterpret_cast<Collect>(original_collect[index]);
    if(!installed||!session||session->site!=site||!playable(site)||is_guest(site))
        return next(site,path,state);
    if(!sm::on_thread()) return false;
    drain_commits();
    if(!sm::ctx.ready||sm::ctx.role!=role(site)||session->context.state==LS_FAILED) return false;
    if(!next(site,path,state)) return false;
    try {
        sm::Store store(session->profile);
        auto& ctx=session->context;
        std::string name;
        if constexpr(sm::linking) if(session->pending_choice) {
            auto& choice=*session->pending_choice;
            sm::require(sm::ctx.role==SM_SOLO&&choice.valid(),"Invalid enrollment");
            if(choice.creating) name=choice.name.data();
            if(!session->pending_member) {
                auto run=choice.creating?new_id():choice.groups.at(choice.selected-1).first;
                const auto group=choice.creating?run:Registry(session->profile).read().at(run).group;
                session->pending_member=Enrollment{group,run,new_id()};
            }
        }
        const auto staged=session->pending_member;
        const Id run=staged?staged->run:Id(ctx.run);
        const Id member=staged?staged->member:Id(ctx.member);
        auto& range=*reinterpret_cast<NativeRange*>(state+collected_offset);
        const auto count=record_count(range);
        const auto* rows=reinterpret_cast<const NativeString*>(range.first);
        size_t used=run.empty()?0:1;
        for(size_t i=0;i<count;++i) if(!legacy_row(rows[i])) ++used;
        // Check the entire addition before changing the native list or journal.
        auto snap=sm::stage(store,run,member,staged?session->map:fs::path{},name,
                            used>=sm::native_limit?0:sm::native_limit-used);
        strip_legacy_rows(range);
        for(const auto& text:snap.rows) append_row(range,text);
        if(!run.empty()) append_row(range,Marker{run,member,snap.checkpoint}.encode());
        return true;
    } catch(const std::exception& error) {
        log(error.what()); sm::notify(SM_CHECKPOINT_FAILED);
        if(loader->Toast) loader->Toast(error.what());
        return false;
    }
}

bool write(const NativeString* path,const char* bytes,size_t size) {
    auto native=reinterpret_cast<Write>(original_write);
    if(!installed||!bytes||size<8||std::string_view(bytes,8)!="DIGSAVEG") return native(path,bytes,size);
    sm::Receipt event;
    try {
        const auto snap=sm::identify({bytes,size});
        if(snap.play.empty()) {
            const std::string_view packet(bytes,size);
            sm::require(packet.find("sm_data:")==packet.npos&&packet.find("sm_save:")==packet.npos,
                        "Managed save is missing a valid checkpoint header.");
            return native(path,bytes,size);
        }
        const auto file=native_path(reinterpret_cast<uintptr_t>(path));
        sm::require(file.is_absolute()&&!_wcsicmp(file.extension().c_str(),L".save")&&
            !_wcsicmp(file.parent_path().filename().c_str(),L"saves"),"Unexpected native checkpoint path");
        auto root=file.parent_path().parent_path();
        sm::require(fs::exists(sm::database(root)),"No staged database for this destination");
        sm::Store db(root);
        event=sm::prepare(db,snap,file,size);
        sm::publish(db,event,{bytes,size},[&](const fs::path& temp) {
            const auto name=temp.u8string();
            const NativeString dest{name.data(),name.size(),{}};
            return native(&dest,bytes,size);
        });
        if(!event.error.empty()) log(event.error.c_str());
    } catch(const std::exception& e) {
        event.error=e.what();
        log(e.what());
    }
    // Do not call provider code or touch gameplay memory from a writer thread.
    const bool committed=event.success;
    const std::lock_guard lock(completion_mutex);
    completions.push_back(std::move(event));
    return committed;
}
