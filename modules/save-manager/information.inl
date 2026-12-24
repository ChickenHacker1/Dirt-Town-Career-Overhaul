// Native paper controls use the current game's ImGui context.
void draw_information(gui::PaperTypography type) {
    const gui::PaperDialog dialog("##sm_info_host","##sm_info","Save Manager",
                                  450.f*gui::paper_scale(type),type,gui::PaperBacking::clipboard);
    if(!dialog) return;
    const bool recovery=session->recovery;
    {
        const gui::PaperSettingsBody body("##sm_information_body",ImGui::GetMainViewport()->WorkSize.y*0.58f,
                                          gui::paper_button_outset()+1.f);
        const auto& ctx=sm::ctx;
        gui::paper_heading(recovery?"Recovery":"Save information",type,1.05f);
        gui::paper_rule();
        if(recovery) {
            if(!sm::reason.empty()) ImGui::TextWrapped("%s",sm::reason.c_str());
            else ImGui::TextWrapped("No blocking error in this session.");
            if(!sm::identity_valid)
                ImGui::TextWrapped("Leave this site. Reopen after recovery or start a career with isolated cash and fleet. Keep a copy of this profile before restoring a backup.");
            else ImGui::TextWrapped("Retry checks receipts without repeating a payment.");
            if(sm::identity_valid && gui::paper_button("Retry verification")) {
                auto rc=sm::recover();
                if(loader->Toast) loader->Toast(rc==SM_OK?"Verification complete.":"Recovery still required. Check the log.");
            }
            gui::paper_rule();
            ImGui::TextWrapped("Checkpoint backups are under save-manager/backups in this profile.");
            for(int i=0;i<3;++i) {
                const auto dir=sm::home(session->profile)/"backups"/std::to_string(i);
                std::ifstream file(dir/"complete.txt");
                std::string profile_id,name;
                if(std::getline(file,profile_id)&&std::getline(file,name)&&profile_id==ctx.profile)
                    ImGui::TextWrapped("Slot %d    %s",i,name.c_str());
            }
            ImGui::TextWrapped("Close Dirt Town before restoring files. A profile restore affects all saves and balances in this profile. See MIGRATION.md for instructions.");
        } else {
            const auto site=session->map.stem().u8string();
            ImGui::TextWrapped("%s",site.c_str());
            ImGui::Text("Session    %s",ctx.role==SM_GUEST?"Guest":ctx.role==SM_HOST?"Host":ctx.role==SM_SOLO?"Single-player":"Loading");
            ImGui::TextWrapped("Playthrough    %s",*ctx.playthrough?ctx.playthrough:"Personal profile only");
            ImGui::TextWrapped("Checkpoint    %s",*ctx.checkpoint?ctx.checkpoint:"None in this session");
            if constexpr(sm::linking) ImGui::TextWrapped("Linked run    %s",*ctx.run?ctx.run:"None");
            if(!ctx.ready) ImGui::TextWrapped("Managed writes unavailable. See Recovery.");
            gui::paper_rule();
            gui::paper_heading("Save providers",type,1.05f);
            if(sm::providers.empty()) ImGui::TextWrapped("No gameplay providers registered.");
            for(auto& [key,p]:sm::providers) ImGui::TextWrapped("%s   %s",key.c_str(),p.module_version);
            std::set<std::string> missing;
            for(auto& [key,r]:sm::live.records)
                if(!sm::providers.count(r.module)) missing.insert(r.module);
            for(auto& id:missing) ImGui::TextWrapped("%s   Missing. Records retained.",id.c_str());
            if(ctx.role==SM_GUEST) ImGui::TextWrapped("Guests keep their own profile. The host manages site saves.");
        }
    }
    gui::paper_rule();
    if(dialog.close_requested()||ImGui::IsKeyPressed(ImGuiKey_Escape,false)||gui::paper_button("Close")) {
        session->information=false;
        dialog.close();
        return;
    }
    ImGui::SameLine();
    if(gui::paper_button(recovery?"Save information":"Recovery")) session->recovery=!recovery;
    if constexpr(sm::linking) if(!recovery&&sm::ctx.ready&&sm::ctx.role==SM_SOLO&&session->context.state==LS_UNLINKED&&!session->pending_choice) {
        if(gui::paper_button("Add to Linked Save")) {
            session->pause_choice=group_choices(session->profile);
            session->information=false; dialog.close();
        }
    }
}
