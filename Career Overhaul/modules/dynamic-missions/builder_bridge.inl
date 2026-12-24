// Called by the optional Mission Builder after both mods have loaded.
extern "C" __declspec(dllexport) int DM_EditorV1(uintptr_t site, int id, DMEditorOp op,
        DMEditorRules* rules, DMMeasure callback, void* user) noexcept {
    try {
        if (!site || !rules || !api) return -1;
        auto frame = prepare_editor(site);
        if (!frame.settings) return 0;
        auto& state=*frame.settings;
        if (id!=-1 && !state.known_ids.count(id)) return -1;
        auto& f=state.flags.offers;
        if (op==DM_READ) {
            if (id==-1) {
                *rules={};
                rules->contract=1;
                rules->earned=1;
                rules->reputation_enabled=f.reputation_enabled;
                return 1;
            }
            auto tasks=mission_tasks(site,id);
            if (!tasks) return -1;
            *rules=builder_rules(f,id,state.known_ids,suggest_requirements(*tasks));
            return 1;
        }
        if (op==DM_SIZES && callback) {
            auto data=loaded_vehicle_data(state);
            if (!data) return 0;
            framework::StationCatalog station{};
            if (auto read=framework::station_catalog_reader(api->game)) read(&station);
            for (const auto& [model,label] : catalog_vehicles(station)) {
                auto found=data->by_model.find(model);
                if (found==data->by_model.end()) continue;
                const auto& [category,value]=found->second;
                for (int i=0; i<4; ++i) if (vehicle_categories[i].category==category)
                    callback(i,model.c_str(),label.c_str(),value,user);
            }
            return 1;
        }
        if (op!=DM_WRITE || !merge_builder_rules(f,id,state.known_ids,*rules)) return -1;
        state.form={};
        state.reputation_draft_mission.reset();
        state.cash_penalty_draft_mission.reset();
        queue_save(frame);
        return 1;
    } catch (const std::exception& e) {
        api->Log(mod_id,"Mission Builder integration: %s",e.what());
        return -1;
    }
}

