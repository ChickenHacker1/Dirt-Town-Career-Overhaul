// Exercise the provider DLLs together, including the pending work window.
{
    std::vector<std::array<uint8_t,0xD0>> many(1024);
    auto& missions_range=*reinterpret_cast<NativeRange*>(world+0x5F78);
    const auto previous=missions_range;
    missions_range={reinterpret_cast<uintptr_t>(many.data()),many.size(),many.size()};
    std::vector<std::string> base{"dynamic_missions:2:decisions","cash_control:1:global"};
    for(int id=0;id<1024;++id) {
        std::memcpy(many[id].data()+0xC8,&id,sizeof id);
        base.push_back("dynamic_missions:2:"+std::to_string(id)+":rejected");
    }
    const auto work="land_ownership:work1:"+scope+old+":"+
                    std::to_string(*reinterpret_cast<uint32_t*>(world+0x174BC))+":cells:";
    const auto read_rows=[](const auto& rows) {
        sm::Decoder decoder;
        for(const auto& row:rows) decoder.take(row);
        return decoder.finish();
    };
    std::vector<std::string> earlier_rows;
    std::string earlier_work;
    for(int cells:{4250,4400}) {
        auto input=base;
        for(int cell=0;cell<cells;++cell) {
            if(cell%1024==0) input.push_back(work);
            input.back()+=std::to_string(cell)+"/1/0.1,";
        }
        if(earlier_rows.empty()) open(input);
        else {
            // Supply a larger pending window on the same playthrough.
            auto updated=read_rows(earlier_rows);
            auto& land_state=updated.records.at({"land_ownership","parcels"}).value;
            land_state.erase(land_state.find(work));
            for(size_t i=base.size();i<input.size();++i) land_state+=input[i]+"\n";
            open(updated.encode());
        }
        assert(sm::ctx.ready);
        const auto manual=save(false,earlier_rows.empty()?"earlier-manual.save":"large-manual.save");
        const auto automatic=save(true,"large-auto.save");
        const auto snapshot=read_rows(manual);
        const auto& parcels_data=snapshot.records.at({"land_ownership","parcels"}).value;
        const auto& decisions=snapshot.records.at({"dynamic_missions","state"}).value;
        assert(std::count(parcels_data.begin(),parcels_data.end(),'/')==cells*2);
        assert(decisions.find("1023:rejected\n")!=decisions.npos);
        assert(manual.back()[8]==(cells==4250?'1':'2'));
        assert(automatic.back()[8]==manual.back()[8]);
        if(cells==4250) {
            // A smaller save can also need compact rows when native classes fill the list.
            const auto crowded=save(false,"crowded.save",sm::native_limit-manual.size()+1);
            assert(crowded.back()[8]=='2' && read_rows(crowded).records.at({"land_ownership","parcels"}).value==parcels_data);
        } else {
            assert(snapshot.play==read_rows(earlier_rows).play);
            const auto free=sm::native_limit-manual.size();
            assert(save(true,"full.save",free).size()==sm::native_limit);
            const auto before=sm::Store(current.profile).sql("SELECT id FROM pending");
            for(bool async:{false,true}) {
                alignas(16) char state[collected_offset+sizeof(NativeRange)]{};
                const auto addr=reinterpret_cast<uintptr_t>(state);
                auto& range=*reinterpret_cast<NativeRange*>(state+collected_offset);
                collected_rows.assign(free+1,NativeString{"stock",5,{}});
                range={reinterpret_cast<uintptr_t>(collected_rows.data()),free+1,free+1};
                capacity_warning.clear();
                assert(!(async?collect<1>(site,0,addr):collect<0>(site,0,addr)));
                assert(range.count==free+1 && capacity_warning.find("land_ownership")!=capacity_warning.npos &&
                       capacity_warning.find("dynamic_missions")!=capacity_warning.npos);
                assert(sm::Store(current.profile).sql("SELECT id FROM pending")==before);
            }
            write_fault=WriteFault::changed;
            assert(save(true,"large-manual.save").empty());
            write_fault=WriteFault::none;
            assert(sm::verify_rows(sm::checkpoint_tail(current.profile/"saves/large-manual.save"),
                                   snapshot.packed()).checkpoint==snapshot.checkpoint);
        }
        std::printf("Combined checkpoint: %d cells, %zu land bytes, %zu mission bytes, %zu rows.\n",
                    cells,parcels_data.size(),decisions.size(),manual.size());
        std::fflush(stdout);
        sm::close();
        for(const auto* rows:{&manual,&automatic}) {
            open(*rows);
            assert(sm::ctx.ready);
            const auto restored=read_rows(save(false,"large-reloaded.save"));
            for(const auto& [key,item]:snapshot.records)
                assert(restored.records.at(key).value==item.value);
            sm::close();
        }
        if(earlier_rows.empty()) {earlier_rows=manual;earlier_work=parcels_data;}
        else assert(parcels_data!=earlier_work);
    }
    open(earlier_rows);
    assert(read_rows(save(true,"large-rewind.save")).records.at({"land_ownership","parcels"}).value==earlier_work);
    sm::close();
    missions_range=previous;
}
