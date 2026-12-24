#include "../player_offers.cpp"
#include "../../../shared-gui/new_save.hpp"
#include "../../../shared-gui/searchable_list.hpp"

#include <cassert>
#include <iostream>
#include <limits>

using namespace dynamic_missions;
namespace setup = framework::gui::new_save::detail;

extern "C" __declspec(dllexport) const DTNewSaveRuntime* DTGetNewSaveRuntime(uint32_t version) {
    return setup::installed && version == DT_NEW_SAVE_RUNTIME_V1 ? &setup::runtime : nullptr;
}

namespace {
template<class T>
void write_native(void* record, size_t offset, const T& value) {
    std::memcpy(static_cast<uint8_t*>(record) + offset, &value, sizeof value);
}

int read_kind(const PauseJobsView::TaskBytes& task) {
    int kind = -1;
    std::memcpy(&kind, task.bytes.data(), sizeof kind);
    return kind;
}

int read_group(const PauseJobsView::TaskBytes& task) {
    int group = -1;
    std::memcpy(&group, task.bytes.data() + task_mission_index_offset, sizeof group);
    return group;
}

std::vector<int> drawn_level_markers;
std::vector<PVVehicleOffer> test_market;
std::vector<LO_WorkArea> parcel_work;
MissionIds registered_job_sites;
LO_OwnershipListener purchase_listener = nullptr;
void* purchase_listener_user = nullptr;

uint64_t subscribe_test_purchases(LO_OwnershipListener listener, void* user) {
    assert(!purchase_listener);
    purchase_listener = listener;
    purchase_listener_user = user;
    return 1;
}

void unsubscribe_test_purchases(uint64_t id) {
    assert(id == 1 && purchase_listener);
    purchase_listener = nullptr;
    purchase_listener_user = nullptr;
}

LO_Result replace_test_work(uintptr_t, const char* source, const LO_WorkArea* areas, uint32_t count) {
    assert(std::string_view(source) == mod_id);
    parcel_work.clear();
    if (count) parcel_work.assign(areas, areas + count);
    return LO_OK;
}

int32_t visit_test_market(uintptr_t, PVVehicleOfferVisitor visitor, void* user) {
    for (const auto& item : test_market) visitor(&item, user);
    return PV_VISIT_OK;
}
void record_level_markers(uintptr_t site) {
    drawn_level_markers.clear();
    const auto tasks = native_range(site + gameplay_tasks_offset, task_stride);
    assert(tasks);
    for (auto item = tasks->first; item < tasks->end(task_stride); item += task_stride) {
        int kind = -1;
        int group = -1;
        assert(read_game(item, kind) && read_game(item + task_mission_index_offset, group));
        if (kind == static_cast<int>(TaskKind::level)) drawn_level_markers.push_back(group);
    }
}

void tracker_wrap(float wrap) { ImGui::PushTextWrapPos(wrap); }

__m128 record_native_tracker(uintptr_t, bool, uintptr_t, uintptr_t, uintptr_t, float,
                              uintptr_t, uintptr_t, const NativeRange* tracking) {
    for (auto at = tracking->first; at < tracking->end(1); ++at) {
        uint8_t tracked = 0;
        assert(read_game(at, tracked));
        if (!tracked) continue;
        assert(tracker_pending_text && std::string_view(tracker_pending_text) == "2 pending jobs available");
        const float before = ImGui::GetCursorPosY();
        start_native_tracker_content(0.f);
        assert(ImGui::GetCursorPosY() > before);
        ImGui::PopTextWrapPos();
        break;
    }
    return _mm_setzero_ps();
}

auto capture_rows(std::vector<std::string>& rows) {
    return [&rows](std::string_view row) { rows.emplace_back(row); };
}

void fake_native_credit(uintptr_t site, size_t task_index) {
    const double amounts[]{200.0, 17.25, 25.50, 0.0};
    *reinterpret_cast<double*>(site + mission_balance_offset) += amounts[task_index];
}

void finish_first_native_objective(uintptr_t site) {
    const auto completed = native_range(site + completed_missions_offset, 1);
    assert(completed && completed->count > 0);
    *reinterpret_cast<uint8_t*>(completed->first) = 1;
}

SaveOfferStrings simulate_restore(const std::vector<std::string>& state) {
    return read_save_decisions(std::vector<std::string_view>(state.begin(), state.end()), "a_site");
}

void check_jobs_lines(uintptr_t site) {
    // Reproduce the game's shared native text and font-height targets.
    static int drawn;
    static ImVec2 native_position;
    original_empty_text = original_tracking_help = reinterpret_cast<void*>(
        +[](uintptr_t, unsigned, uint64_t xy, const char*, float, unsigned) {
            ++drawn;
            std::memcpy(&native_position, &xy, sizeof xy);
        });
    original_empty_jobs_height = original_tracking_help_height =
        reinterpret_cast<void*>(+[](unsigned) { return 10.f; });
    pause_site = site;
    std::vector<ActiveJobRow> active;
    pause_active_jobs = &active;
    const auto render = [&](bool tracking, bool expect_text, bool check_hover = false) {
        ImGui::NewFrame();
        ImGui::SetNextWindowPos({10.f, 10.f});
        ImGui::SetNextWindowSize({740.f, 560.f});
        ImGui::Begin("Jobs", nullptr, ImGuiWindowFlags_NoTitleBar);
        const ImVec2 origin{24.f, 48.f};
        ImGui::PushClipRect({origin.x, 20.f}, {740.f, 550.f}, true);
        uint64_t xy;
        std::memcpy(&xy, &origin, sizeof xy);
        drawn = 0;
        if (tracking) draw_tracking_help(0, 0, xy, "tracking help", 0, 0);
        else draw_empty_jobs(0, 0, xy, "free play", 0, 0);
        assert(drawn == (expect_text ? 1 : 0));
        const float spacing = tracking ? tracking_help_line_spacing : empty_jobs_line_spacing;
        const float reserved = (tracking ? tracking_help_height(0) : empty_jobs_height(0)) * spacing;
        assert(reserved > 0.f && offer_list_height == 0.f);
        if (expect_text)
            assert(std::abs(native_position.y + 10.f * spacing - origin.y - reserved) < 0.001f);
        if (check_hover) {
            float left = FLT_MAX;
            for (const auto& vertex : ImGui::GetWindowDrawList()->VtxBuffer)
                if (vertex.col == framework::gui::paper::red && vertex.pos.y < origin.y + 45.f)
                    left = std::min(left, vertex.pos.x);
            assert(left >= origin.x && left < origin.x + 10.f);
        }
        ImGui::PopClipRect();
        ImGui::End();
        ImGui::Render();
    };
    render(false, false);
    for (float scale : {1.f, 1.67f, 2.f}) {
        frame_gui.scale = scale;
        ImGui::GetIO().AddMousePosEvent(40.f, 60.f);
        render(false, false, true);
    }
    frame_gui.scale = 1.f;
    render(true, true);
    auto offers = std::move(session.offers);
    session.offers.clear();
    active.push_back({10, "Active job"});
    render(false, false);
    render(true, true);
    active.clear();
    render(false, true);
    session.reputation_enabled = true;
    render(false, true);
    session.reputation_enabled = false;
    session.offers = std::move(offers);
    pause_active_jobs = nullptr;
    pause_site = 0;
    original_empty_text = original_tracking_help = nullptr;
    original_empty_jobs_height = original_tracking_help_height = nullptr;
}

float render_pending_rows(uintptr_t site, const std::vector<ActiveJobRow>& active = {},
                          std::string* job_controls = nullptr) {
    ImGui::NewFrame();
    ImGui::SetNextWindowPos({10.f, 10.f});
    ImGui::SetNextWindowSize({540.f, 560.f});
    ImGui::Begin("Jobs", nullptr, ImGuiWindowFlags_NoTitleBar);
    const auto position = ImGui::GetCursorScreenPos();
    const auto accept_id = ImGui::GetID("Accept");
    uint64_t xy = 0;
    std::memcpy(&xy, &position, sizeof xy);
    if (job_controls) ImGui::LogToBuffer();
    const float height = draw_offer_list(xy, site, active);
    if (job_controls) {
        *job_controls = ImGui::GetCurrentContext()->LogBuffer.c_str();
        ImGui::LogFinish();
    }
    const auto restored = ImGui::GetCursorScreenPos();
    assert(restored.x == position.x && restored.y == position.y);
    assert(ImGui::GetID("Accept") == accept_id);
    ImGui::End();
    ImGui::Render();
    return height;
}
}

int main() {
    using framework::gui::editor::search_list_matches;
    assert(search_list_matches({"custom_l2350", "Large wheel loader"}, "WHEEL LOADER"));
    assert(search_list_matches({"custom_l2350", "Large wheel loader"}, "L2350"));
    assert(!search_list_matches({"custom_l2350", "Large wheel loader"}, "dozer"));
    const auto* missions_api = DMGetMissionApi(DM_MISSION_API_V1);
    assert(missions_api && missions_api->version == DM_MISSION_API_V1 &&
           missions_api->size == sizeof(DMMissionApi) && missions_api->offer_size == sizeof(DMMissionOffer));
    const auto* v2 = DMGetMissionApi(DM_MISSION_API_V2);
    assert(v2 && v2->version == DM_MISSION_API_V2 && v2->size == sizeof(DMMissionApiV2));
    const auto* abandonment_api = reinterpret_cast<const DMMissionApiV2*>(v2);
    assert(!DMGetMissionApi(0) && !DMGetMissionApi(3));

    const auto profile_root = fs::temp_directory_path() /
        (L"dt-unlock-test-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
    assert(SetEnvironmentVariableW(L"APPDATA", profile_root.c_str()));
    fs::create_directories(profile_root);
    alignas(16) std::array<uint8_t, gameplay_tick_offset + sizeof(uint32_t)> state{};
    const auto site = reinterpret_cast<uintptr_t>(state.data());
    std::vector<PauseJobsView::MissionBytes> missions(3);
    for (size_t i = 0; i < missions.size(); ++i)
        write_native(missions[i].bytes.data(), mission_id_offset, static_cast<int>(10 + 2 * i));
    auto native_missions = borrow_vector(missions);
    write_native(state.data(), site_missions_offset, native_missions);
    std::vector<PauseJobsView::TaskBytes> tasks(4);
    const int owners[]{0, 1, 1, 2};
    for (size_t i = 0; i < tasks.size(); ++i) {
        write_native(tasks[i].bytes.data(), 0, static_cast<int>(TaskKind::level));
        write_native(tasks[i].bytes.data(), task_mission_index_offset, owners[i]);
    }
    write_native(tasks[0].bytes.data(), task_pay_offset, -50.f);
    write_native(tasks[1].bytes.data(), task_pay_offset, 1000.75f);
    write_native(tasks[2].bytes.data(), task_pay_offset, 25.5f);
    write_native(tasks[3].bytes.data(), task_pay_offset, 789.f);
    const std::string pad = "West pad";
    write_native(tasks[1].bytes.data(), 0x8, pad.data());
    write_native(tasks[1].bytes.data(), 0x10, pad.size());
    write_native(state.data(), gameplay_tasks_offset, borrow_vector(tasks));
    std::vector<uint8_t> completed{0, 1, 1};
    write_native(state.data(), completed_missions_offset, borrow_vector(completed));
    std::vector<std::array<uint8_t, task_progress_stride>> progress(tasks.size());
    progress[1][0] = 1;
    write_native(state.data(), task_progress_offset, borrow_vector(progress));
    std::vector<uint8_t> tracking{1, 1, 0};
    const auto native_tracking = borrow_vector(tracking);

    session.site = site;
    session.offers_ready = true;
    session.offers[12] = Offer{"Foundations"};
    session.offers[12].brief = "Level the foundation for new construction.";
    session.offers[14] = Offer{"Second offer", Phase::accepted};
    session.objective_previews = preview_job_objectives(nullptr, site, {10, 12});
    assert((session.objective_previews.expected_payouts == std::map<int, double>{{10, 0.0}, {12, 1026.25}}));
    write_native(tasks[2].bytes.data(), task_pay_offset, std::numeric_limits<float>::quiet_NaN());
    assert((preview_job_objectives(nullptr, site, {10, 12}).expected_payouts == std::map<int, double>{{10, 0.0}}));
    write_native(tasks[2].bytes.data(), task_pay_offset, 25.5f);
    write_native(tasks[3].bytes.data(), 0, static_cast<int>(TaskKind::todo));
    assert(preview_job_objectives(nullptr, site, {14}).expected_payouts.at(14) == 0.0);
    write_native(tasks[3].bytes.data(), 0, static_cast<int>(TaskKind::level));
    session.objective_previews = preview_job_objectives(nullptr, site, {12});
    assert(session.objective_previews.lines.size() == 1);
    const auto& objectives = session.objective_previews.lines.at(12);
    assert(objectives.size() == 2 && objectives[0].label == "Level · West pad" &&
           objectives[0].progress.empty() && objectives[1].label == "Level");
    const auto hidden = hidden_missions(site);
    assert((hidden == std::vector<uint8_t>{0, 1, 0}));
    assert(pending_on(site) == 1);
    enabled = true;
    struct ObservedOffer {
        int32_t id;
        int32_t state;
        std::string title;
        std::string brief;
        double actual_payout;
    };
    using ObservedOffers = std::vector<ObservedOffer>;
    const auto record_offer = [](const DMMissionOffer* offer, void* user) {
        static_cast<ObservedOffers*>(user)->push_back(
            {offer->mission_id, offer->state, offer->title, offer->brief, offer->actual_payout});
    };
    ObservedOffers observed;
    assert(missions_api->visit_offers(site, record_offer, &observed) == DM_RESULT_OK);
    assert(observed.size() == 2);
    assert(observed[0].id == 12 && observed[0].state == DM_OFFER_PENDING);
    assert(observed[0].title == "Foundations" && observed[0].brief == session.offers.at(12).brief);
    assert(observed[1].id == 14 && observed[1].state == DM_OFFER_COMPLETED);
    assert(observed[1].actual_payout == DM_PAYOUT_UNAVAILABLE);
    completed[2] = 0;
    observed.clear();
    assert(missions_api->visit_offers(site, record_offer, &observed) == DM_RESULT_OK);
    assert(observed[1].state == DM_OFFER_ACCEPTED);
    completed[2] = 1;
    assert(missions_api->visit_offers(0, record_offer, &observed) == DM_RESULT_UNAVAILABLE);
    assert(missions_api->visit_offers(site, nullptr, nullptr) == DM_RESULT_INVALID_ARGUMENT);
    assert(missions_api->decide_offer(site + 8, 12, DM_OFFER_ACCEPTED) == DM_RESULT_UNAVAILABLE);
    assert(missions_api->decide_offer(site, -1, DM_OFFER_ACCEPTED) == DM_RESULT_INVALID_ARGUMENT);
    assert(missions_api->decide_offer(site, 12, DM_OFFER_COMPLETED) == DM_RESULT_INVALID_ARGUMENT);
    assert(missions_api->decide_offer(site, 10, DM_OFFER_REJECTED) == DM_RESULT_UNKNOWN_OFFER);
    original_level_markers = reinterpret_cast<void*>(&record_level_markers);
    draw_level_markers(site);
    assert((drawn_level_markers == std::vector<int>{0, 2}));
    assert(read_kind(tasks[1]) == static_cast<int>(TaskKind::level));
    {
        const BlockedTasks blocked(site, hidden);
        assert(read_kind(tasks[0]) == static_cast<int>(TaskKind::level));
        assert(read_kind(tasks[1]) == static_cast<int>(TaskKind::todo));
        assert(read_kind(tasks[2]) == static_cast<int>(TaskKind::todo));
        assert(read_kind(tasks[3]) == static_cast<int>(TaskKind::level));
        assert(progress[1][0] == 0);
    }
    assert(read_kind(tasks[1]) == static_cast<int>(TaskKind::level) && progress[1][0] == 1);

    // Only the pause view drops finished jobs. Tracking indices still map back
    // to the original native arrays even with gaps in the visible missions.
    assert((hidden_missions(site, MissionView::pause) == std::vector<uint8_t>{0, 1, 1}));
    completed = {1, 1, 0};
    write_native(state.data(), completed_missions_offset, borrow_vector(completed));
    PauseJobsView filtered;
    assert(filtered.prepare(site, reinterpret_cast<uintptr_t>(&native_tracking), hidden_missions(site, MissionView::pause)));
    assert(filtered.missions.size() == 1 && filtered.original_indices[0] == 2);
    assert(read_group(filtered.tasks[0]) == -1 && read_group(filtered.tasks[3]) == 0);
    filtered.tracking[0] = 1;
    filtered.update_tracking();
    assert((tracking == std::vector<uint8_t>{1, 1, 1}));
    assert((completed == std::vector<uint8_t>{1, 1, 0}) && hidden_missions(site) == hidden);
    tracking[2] = 0;
    completed[0] = 0;
    completed[2] = 1;
    PauseJobsView view;
    assert(view.prepare(site, reinterpret_cast<uintptr_t>(&native_tracking), hidden));
    assert(view.missions.size() == 2);
    assert((view.completed == std::vector<uint8_t>{0, 1}));
    assert((view.tracking == std::vector<uint8_t>{1, 0}));
    assert(read_group(view.tasks[0]) == 0);
    assert(read_group(view.tasks[1]) == -1);
    assert(read_group(view.tasks[3]) == 1);
    assert(read_group(tasks[3]) == 2);
    view.tracking[0] = 0;
    view.tracking[1] = 1;
    view.update_tracking();
    assert((tracking == std::vector<uint8_t>{0, 1, 1}));

    session.offers[10] = Offer{"Third offer"};
    session.offers[14].phase = Phase::rejected;
    assert((hidden_missions(site) == std::vector<uint8_t>{1, 1, 1}));
    assert(pending_on(site) == 2 && pending_label(2) == "2 pending jobs available");
    draw_level_markers(site);
    assert(drawn_level_markers.empty());
    session.offers[12].phase = Phase::accepted;
    draw_level_markers(site);
    assert((drawn_level_markers == std::vector<int>{1, 1}));
    session.offers[12].phase = Phase::pending;
    enabled = false;
    draw_level_markers(site);
    assert((drawn_level_markers == std::vector<int>{0, 1, 1, 2}));
    PauseJobsView pending;
    assert(pending.prepare(site, reinterpret_cast<uintptr_t>(&native_tracking), hidden_missions(site)));
    assert(pending.missions.empty() && pending.tracking.empty());

    auto* context = ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = {800.f, 600.f};
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    frame_gui.context = context;
    frame_gui.font_regular = io.Fonts->AddFontDefault();
    frame_gui.font_bold = frame_gui.font_regular;
    frame_gui.scale = 1.f;
    original_native_tracker = reinterpret_cast<void*>(&record_native_tracker);
    original_native_tracker_wrap = reinterpret_cast<void*>(&tracker_wrap);
    pending_tracker_installed = true;
    ImGui::NewFrame();
    const auto& vertices = ImGui::GetForegroundDrawList()->VtxBuffer;
    ImGui::SetCurrentContext(nullptr);
    draw_pending_tracker(2);
    assert(ImGui::GetCurrentContext() == nullptr);
    ImGui::SetCurrentContext(context);
    const framework::gui::HudLabelStyle label_style;
    assert(vertices.Size > 8 && vertices[4].col == label_style.background);
    assert(vertices[4].pos.y == label_style.margin.y);
    assert(vertices[6].pos.x == io.DisplaySize.x - label_style.margin.x);
    const int drawn_vertices = vertices.Size;
    frame_gui.scale = 0.f;
    draw_pending_tracker(2);
    assert(vertices.Size == drawn_vertices);
    frame_gui.scale = 1.f;
    ImGui::Begin("Tracker");
    draw_native_tracker(site + tracker_site_offset, false, 0, 0, 0, 1.f, 0, 0, &native_tracking);
    assert(!tracker_header_drawn && !tracker_pending_text);
    session.offers[14].phase = Phase::accepted;
    draw_native_tracker(site + tracker_site_offset, false, 0, 0, 0, 1.f, 0, 0, &native_tracking);
    assert(tracker_header_drawn && !tracker_pending_text);
    session.offers[14].phase = Phase::rejected;
    tracker_header_drawn = false;
    pending_tracker_installed = false;
    ImGui::End();
    ImGui::Render();
    const auto two = pending_rows(site);
    assert(two.size() == 2 && two[0].id == 10 && two[1].id == 12);
    assert(two[0].brief.empty() && two[0].objectives.empty());
    assert(two[0].payout == "Unavailable");
    assert(two[1].brief == "Level the foundation for new construction." && two[1].objectives.size() == 2);
    assert(two[1].payout == "$1,026.25");
    assert(expected_payout(0.0) == "$0");
    assert(expected_payout(1'234'567.0) == "$1,234,567");
    check_jobs_lines(site);
    render_pending_rows(site);
    std::string job_controls;
    render_pending_rows(site, {}, &job_controls);
    assert(job_controls.find("Job submission penalty") == std::string::npos);
    const float two_rows = render_pending_rows(site);
    const float active_row = render_pending_rows(site, {{99, "Active job"}});
    assert(active_row > two_rows);
    session.offers[14].phase = Phase::pending;
    const float three_rows = render_pending_rows(site);
    assert(two_rows > 0.f && three_rows == two_rows);
    for (int id = 16; id < 40; ++id) session.offers[id] = Offer{"Additional job"};
    assert(pending_rows(site).size() == 27);
    assert(render_pending_rows(site, {}, &job_controls) == two_rows);
    assert(job_controls.find("Offer 1 of 27") != std::string::npos &&
           job_controls.find("Third offer") != std::string::npos &&
           job_controls.find("Foundations") == std::string::npos);
    // Exercise the actual previous arrow and wrap around to the last offer.
    const auto click = [&](float x, float y) {
        io.AddMousePosEvent(x, y);
        render_pending_rows(site);
        io.AddMouseButtonEvent(0, true);
        render_pending_rows(site);
        io.AddMouseButtonEvent(0, false);
        render_pending_rows(site);
    };
    click(28.f, 28.f);
    assert(jobs_selection.offer == 39);
    jobs_selection.offer = 12;
    session.objective_previews.lines[12][0].progress = "72% level, 8 red cells";
    render_pending_rows(site, {}, &job_controls);
    assert(job_controls.find("72% level, 8 red cells") != std::string::npos &&
           job_controls.find("$1,026.25") != std::string::npos &&
           job_controls.find("Level the foundation") != std::string::npos &&
           job_controls.find("Third offer") == std::string::npos);
    {
        RequirementOverrides fields;
        fields.vehicle_categories.emplace();
        fields.site_resources = "Use the east crusher.\nDump spoil at the north pit.";
        auto& offer = session.offers.at(12);
        resolve_requirements(offer, 12, fields);
        render_pending_rows(site, {}, &job_controls);
        assert(job_controls.find("Page 1 of 2") != std::string::npos &&
               job_controls.find("Site resources") == std::string::npos);
        jobs_selection.page = 1;
        render_pending_rows(site, {}, &job_controls);
        assert(job_controls.find("Site resources") != std::string::npos &&
               job_controls.find("Use the east crusher.") != std::string::npos &&
               job_controls.find("Dump spoil at the north pit.") != std::string::npos &&
               job_controls.find("Accept") != std::string::npos && job_controls.find("Reject") != std::string::npos);
        for (int i = 0; i < 45; ++i) offer.site_resources += "\nResource-" + std::to_string(i) + "!";
        std::string notes;
        for (size_t i = 1; i < 20; ++i) {
            jobs_selection.page = i;
            assert(render_pending_rows(site, {}, &job_controls) <= 320);
            if (jobs_selection.page != i) break;
            notes += job_controls;
        }
        for (int i = 0; i < 45; ++i) assert(notes.find("Resource-" + std::to_string(i) + "!") != std::string::npos);
        offer.site_resources.clear();
        fields.site_resources = "  \r\n\t ";
        resolve_requirements(offer, 12, fields);
        assert(offer.site_resources.empty());
        jobs_selection.page = 0;
    }
    for (int i = 0; i < 45; ++i) session.objective_previews.lines[12].push_back({"Objective-" + std::to_string(i) + "!", {}});
    std::string pages;
    for (size_t i = 0; i < 20; ++i) {
        jobs_selection.page = i;
        const float used = render_pending_rows(site, {}, &job_controls);
        assert(used <= 320 && job_controls.find("Accept") != std::string::npos &&
               job_controls.find("Reject") != std::string::npos && job_controls.find("Page ") != std::string::npos &&
               job_controls.find("Foundations") != std::string::npos);
        if (jobs_selection.page != i) break;
        pages += job_controls;
    }
    for (int i = 0; i < 45; ++i) assert(pages.find("Objective-" + std::to_string(i) + "!") != std::string::npos);
    jobs_selection.page = 0;
    const auto page_height = render_pending_rows(site);
    click(28.f, 18.f + page_height - 16.f);
    assert(jobs_selection.page > 0 && jobs_selection.offer == 12);
    click(28.f, 28.f);
    assert(jobs_selection.offer == 10 && jobs_selection.page == 0);
    session.objective_previews.lines[12].resize(2);
    // A disabled offer must explain why without hover. Its buttons must
    // never affect a different offer, even when the selection changes.
    session.has_paid_vehicles = true;
    auto& blocked_offer = session.offers.at(39);
    blocked_offer.can_accept = false;
    blocked_offer.equipment.push_back({"Dozer", "dozer", VehicleCategory::dozer, {}, EquipmentMatch::missing});
    jobs_selection.offer = 39;
    const float blocked_height = render_pending_rows(site, {}, &job_controls);
    assert(job_controls.find("Missing") != std::string::npos && job_controls.find("Dozer") != std::string::npos);
    enabled = true;
    click(355.f, 18.f + blocked_height - 16.f);
    assert(blocked_offer.phase == Phase::pending);
    click(430.f, 18.f + blocked_height - 16.f);
    assert(blocked_offer.phase == Phase::rejected && jobs_selection.offer == 10 && session.offers.at(10).phase == Phase::pending);
    blocked_offer = Offer{"Additional job"};
    session.saved_decisions.erase(39);
    session.has_paid_vehicles = false;
    enabled = false;
    bool hovered_disabled_button = false;
    io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
    ImGui::GetStyle().HoverFlagsForTooltipMouse = ImGuiHoveredFlags_None;
    for (int frame_index = 0; frame_index < 3; ++frame_index) {
        io.AddMousePosEvent(115.f, 110.f);
        ImGui::NewFrame();
        ImGui::SetNextWindowPos({60.f, 60.f});
        ImGui::SetNextWindowSize({230.f, 90.f});
        ImGui::Begin("Disabled Accept");
        ImGui::SetCursorScreenPos({100.f, 100.f});
        ImGui::BeginDisabled();
        assert(!ImGui::Button("Accept", {60.f, 25.f}));
        ImGui::EndDisabled();
        framework::gui::paper_item_tooltip({}, [&] {
            hovered_disabled_button = true;
            ImGui::TextUnformatted("Required equipment");
        });
        ImGui::End();
        ImGui::Render();
    }
    assert(hovered_disabled_button);
    ImGui::DestroyContext(context);
    frame_gui = {};

    session.preview_tick = 0;
    const float fraction = 0.36f;
    uint32_t fraction_bits = 0;
    std::memcpy(&fraction_bits, &fraction, sizeof fraction);
    session.objective_previews.levels.push_back({12, 1, fraction_bits, 50});
    assert(paused_level_progress(site).empty());
    enabled = true;
    assert(change_offer(site, 12, Phase::accepted) == DM_RESULT_OK);
    struct DecideDuringVisit {
        const DMMissionApi* api;
        uintptr_t site;
        int32_t seen = -1;
    } visit{missions_api, site};
    const auto reject_during_visit = [](const DMMissionOffer* offer, void* user) {
        auto& state = *static_cast<DecideDuringVisit*>(user);
        if (offer->mission_id == 10)
            assert(state.api->decide_offer(state.site, 14, DM_OFFER_REJECTED) == DM_RESULT_OK);
        if (offer->mission_id == 14) state.seen = offer->state;
    };
    assert(missions_api->visit_offers(site, reject_during_visit, &visit) == DM_RESULT_OK);
    assert(visit.seen == DM_OFFER_PENDING);
    observed.clear();
    assert(missions_api->visit_offers(site, record_offer, &observed) == DM_RESULT_OK);
    assert(observed[2].id == 14 && observed[2].state == DM_OFFER_REJECTED);
    assert(missions_api->decide_offer(site, 12, DM_OFFER_REJECTED) == DM_RESULT_ALREADY_DECIDED);
    assert(session.saved_decisions.size() == 2 && session.saved_decisions.at(12).phase == Phase::accepted &&
           session.saved_decisions.at(12).submission == Submission::required &&
           session.saved_decisions.at(14).phase == Phase::rejected);
    const auto updated_rows = pending_rows(site);
    assert(updated_rows.size() == 25 && updated_rows[0].id == 10);
    PauseJobsView decided;
    assert(decided.prepare(site, reinterpret_cast<uintptr_t>(&native_tracking), hidden_missions(site)));
    assert((decided.original_indices == std::vector<size_t>{1}));
    const auto displayed_progress = paused_level_progress(site);
    assert(displayed_progress.size() == progress.size());
    uint32_t displayed_red = 0;
    std::memcpy(&displayed_red, displayed_progress.at(1).bytes.data() + task_level_red_cells_offset,
                sizeof displayed_red);
    assert(displayed_red == 50 && progress[1][task_level_red_cells_offset] == 0);
    write_native(state.data(), gameplay_tick_offset, uint32_t{1});
    assert(paused_level_progress(site).empty());

    const std::vector<std::string> shared_purchase_state{
        "dozer", "dynamic_missions:1:a_site:10:accepted", "dynamic_missions:1:another_site:18:rejected"};
    const auto legacy = simulate_restore(shared_purchase_state);
    assert((legacy.decisions == SavedDecisions{{10, Phase::accepted}}));

    auto first_slot = shared_purchase_state;
    const SavedDecisions first_decisions{{10, Phase::accepted}, {12, Phase::rejected}};
    write_save_decisions(capture_rows(first_slot), first_decisions);
    auto fresh_slot = shared_purchase_state;
    begin_session(site);
    assert(session.saved_decisions.empty() && session.offers.empty());
    write_save_decisions(capture_rows(fresh_slot), session.saved_decisions);
    assert(simulate_restore(fresh_slot).decisions.empty());
    assert(simulate_restore(first_slot).decisions == first_decisions);

    std::promise<LoadedOffers> site_offers;
    session.loading = site_offers.get_future();
    observed.clear();
    assert(missions_api->visit_offers(site, record_offer, &observed) == DM_RESULT_LOADING);
    assert(missions_api->decide_offer(site, 10, DM_OFFER_ACCEPTED) == DM_RESULT_LOADING);
    assert(missions_api->unlock_offer(site, 12) == DM_RESULT_LOADING);
    site_offers.set_value({});
    update_offers();
    assert(missions_api->visit_offers(site, record_offer, &observed) == DM_RESULT_OK && observed.empty());

    const auto path = profile_root / L"Dirt Town" / L"test-profile" / L"sites" / L"a_site" / L"a_site.toml";
    fs::create_directories(path.parent_path());
    {
        std::ofstream map(path);
        map << "[[recipe]]\nmission = 12\ntool = 'mission_set'\nkind = 'mission'\ntitle = 'Secret foundation'\n";
    }
    const auto sidecar = offer_flags_path(path);
    // Existing scenario fixtures specify their complete contract pool. Mark
    // every other mission as an explicit regular job in the sidecar.
    const auto save_authored = [&](OfferFile rules) {
        for (const int id : {10, 12, 14})
            if (!rules.dynamic_ids.count(id)) rules.regular_ids.insert(id);
        save_offer_file(sidecar, rules);
    };
    save_authored(OfferFile{{10, 12}, {}, {12}});
    const auto filename = path.u8string();
    write_native(state.data(), site_filename_offset, reinterpret_cast<uintptr_t>(filename.data()));
    write_native(state.data(), site_filename_offset + sizeof(uintptr_t), filename.size());
    pending_tracker_installed = true;
    bool has_paid_vehicles = paid_vehicles_module() != nullptr;
    const auto load_slot = [&](SavedDecisions decisions = {}, std::optional<uint32_t> pacing_work = {},
                               std::set<int> purchased_parcels = {}, const LO_ApiV5* land = nullptr,
                               MissionIds inspection_jobs = {}, ReputationAwards reputation_awards = {},
                               ReputationLosses reputation_losses = {}, bool defaults = true) {
        begin_session(site, std::move(decisions), pacing_work, has_paid_vehicles, std::move(purchased_parcels), land,
                      std::move(inspection_jobs), std::move(reputation_awards), std::move(reputation_losses), defaults);
        assert(session.loading.valid());
        session.loading.wait();
        update_offers();
        assert(session.offers_ready);
    };
    const auto vanilla_slot = [&] { load_slot({}, {}, {}, nullptr, {}, {}, {}, false); };
    const auto release_next = [&] {
        session.remaining_pacing_work = 1;
        if (!session.last_pacing_sample) advance_offer_pacing(site, 0, 0);
        const auto previous = *session.last_pacing_sample;
        advance_offer_pacing(site, previous.tick + 1, previous.time + 1);
    };
    load_slot();
    assert((hidden_missions(site) == std::vector<uint8_t>{1, 1, 0}));
    assert(pending_on(site) == 0);
    assert(missions_api->unlock_offer(site, 10) == DM_RESULT_NOT_OFFERED);
    assert(missions_api->decide_offer(site, 10, DM_OFFER_ACCEPTED) == DM_RESULT_NOT_OFFERED);
    release_next();
    assert(pending_on(site) == 1);
    assert(pending_rows(site).size() == 1 && pending_rows(site)[0].id == 10);
    draw_level_markers(site);
    assert((drawn_level_markers == std::vector<int>{2}));
    assert(missions_api->visit_offers(site, record_offer, &observed) == DM_RESULT_OK);
    assert(observed.size() == 2 && observed[1].id == 12 && observed[1].state == DM_OFFER_LOCKED);
    assert(observed[0].id == 10 && observed[0].state == DM_OFFER_PENDING);
    assert(observed[1].title == "Secret foundation");
    assert(missions_api->decide_offer(site, 12, DM_OFFER_ACCEPTED) == DM_RESULT_LOCKED);
    assert(missions_api->decide_offer(site, 12, DM_OFFER_REJECTED) == DM_RESULT_LOCKED);
    assert(missions_api->unlock_offer(site, 14) == DM_RESULT_UNKNOWN_OFFER);
    assert(missions_api->unlock_offer(site, -1) == DM_RESULT_INVALID_ARGUMENT);
    assert(missions_api->unlock_offer(site + 8, 12) == DM_RESULT_UNAVAILABLE);
    session.preview_tick = 1;
    assert(missions_api->unlock_offer(site, 12) == DM_RESULT_OK);
    assert(!session.preview_tick && pending_on(site) == 2);
    assert(pending_rows(site).size() == 2 && pending_rows(site)[1].id == 12);
    assert((hidden_missions(site) == std::vector<uint8_t>{1, 1, 0}));
    draw_level_markers(site);
    assert((drawn_level_markers == std::vector<int>{2}));

    std::vector<std::string> unlocked_slot;
    write_save_decisions(capture_rows(unlocked_slot), session.saved_decisions);
    assert((simulate_restore(unlocked_slot).decisions == SavedDecisions{{10, Phase::pending}, {12, Phase::pending}}));
    load_slot();
    release_next();
    assert(session.offers.at(12).phase == Phase::locked && pending_on(site) == 1);
    load_slot(simulate_restore(unlocked_slot).decisions);
    assert(session.offers.at(12).phase == Phase::pending && pending_on(site) == 2);
    assert(missions_api->decide_offer(site, 12, DM_OFFER_ACCEPTED) == DM_RESULT_OK);
    assert(missions_api->unlock_offer(site, 12) == DM_RESULT_OK);
    assert(session.offers.at(12).phase == Phase::accepted && pending_on(site) == 1);
    draw_level_markers(site);
    assert((drawn_level_markers == std::vector<int>{1, 1, 2}));

    payout_tracking_installed = true;
    const auto credit = reinterpret_cast<void*>(&fake_native_credit);
    write_native(state.data(), mission_balance_offset, 1000.0);
    credit_task(site, 1, credit);
    observed.clear();
    assert(missions_api->visit_offers(site, record_offer, &observed) == DM_RESULT_OK);
    assert(observed[1].actual_payout == DM_PAYOUT_UNAVAILABLE); // Accepted in a build without payout records.

    load_slot(simulate_restore(unlocked_slot).decisions);
    assert(missions_api->decide_offer(site, 12, DM_OFFER_ACCEPTED) == DM_RESULT_OK);
    observed.clear();
    assert(missions_api->visit_offers(site, record_offer, &observed) == DM_RESULT_OK);
    assert(observed[1].actual_payout == 0.0);
    credit_task(site, 0, credit);
    credit_task(site, 1, credit);
    write_native(state.data(), mission_balance_offset, 2000.0); // Unrelated account activity.
    credit_task(site, 2, credit);
    credit_task(site, 3, credit);
    double native_balance = 0;
    assert(read_game(site + mission_balance_offset, native_balance) && native_balance == 2025.50);
    observed.clear();
    assert(missions_api->visit_offers(site, record_offer, &observed) == DM_RESULT_OK);
    assert(observed[0].actual_payout == DM_PAYOUT_UNAVAILABLE);
    assert(observed[1].state == DM_OFFER_ACCEPTED && observed[1].actual_payout == 42.75);
    assert(submit_job(site, 12).result == LO_OK);
    assert(missions_api->visit_offers(site, record_offer, &observed) == DM_RESULT_OK);
    assert(observed.back().id == 12 && observed.back().state == DM_OFFER_COMPLETED && observed.back().actual_payout == 42.75);

    std::vector<std::string> paid_slot;
    write_save_decisions(capture_rows(paid_slot), session.saved_decisions);
    load_slot(simulate_restore(paid_slot).decisions);
    observed.clear();
    assert(missions_api->visit_offers(site, record_offer, &observed) == DM_RESULT_OK);
    assert(observed[1].actual_payout == 42.75);
    load_slot();
    assert(session.saved_decisions.empty());

    const PVOwnershipApi market_api{PV_OWNERSHIP_API_V1, sizeof(PVOwnershipApi), nullptr, nullptr, &visit_test_market};
    has_paid_vehicles = true;
    RequirementOverrides equipment;
    equipment.vehicle_categories = VehicleRequirements{
        {VehicleCategory::dozer, VehicleSizeRange{4.0, 4.2}},
        {VehicleCategory::carrier, VehicleSizeRange{}}};
    save_authored(OfferFile{{10, 12}, {{10, equipment}}, {12}});
    load_slot();
    assert(session.offers.at(10).phase == Phase::waiting_for_equipment && pending_on(site) == 0);
    assert(missions_api->unlock_offer(site, 10) == DM_RESULT_EQUIPMENT_REQUIRED);
    observed.clear();
    assert(missions_api->visit_offers(site, record_offer, &observed) == DM_RESULT_OK);
    assert(observed[0].state == DM_OFFER_WAITING_FOR_EQUIPMENT);
    assert((hidden_missions(site) == std::vector<uint8_t>{1, 1, 0}));

    test_market = {{"dozer", "dozer", 100000, 0, 0, 1}, {"truck", "carrier", 28000, 0, 0, 1}};
    refresh_equipment_offers(site, &market_api);
    assert(pending_on(site) == 0);
    test_market[1].affordable = 1;
    refresh_equipment_offers(site, &market_api);
    assert(session.offers.at(10).phase == Phase::queued && pending_on(site) == 0);
    test_market[1].affordable = 0;
    refresh_equipment_offers(site, &market_api);
    assert(session.offers.at(10).phase == Phase::waiting_for_equipment);
    test_market[1].affordable = 1;
    refresh_equipment_offers(site, &market_api);
    release_next();
    assert(pending_on(site) == 1 && pending_rows(site)[0].blocked_reason);
    assert(change_offer(site, 10, Phase::accepted, &market_api) == DM_RESULT_EQUIPMENT_REQUIRED);

    const auto save_with_pending = session.saved_decisions;
    load_slot(save_with_pending);
    assert(pending_on(site) == 1);
    test_market[0].owned = 1;
    test_market[1].affordable = 0;
    assert(change_offer(site, 10, Phase::accepted, &market_api) == DM_RESULT_EQUIPMENT_REQUIRED);
    const auto requirements = pending_rows(site)[0].equipment;
    assert(requirements.size() == 2);
    assert(requirements[0].label == "Dozer — Blade width (m): 4 to 4.2" &&
           requirements[0].match == EquipmentMatch::owned);
    assert(requirements[1].label == "Carrier" && requirements[1].match == EquipmentMatch::missing);
    refresh_equipment_offers(site, nullptr);
    const auto unavailable = pending_rows(site)[0];
    assert(std::string_view(unavailable.blocked_reason).find("ownership could not be checked") != std::string_view::npos);
    assert(unavailable.equipment[0].match == EquipmentMatch::unverified);
    test_market[1].owned = 1;
    refresh_equipment_offers(site, &market_api);
    assert(!pending_rows(site)[0].blocked_reason);
    assert(change_offer(site, 10, Phase::accepted, &market_api) == DM_RESULT_OK);

    load_slot();
    test_market[1].owned = 0;
    refresh_equipment_offers(site, &market_api);
    release_next();
    assert(pending_on(site) == 1 && pending_rows(site)[0].blocked_reason);
    assert(change_offer(site, 10, Phase::rejected, &market_api) == DM_RESULT_OK);
    test_market[0].owned = 0;
    equipment.vehicle_categories = VehicleRequirements{{VehicleCategory::dozer, VehicleSizeRange{1.0, 2.0}}};
    save_authored(OfferFile{{10}, {{10, equipment}}, {}});
    load_slot();
    test_market[0].affordable = 1;
    refresh_equipment_offers(site, &market_api);
    assert(pending_on(site) == 0);

    save_authored(OfferFile{{10, 12}, {{10, equipment}}, {}});
    load_slot();
    refresh_equipment_offers(site, nullptr);
    assert(session.offers.at(10).phase == Phase::waiting_for_equipment);
    assert(session.offers.at(12).phase == Phase::queued);
    release_next();
    assert(pending_on(site) == 1 && pending_rows(site)[0].id == 12);
    assert(missions_api->decide_offer(site, 12, DM_OFFER_ACCEPTED) == DM_RESULT_OK);

    // Ten eligible jobs, no active work, and no decisions for five minutes.
    std::set<int> first_offers;
    std::fill(completed.begin(), completed.end(), uint8_t{1});
    for (uint32_t seed = 0; seed < 12; ++seed) {
        offer_random().seed(seed);
        session = {};
        session.site = site;
        session.offers_ready = true;
        for (int id = 20; id < 30; ++id) session.offers[id].phase = Phase::queued;
        std::vector<uint32_t> arrivals;
        for (uint32_t elapsed = 0; elapsed <= 300 * milliseconds_per_second; elapsed += 500) {
            advance_offer_pacing(site, elapsed / 500, elapsed);
            if (pending_count() > arrivals.size()) arrivals.push_back(elapsed);
            if (pending_count() == 1) first_offers.insert(session.saved_decisions.begin()->first);
        }
        assert(arrivals.size() == 3 && arrivals.front() >= 36 * milliseconds_per_second);
        assert(arrivals[1] - arrivals[0] >= 84 * milliseconds_per_second);
        assert(arrivals[2] - arrivals[1] >= 84 * milliseconds_per_second);
    }
    assert(first_offers.size() > 1);

    // Three pending slows the draw even while idle. Rejecting one speeds it
    // up. An unfinished native job uses normal pace until it completes.
    auto [tick, time] = *session.last_pacing_sample;
    auto remaining = *session.remaining_pacing_work;
    advance_offer_pacing(site, tick, time += 500);
    assert(session.remaining_pacing_work == remaining); // Paused.
    advance_offer_pacing(site, ++tick, time += 500);
    assert(session.remaining_pacing_work == (remaining -= 1000));
    assert(change_offer(site, session.saved_decisions.begin()->first, Phase::rejected) == DM_RESULT_OK);
    advance_offer_pacing(site, ++tick, time += 500);
    assert(session.remaining_pacing_work == (remaining -= 2500));
    completed[0] = 0;
    advance_offer_pacing(site, ++tick, time += 500);
    assert(session.remaining_pacing_work == (remaining -= 2000));
    completed[0] = 1;
    advance_offer_pacing(site, ++tick, time += 500);
    assert(session.remaining_pacing_work == (remaining -= 2500));

    // Save the countdown alongside decisions and restore at a new tick origin.
    std::vector<std::string> paced_save;
    write_save_decisions(capture_rows(paced_save), {{10, Phase::pending}}, remaining);
    const auto paced_state = simulate_restore(paced_save);
    assert((paced_state.decisions == SavedDecisions{{10, Phase::pending}}));
    assert(paced_state.pacing_work == remaining);
    save_authored(OfferFile{{10, 12}, {}, {}});
    load_slot(paced_state.decisions, paced_state.pacing_work);
    assert(pending_on(site) == 1 && session.offers.at(12).phase == Phase::queued);
    assert(!session.debug_fast_offers);
    advance_offer_pacing(site, 60000, 500000);
    assert(session.remaining_pacing_work == remaining);
    advance_offer_pacing(site, 60030, 500500);
    assert(session.remaining_pacing_work == remaining - 2500);
    load_slot();
    assert(pending_on(site) == 0 && !session.remaining_pacing_work);

    // Debug pace uses the same available time and saved work, with a 10x rate.
    OfferFile fast_map{{10, 12}};
    fast_map.debug_fast_offers = true;
    fast_map.requirements[12].vehicle_categories = VehicleRequirements{};
    save_authored(fast_map);
    load_slot({{10, Phase::pending}}, 25001u);
    assert(session.debug_fast_offers && pending_on(site) == 1);
    advance_offer_pacing(site, 60000, 500000);
    advance_offer_pacing(site, 60000, 500500); // Paused.
    assert(session.remaining_pacing_work == 25001u);
    advance_offer_pacing(site, 60030, 501000);
    assert(session.remaining_pacing_work == 1u && pending_on(site) == 1);
    advance_offer_pacing(site, 60031, 501001);
    assert(pending_on(site) == 2);

    session = {};
    session.site = site;
    session.has_paid_vehicles = true;
    session.offers_ready = true;
    completed[0] = 0;
    session.offers[10] = Offer{"Mission delivery"};
    session.offers[10].vehicle = MissionVehicle{"dozer", {}, true, true, 48.f, 88.f, 90.f};
    assert(change_offer(site, 10, Phase::accepted) == DM_RESULT_VEHICLE_UNAVAILABLE);
    assert(session.offers[10].phase == Phase::pending);

    static int deliveries = 0, grants = 0, clears = 0;
    const PVPlacedVehicleApi placed{PV_PLACED_VEHICLE_API_V1, sizeof(PVPlacedVehicleApi),
        [](uintptr_t) -> int32_t { return 1; },
        [](uintptr_t, const char*, const char*, int32_t, float, float, float) -> int32_t {
            return PV_PLACED_VEHICLE_OK;
        },
        [](uintptr_t, const char* model, const char* name, float x, float z, float yaw) -> int32_t {
            assert(std::string_view(model) == "dozer" && std::string_view(name) == "dm_10");
            assert(x == 48.f && z == 88.f && yaw == 90.f);
            ++deliveries;
            return deliveries == 1 ? PV_PLACED_VEHICLE_REFUSED : PV_PLACED_VEHICLE_OK;
        },
        [](uintptr_t, const char* model, const char* name, int32_t rule) -> int32_t {
            assert(std::string_view(model) == "dozer" &&
                   (std::string_view(name) == "dm_10" || std::string_view(name) == "yard_dozer"));
            if (rule == PV_VEHICLE_ACCESS_FORCE_ALLOW) ++grants;
            else {
                assert(rule == PV_VEHICLE_ACCESS_FOLLOW_OWNERSHIP);
                ++clears;
            }
            return PV_PLACED_VEHICLE_OK;
        }};
    assert(change_offer(site, 10, Phase::accepted, nullptr, &placed) == DM_RESULT_OK);
    assert(hidden_missions(site)[0]);
    update_mission_vehicles(site, 10, &placed, 1000);
    assert(deliveries == 1 && session.saved_decisions.at(10).vehicle_action == VehicleAction::pending);

    const auto roundtrip = [&] {
        std::vector<std::string> data;
        write_save_decisions(capture_rows(data), session.saved_decisions);
        return simulate_restore(data).decisions;
    };
    session.saved_decisions = roundtrip();
    assert(session.saved_decisions.at(10).vehicle_action == VehicleAction::pending);
    for (uint32_t i = 1; i < 100; ++i) update_mission_vehicles(site, 10 + i, &placed, 1000 + 50 * i);
    assert(deliveries == 1 && hidden_missions(site)[0]);
    {
        auto* jobs_context = ImGui::CreateContext();
        auto& jobs_io = ImGui::GetIO();
        jobs_io.IniFilename = nullptr;
        jobs_io.DisplaySize = {1024.f, 768.f};
        jobs_io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
        frame_gui.context = jobs_context;
        frame_gui.font_regular = jobs_io.Fonts->AddFontDefault();
        frame_gui.scale = 1.f;
        render_pending_rows(site, active_job_rows(site), &job_controls);
        assert(job_controls.find("Waiting for vehicle delivery") != std::string::npos &&
               job_controls.find("Retry") != std::string::npos && job_controls.find("Cancel job") != std::string::npos &&
               job_controls.find("Submit job") == std::string::npos);
        ImGui::DestroyContext(jobs_context);
        frame_gui = {};
    }
    update_mission_vehicles(site, 110, &placed, 6000);
    assert(session.delivery_retries.empty() && !retry_delivery(site, 10));
    assert(end_contract(site, 10, true) == DM_RESULT_NOT_ACTIVE && session.offers.at(10).phase == Phase::accepted);
    assert(deliveries == 2 && grants == 1 && !hidden_missions(site)[0]);
    assert(session.saved_decisions.at(10).vehicle_action == VehicleAction::ready);
    update_mission_vehicles(site, 12, &placed);
    assert(deliveries == 2 && grants == 1);

    // Paid Vehicles clears access overrides on reload, so an active mission restores its loan.
    session.saved_decisions = roundtrip();
    session.vehicle_loans.clear();
    update_mission_vehicles(site, 13, &placed);
    assert(deliveries == 2 && grants == 2);
    completed[0] = 1;
    update_mission_vehicles(site, 14, &placed);
    assert(clears == 0 && session.vehicle_loans.size() == 1);
    assert(submit_job(site, 10).result == LO_OK);
    update_mission_vehicles(site, 14, &placed);
    assert(clears == 1 && session.vehicle_loans.empty());

    completed[1] = 0;
    session.offers[12] = Offer{"Borrow a placed dozer"};
    session.offers[12].vehicle = MissionVehicle{"dozer", "yard_dozer", false, true};
    session.offers[12].equipment.push_back({"dozer", "dozer"});
    test_market = {{"dozer", "dozer", 100, 0, 0, 1}};
    const PVOwnershipApi loan_market{PV_OWNERSHIP_API_V1, sizeof(PVOwnershipApi), nullptr, nullptr, &visit_test_market};
    assert(change_offer(site, 12, Phase::accepted, &loan_market, &placed) == DM_RESULT_OK);
    assert(session.offers[12].equipment[0].match == EquipmentMatch::supplied);
    assert(hidden_missions(site)[1]);
    update_mission_vehicles(site, 15, &placed);
    assert(deliveries == 2 && grants == 3 && !hidden_missions(site)[1]);

    // A successful spawn followed by a refused loan retries only the loan.
    {
        session = {};
        session.site = site;
        session.has_paid_vehicles = session.offers_ready = true;
        completed[0] = 0;
        session.offers[10] = Offer{"Delivery cancellation"};
        session.offers[10].vehicle = MissionVehicle{"dozer", {}, true, true, 48.f, 88.f, 90.f};
        session.reputation_enabled = true;
        session.reputation_points = 5;
        session.reputation_penalties.abandon = 3;
        session.cash_penalties[10] = {425, 200};
        write_native(state.data(), mission_balance_offset, 1000.0);
        static int spawns = 0, attempts = 0;
        auto refused = placed;
        refused.spawn = [](uintptr_t, const char*, const char*, float, float, float) -> int32_t {
            ++spawns;
            return PV_PLACED_VEHICLE_OK;
        };
        refused.set_access = [](uintptr_t, const char*, const char*, int32_t) -> int32_t {
            ++attempts;
            return PV_PLACED_VEHICLE_REFUSED;
        };
        assert(change_offer(site, 10, Phase::accepted, nullptr, &refused) == DM_RESULT_OK);
        auto offline = refused;
        offline.available = [](uintptr_t) -> int32_t { return 0; };
        update_mission_vehicles(site, 20, &offline, 1000);
        assert(spawns == 0 && attempts == 0);
        assert(retry_delivery(site, 10));
        update_mission_vehicles(site, 21, &refused, 1001);
        assert(retry_delivery(site, 10));
        update_mission_vehicles(site, 21, &refused, 1002);
        assert(spawns == 1 && attempts == 1);
        update_mission_vehicles(site, 22, &refused, 1003);
        assert(spawns == 1 && attempts == 2 && hidden_missions(site)[0]);
        assert(end_contract(site, 10, true) == DM_RESULT_OK);
        assert(read_game(site + mission_balance_offset, native_balance) && native_balance == 1000.0);
        assert(session.reputation_points == 5 && session.reputation_losses.empty());
        assert(roundtrip().at(10).phase == Phase::abandoned && session.delivery_retries.empty());
        update_mission_vehicles(site, 23, &refused, 10000);
        assert(spawns == 1 && attempts == 2 && !retry_delivery(site, 10));
    }

    // A regular mission opens the chain. Only an accepted and completed
    // dynamic mission can open the following link.
    OfferFile sequence{{12, 14}, {}, {12, 14}, {}, {{10, 12}, {12, 14}}};
    sequence.requirements[12].vehicle_categories = VehicleRequirements{};
    sequence.requirements[14].vehicle_categories = VehicleRequirements{};
    save_authored(sequence);
    std::fill(completed.begin(), completed.end(), uint8_t{0});
    load_slot();
    grant_completion_unlocks(site);
    assert(session.offers.at(12).phase == Phase::locked && session.offers.at(14).phase == Phase::locked);
    completed[0] = 1;
    grant_completion_unlocks(site);
    assert(session.offers.at(12).phase == Phase::pending && session.offers.at(14).phase == Phase::locked);
    const auto first_reward_save = roundtrip();
    assert(missions_api->decide_offer(site, 12, DM_OFFER_REJECTED) == DM_RESULT_OK);
    grant_completion_unlocks(site);
    assert(session.offers.at(12).phase == Phase::rejected && session.offers.at(14).phase == Phase::locked);
    load_slot(first_reward_save);
    assert(missions_api->decide_offer(site, 12, DM_OFFER_ACCEPTED) == DM_RESULT_OK);
    grant_completion_unlocks(site);
    assert(session.offers.at(14).phase == Phase::locked);
    const auto before_second_reward = roundtrip();
    completed[1] = 1;
    grant_completion_unlocks(site);
    assert(session.offers.at(14).phase == Phase::locked);
    assert(submit_job(site, 12).result == LO_OK);
    assert(session.offers.at(14).phase == Phase::pending);
    const auto entire_sequence = roundtrip();
    load_slot(entire_sequence);
    grant_completion_unlocks(site);
    assert(session.offers.at(12).phase == Phase::accepted && session.offers.at(14).phase == Phase::pending);
    assert(session.saved_decisions == entire_sequence);
    load_slot(before_second_reward);
    grant_completion_unlocks(site);
    assert(session.offers.at(14).phase == Phase::locked && needs_submission(12));
    assert(submit_job(site, 12).result == LO_OK);
    assert(session.saved_decisions == entire_sequence);
    std::fill(completed.begin(), completed.end(), uint8_t{0});
    load_slot();
    grant_completion_unlocks(site);
    assert(session.offers.at(12).phase == Phase::locked && session.offers.at(14).phase == Phase::locked);
    assert(missions_api->unlock_offer(site, 14) == DM_RESULT_OK);
    assert(session.offers.at(12).phase == Phase::locked && session.offers.at(14).phase == Phase::pending);

    sequence.scheduled_unlock_ids = {12};
    save_authored(sequence);
    load_slot();
    completed[0] = 1;
    grant_completion_unlocks(site);
    assert(missions_api->unlock_offer(site, 14) == DM_RESULT_OK);
    assert(session.offers.at(12).phase == Phase::queued && session.offers.at(14).phase == Phase::pending);

    sequence.scheduled_unlock_ids = {12, 14};
    sequence.requirements[14].required_vehicles = VehicleIds{"dozer"};
    save_authored(sequence);
    load_slot();
    constexpr uint32_t remaining_delay = 12000;
    session.remaining_pacing_work = remaining_delay;
    completed[0] = 1;
    grant_completion_unlocks(site);
    assert(missions_api->unlock_offer(site, 14) == DM_RESULT_OK);
    assert(missions_api->unlock_offer(site, 14) == DM_RESULT_OK);
    assert(session.offers.at(12).phase == Phase::queued && session.offers.at(14).phase == Phase::waiting_for_equipment);
    assert(missions_api->decide_offer(site, 12, DM_OFFER_ACCEPTED) == DM_RESULT_NOT_OFFERED);
    assert(missions_api->decide_offer(site, 14, DM_OFFER_ACCEPTED) == DM_RESULT_EQUIPMENT_REQUIRED);
    assert(pending_on(site) == 0 && session.remaining_pacing_work == remaining_delay);
    std::vector<std::string> scheduled_slot;
    write_save_decisions(capture_rows(scheduled_slot), session.saved_decisions,
                         session.remaining_pacing_work);
    const auto scheduled_state = simulate_restore(scheduled_slot);
    assert((scheduled_state.decisions == SavedDecisions{{12, Phase::queued}, {14, Phase::queued}}));
    load_slot(scheduled_state.decisions, scheduled_state.pacing_work);
    assert(session.offers.at(12).phase == Phase::queued && session.offers.at(14).phase == Phase::waiting_for_equipment);
    assert(missions_api->unlock_offer(site, 12) == DM_RESULT_OK);
    assert(pending_on(site) == 0 && session.remaining_pacing_work == remaining_delay);
    test_market = {{"dozer", "dozer", 100, 0, 1, 1}};
    refresh_equipment_offers(site, &loan_market);
    assert(session.offers.at(14).phase == Phase::queued);
    observed.clear();
    assert(missions_api->visit_offers(site, record_offer, &observed) == DM_RESULT_OK);
    assert(observed.size() == 2 && observed[0].state == DM_OFFER_QUEUED && observed[1].state == DM_OFFER_QUEUED);
    release_next();
    assert(pending_on(site) == 1);
    const auto sample = *session.last_pacing_sample;
    advance_offer_pacing(site, sample.tick + 1, sample.time + 500);
    assert(pending_on(site) == 1);
    release_next();
    assert(pending_on(site) == 2);

    // A regular follow-up stays hidden until its prerequisite finishes, and
    // a contract can depend on both earlier regular missions.
    OfferFile sequential{{14}};
    sequential.prerequisites = {{12, {10}}, {14, {10, 12}}};
    sequential.requirements[14].vehicle_categories = VehicleRequirements{};
    save_authored(sequential);
    std::fill(completed.begin(), completed.end(), uint8_t{0});
    load_slot();
    assert(hidden_missions(site) == std::vector<uint8_t>({0, 1, 1}));
    assert(session.locked_regular == MissionIds({12}) && session.offers.at(14).phase == Phase::locked);
    assert(missions_api->unlock_offer(site, 12) == DM_RESULT_LOCKED);
    assert(missions_api->unlock_offer(site, 14) == DM_RESULT_LOCKED);
    completed[0] = 1;
    grant_completion_unlocks(site);
    assert(hidden_missions(site) == std::vector<uint8_t>({0, 0, 1}));
    assert(has_active_job(site) && session.saved_decisions.at(12).phase == Phase::unlocked_regular);
    load_slot(roundtrip());
    assert(hidden_missions(site) == std::vector<uint8_t>({0, 0, 1}));
    completed[1] = 1;
    grant_completion_unlocks(site);
    assert(session.offers.at(14).phase == Phase::queued && pending_on(site) == 0);
    assert(hidden_missions(site) == std::vector<uint8_t>({0, 0, 1}));
    release_next();
    assert(session.offers.at(14).phase == Phase::pending);

    // Adding a second completion reward from the same source keeps both links.
    OfferFile branching{{14}};
    branching.requirements[14].vehicle_categories = VehicleRequirements{};
    assert(set_mission_prerequisite(branching, 12, 10, true));
    assert(set_mission_prerequisite(branching, 14, 10, true));
    save_authored(branching);
    assert((load_offer_file(sidecar).prerequisites == MissionPrerequisites{{12, {10}}, {14, {10}}}));
    std::fill(completed.begin(), completed.end(), uint8_t{0});
    load_slot();
    assert(hidden_missions(site) == std::vector<uint8_t>({0, 1, 1}));
    completed[0] = 1;
    grant_completion_unlocks(site);
    assert(hidden_missions(site) == std::vector<uint8_t>({0, 0, 1}));
    assert(session.offers.at(14).phase == Phase::queued && pending_on(site) == 0);
    const auto branching_save = roundtrip();
    assert((branching_save == SavedDecisions{{12, Phase::unlocked_regular}, {14, Phase::queued}}));
    load_slot(branching_save);
    assert(hidden_missions(site) == std::vector<uint8_t>({0, 0, 1}));
    release_next();
    assert(session.offers.at(14).phase == Phase::pending);

    // A map can use sequential missions without a contract pool.
    sequential.dynamic_ids.clear();
    sequential.prerequisites = {{14, {10, 12}}};
    save_authored(sequential);
    std::fill(completed.begin(), completed.end(), uint8_t{0});
    load_slot();
    assert(session.offers.empty() && has_visibility_rules());
    assert(hidden_missions(site) == std::vector<uint8_t>({0, 0, 1}));
    completed[1] = 1;
    grant_completion_unlocks(site);
    assert(session.locked_regular.count(14));
    completed[0] = 1;
    grant_completion_unlocks(site);
    assert(hidden_missions(site) == std::vector<uint8_t>({0, 0, 0}) && !has_visibility_rules());

    // Older maps with two independent completion rewards retain either-source unlocks.
    OfferFile legacy_alternatives{{14}, {}, {14}, {}, {{10, 14}, {12, 14}}};
    save_authored(legacy_alternatives);
    std::fill(completed.begin(), completed.end(), uint8_t{0});
    load_slot();
    completed[1] = 1;
    grant_completion_unlocks(site);
    assert(session.offers.at(14).phase == Phase::pending);

    // Paid Vehicles is a player option even when the author configured equipment and loans.
    has_paid_vehicles = false;
    OfferFile standalone{{10, 12, 14}};
    standalone.requirements[10].required_vehicles = VehicleIds{"dozer"};
    standalone.requirements[12].required_vehicles = VehicleIds{"dozer"};
    standalone.requirements[14].required_vehicles = VehicleIds{"dozer"};
    standalone.vehicles[10] = MissionVehicle{"dozer", {}, true, true, 48.f, 88.f, 90.f};
    standalone.vehicles[12] = MissionVehicle{"dozer", "yard_dozer", false, true};
    standalone.api_unlock_ids = {14};
    standalone.scheduled_unlock_ids = {14};
    save_authored(standalone);
    std::fill(completed.begin(), completed.end(), uint8_t{0});
    load_slot();
    assert(session.offers.at(10).phase == Phase::queued && session.offers.at(12).phase == Phase::queued);
    assert(session.offers.at(14).phase == Phase::locked);
    assert(missions_api->unlock_offer(site, 14) == DM_RESULT_OK && session.offers.at(14).phase == Phase::queued);
    release_next();
    release_next();
    release_next();
    const auto standalone_rows = pending_rows(site);
    assert(standalone_rows.size() == 3);
    for (const auto& row : standalone_rows) {
        assert(!row.blocked_reason && row.equipment.empty());
        assert(missions_api->decide_offer(site, row.id, DM_OFFER_ACCEPTED) == DM_RESULT_OK);
    }
    assert((hidden_missions(site) == std::vector<uint8_t>{0, 0, 0}));
    assert(session.saved_decisions.at(10).vehicle_action == VehicleAction::skipped &&
           session.saved_decisions.at(12).vehicle_action == VehicleAction::skipped);
    const auto without_paid_vehicles = roundtrip();
    has_paid_vehicles = true;
    load_slot(without_paid_vehicles);
    update_mission_vehicles(site, 16, &placed);
    assert(deliveries == 2 && grants == 3);

    has_paid_vehicles = false;
    SavedDecision old_delivery{Phase::accepted};
    old_delivery.vehicle_action = VehicleAction::pending;
    load_slot({{10, old_delivery}, {12, Phase::pending}});
    assert(!hidden_missions(site)[0] && session.saved_decisions.at(10).vehicle_action == VehicleAction::skipped);
    assert(!pending_rows(site)[0].blocked_reason);
    assert(missions_api->decide_offer(site, 12, DM_OFFER_ACCEPTED) == DM_RESULT_OK);

    OfferFile land_map{{10, 12}};
    land_map.requirements[10].vehicle_categories = VehicleRequirements{};
    land_map.requirements[12].vehicle_categories = VehicleRequirements{};
    land_map.vehicles[10] = standalone.vehicles.at(10);
    save_authored(land_map);
    std::fill(completed.begin(), completed.end(), uint8_t{0});
    write_native(state.data(), jobs_enabled_offset, uint8_t{1});
    const auto area_at = [&](size_t task, TaskKind kind, float x, float z, float radius, float width, float depth) {
        auto& data = tasks[task].bytes;
        write_native(data.data(), 0, static_cast<int>(kind));
        write_native(data.data(), task_center_x_offset, x);
        write_native(data.data(), task_center_z_offset, z);
        write_native(data.data(), task_radius_offset, radius);
        write_native(data.data(), task_size_x_offset, width);
        write_native(data.data(), task_size_z_offset, depth);
    };
    area_at(0, TaskKind::level, 10.f, 20.f, 0.f, 8.f, 4.f);
    write_native(tasks[0].bytes.data(), task_yaw_offset, 35.f);
    area_at(1, TaskKind::fill, 25.f, 20.f, 0.f, 10.f, 6.f);
    area_at(2, TaskKind::sold, 99.f, 99.f, 0.f, 10.f, 10.f); // No authored work area.
    area_at(3, TaskKind::reach, 40.f, 40.f, 5.f, 0.f, 0.f); // Native regular job.
    load_slot({{10, Phase::pending}, {12, Phase::pending}});
    LO_ApiV5 land_api{};
    land_api.replace_work_access = replace_test_work;
    update_mission_land(site, &land_api, true);
    assert(parcel_work.size() == 1 && parcel_work[0].shape == LO_WORK_CIRCLE && parcel_work[0].width == 5.f);
    update_mission_land(site, nullptr, true);
    assert(missions_api->decide_offer(site, 10, DM_OFFER_ACCEPTED) == DM_RESULT_OK);
    assert(missions_api->decide_offer(site, 12, DM_OFFER_ACCEPTED) == DM_RESULT_OK);
    update_mission_land(site, &land_api, true);
    assert(parcel_work.size() == 3 && parcel_work[0].shape == LO_WORK_RECTANGLE &&
           parcel_work[0].yaw_degrees == 35.f && parcel_work[1].center.x == 25.f);
    completed[0] = 1;
    assert(submit_job(site, 10).result == LO_OK);
    update_mission_land(site, &land_api, true);
    assert(parcel_work.size() == 2 && parcel_work[0].center.x == 25.f);
    update_mission_land(site, &land_api, false);
    assert(parcel_work.empty());
    load_slot(roundtrip());
    update_mission_land(site, &land_api, true);
    assert(parcel_work.size() == 2 && parcel_work[0].center.x == 25.f);
    const std::string target = "yard_dozer";
    session.authored_machines.emplace(target, LO_Point{54.0, 11.0});
    write_native(tasks[3].bytes.data(), 0, static_cast<int>(TaskKind::find));
    write_native(tasks[3].bytes.data(), task_machine_name_offset, target.data());
    write_native(tasks[3].bytes.data(), task_machine_name_offset + sizeof(uintptr_t), target.size());
    update_mission_land(site, &land_api, true);
    assert(parcel_work.size() == 2 && parcel_work[1].width == 0 && parcel_work[1].center.x == 54.0);
    completed[1] = 1;
    completed[2] = 1;
    assert(submit_job(site, 12).result == LO_OK);
    update_mission_land(site, &land_api, true);
    assert(parcel_work.empty());

    land_map.prerequisites = {{14, {10, 12}}};
    save_authored(land_map);
    completed[1] = completed[2] = 0;
    load_slot({{10, Phase::accepted}, {12, Phase::accepted}});
    grant_completion_unlocks(site);
    update_mission_land(site, &land_api, true);
    assert(parcel_work.size() == 1 && parcel_work[0].center.x == 25.f);
    completed[1] = 1;
    session.authored_machines.emplace(target, LO_Point{54.0, 11.0});
    grant_completion_unlocks(site);
    update_mission_land(site, &land_api, true);
    assert(parcel_work.size() == 1 && parcel_work[0].center.x == 54.0);
    land_map.prerequisites.clear();
    completed[2] = 1;

    has_paid_vehicles = true;
    land_map.vehicles[10] = MissionVehicle{"dozer", "yard_dozer", false, true};
    land_map.unlock_rewards = {{10, 14}};
    land_map.dynamic_ids.insert(14);
    land_map.api_unlock_ids.insert(14);
    land_map.requirements[14].vehicle_categories = VehicleRequirements{};
    save_authored(land_map);
    completed[0] = 0;
    completed[1] = 1;
    load_slot({{10, Phase::accepted}, {12, Phase::accepted}});
    session.saved_decisions.at(10).actual_payout = 42.75;
    auto active = active_job_rows(site);
    assert(active.size() == 1 && active[0].id == 10);
    assert(abandonment_api->abandon_offer(site, 12) == DM_RESULT_NOT_ACTIVE);
    assert(abandonment_api->abandon_offer(site, 14) == DM_RESULT_NOT_ACTIVE);
    update_mission_vehicles(site, 60, &placed);
    assert(session.vehicle_loans.size() == 1);
    update_mission_land(site, &land_api, true);
    assert(parcel_work.size() == 1);
    double balance_before_abandon_payment = 0;
    assert(read_game(site + mission_balance_offset, balance_before_abandon_payment));
    assert(abandonment_api->abandon_offer(site, 10) == DM_RESULT_OK);
    assert(abandonment_api->abandon_offer(site, 10) == DM_RESULT_OK);
    assert(active_job_rows(site).empty() && hidden_missions(site)[0]);
    assert(missions_api->decide_offer(site, 10, DM_OFFER_ACCEPTED) == DM_RESULT_ALREADY_DECIDED);
    credit_task(site, 0, credit);
    assert(read_game(site + mission_balance_offset, native_balance) && native_balance == balance_before_abandon_payment);
    update_mission_vehicles(site, 60, &placed);
    update_mission_land(site, &land_api, true);
    assert(session.vehicle_loans.empty() && parcel_work.empty());
    completed[0] = 1; // A stale native completion cannot unlock a follow-up.
    grant_completion_unlocks(site);
    assert(session.offers.at(14).phase == Phase::locked);

    load_slot(roundtrip());
    observed.clear();
    assert(v2->visit_offers(site, record_offer, &observed) == DM_RESULT_OK);
    assert(observed[0].state == DM_OFFER_ABANDONED && observed[0].actual_payout == 42.75);
    observed.clear();
    assert(missions_api->visit_offers(site, record_offer, &observed) == DM_RESULT_OK);
    assert(observed[0].state == DM_OFFER_REJECTED && observed[0].actual_payout == DM_PAYOUT_UNAVAILABLE);
    assert(hidden_missions(site)[0] && active_job_rows(site).empty());

    OfferFile purchase_map{{14}};
    purchase_map.requirements[14].vehicle_categories = VehicleRequirements{};
    purchase_map.prerequisites = {{14, {10}}};
    purchase_map.parcel_purchase_unlocks = {{12, 3}, {14, 3}};
    save_authored(purchase_map);
    std::fill(completed.begin(), completed.end(), uint8_t{0});
    LO_ApiV5 purchase_land{};
    purchase_land.base.enumerate_map_parcels = [](const wchar_t*, const wchar_t*, LO_ParcelVisitor, void*) {
        return LO_OK;
    };
    auto& market = purchase_land.base.base.base.base;
    market.subscribe = subscribe_test_purchases;
    market.unsubscribe = unsubscribe_test_purchases;

    // Listen while the sidecar is still loading. Ignore grants, sales, and other sites.
    begin_session(site, {}, {}, has_paid_vehicles, {}, &purchase_land);
    assert(purchase_listener && session.loading.valid());
    const auto recorded_listener = purchase_listener;
    const auto recorded_user = purchase_listener_user;
    const auto publish_purchase = [&](uintptr_t event_site, LO_Action action, uint8_t owned) {
        const LO_OwnershipChange event{event_site, 3, action, owned};
        purchase_listener(&event, purchase_listener_user);
    };
    publish_purchase(site, LO_GRANT, 1);
    publish_purchase(site, LO_SELL, 0);
    publish_purchase(site + 1, LO_BUY, 1);
    publish_purchase(site, LO_BUY, 0);
    assert(session.purchased_parcels.empty());
    session.loading.wait();
    update_offers();
    assert(hidden_missions(site) == std::vector<uint8_t>({0, 1, 1}));
    assert(missions_api->unlock_offer(site, 12) == DM_RESULT_LOCKED);
    assert(missions_api->unlock_offer(site, 14) == DM_RESULT_LOCKED);
    publish_purchase(site, LO_BUY, 1);
    grant_completion_unlocks(site);
    assert(hidden_missions(site) == std::vector<uint8_t>({0, 0, 1}));
    assert(session.offers.at(14).phase == Phase::locked);
    publish_purchase(site, LO_SELL, 0);
    assert(session.purchased_parcels == std::set<int>({3}));

    std::vector<std::string> purchase_save;
    write_save_decisions(capture_rows(purchase_save), session.saved_decisions,
                         {}, session.purchased_parcels);
    purchase_save.push_back("dynamic_missions:2:parcel_purchase:0");
    purchase_save.push_back("dynamic_missions:2:parcel_purchase:3junk");
    const auto purchased = simulate_restore(purchase_save);
    assert(purchased.purchased_parcels == std::set<int>({3}));
    load_slot(purchased.decisions, {}, purchased.purchased_parcels, &purchase_land);
    completed[0] = 1;
    grant_completion_unlocks(site);
    assert(!mission_locked(12) && session.offers.at(14).phase == Phase::queued && pending_on(site) == 0);
    release_next();
    assert(session.offers.at(14).phase == Phase::pending);

    // A fresh site session cannot receive a callback left over from a previous subscription.
    load_slot({}, {}, {}, &purchase_land);
    const LO_OwnershipChange stale_purchase{site, 3, LO_BUY, 1};
    recorded_listener(&stale_purchase, recorded_user);
    grant_completion_unlocks(site);
    assert(session.purchased_parcels.empty() && mission_locked(12) && mission_locked(14));

    // Standalone play ignores the parcel rule and still requires mission completion.
    completed[0] = 0;
    load_slot({}, {}, purchased.purchased_parcels);
    assert(!purchase_listener && session.purchased_parcels == purchased.purchased_parcels);
    assert(hidden_missions(site) == std::vector<uint8_t>({0, 0, 1}));
    completed[0] = 1;
    grant_completion_unlocks(site);
    assert(session.offers.at(14).phase == Phase::queued);

    OfferFile inspection_map{{10, 14}};
    inspection_map.prerequisites = {{14, {10}}};
    inspection_map.requirements[10].vehicle_categories = VehicleRequirements{};
    inspection_map.requirements[14].vehicle_categories = VehicleRequirements{};
    inspection_map.job_penalties = {125, 4, 900};
    JobPenaltyRates defaults;
    LO_JobRepair test_repair{3, {48, 32}, {49, 33}, 2.0, 0};
    assert(price_job_penalty(&test_repair, 1, 1.0, &defaults) == 25);
    test_repair.remove_m3 = 6.0;
    assert(price_job_penalty(&test_repair, 1, 1.0, &defaults) == 250);
    const auto faster = submission_penalty_rates(defaults, {{}, 0, 2.0, {}});
    auto capped = submission_penalty_rates(defaults, {{}, 0, {}, 100.0});
    assert(faster.maximum == defaults.maximum && capped.tenfold_volume == defaults.tenfold_volume);
    assert(job_penalty_at_volume(5.0, faster) == 2500 && job_penalty_at_volume(5.0, capped) == 100);
    assert(price_job_penalty(&test_repair, 1, 1.0, &capped) == job_penalty_at_volume(5.0, capped));
    test_repair.remove_m3 = 10.0;
    assert(price_job_penalty(&test_repair, 1, 1.0, &defaults) == 2500);
    test_repair.remove_m3 = 1e12;
    assert(price_job_penalty(&test_repair, 1, 1.0, &defaults) == 100'000);
    const LO_JobRepair cut_and_fill[] = {{3, {}, {}, 1.0, 1.0}, {3, {}, {}, 2.5, 2.5}};
    assert(price_job_penalty(cut_and_fill, 2, 1.0, &defaults) == 250);
    assert(price_job_penalty(nullptr, 0, 1.0, &defaults) == 0);
    save_authored(inspection_map);
    std::fill(completed.begin(), completed.end(), uint8_t{0});
    LO_ApiV6 job_api{};
    job_api.replace_job_work = [](uintptr_t, const LO_JobArea*, uint32_t) { return LO_OK; };
    job_api.needs_job_inspection = [](uintptr_t, int32_t, uint8_t* required) {
        *required = 1;
        return LO_OK;
    };
    job_api.inspect_job = [](uintptr_t, int32_t id, LO_JobRepairVisitor visit, void* user) {
        assert(id == 10);
        const LO_JobRepair patch{3, {48, 32}, {49, 33}, 2.0, 0};
        visit(&patch, user);
        return LO_CONFLICT;
    };
    load_slot({{10, Phase::accepted}});
    sync_mission_land(site, &job_api);
    assert((session.inspection_jobs == MissionIds{10, 12}));
    assert(submit_job(site, 10).result == LO_UNAVAILABLE);
    completed[0] = completed[1] = 1;
    assert(completed_offer_ids(site)->empty() && has_active_job(site));
    grant_completion_unlocks(site);
    assert(mission_locked(14));
    const auto ready = active_job_rows(site);
    const auto awaiting_mask = hidden_missions(site, MissionView::pause);
    assert(!awaiting_mask[0] && !awaiting_mask[1]);
    assert(ready.size() == 2 && ready[0].id == 10 && ready[0].ready_to_submit && ready[0].contract &&
           ready[1].id == 12 && ready[1].ready_to_submit && !ready[1].contract);
    const auto failed = submit_job(site, 10);
    assert(failed.result == LO_CONFLICT && failed.repairs.size() == 1 && failed.repairs[0].parcel == 3);
    assert(needs_submission(10) && mission_locked(14));
    std::vector<std::string> inspection_save;
    write_save_decisions(capture_rows(inspection_save), session.saved_decisions, {}, {}, session.inspection_jobs);
    const auto awaiting = simulate_restore(inspection_save);
    load_slot(awaiting.decisions, {}, {}, nullptr, awaiting.inspection_jobs);
    assert(completed_offer_ids(site)->count(10)); // Land Ownership is optional.
    sync_mission_land(site, &job_api);
    assert(needs_submission(10) && mission_locked(14));
    LO_ApiV8 submissions{};
    submissions.submit_priced_job = [](uintptr_t, int32_t id, int64_t accepted_penalty, int64_t* penalty,
                                       LO_JobRepairVisitor visit, void* user, LO_JobPenaltyQuote price, void* pricing) {
        assert(id == 10);
        const LO_JobRepair patch{3, {48, 32}, {49, 33}, 2.0, 0};
        assert(price(nullptr, 0, 1.0, pricing) == 0);
        *penalty = price(&patch, 1, 1.0, pricing);
        if (accepted_penalty == *penalty) return LO_OK;
        visit(&patch, user);
        return LO_CONFLICT;
    };
    const auto quote = submit_job(site, 10, -1, nullptr, &submissions);
    assert(quote.result == LO_CONFLICT && quote.penalty == 125 && needs_submission(10));
    assert(submit_job(site, 10, 124, nullptr, &submissions).result == LO_CONFLICT && needs_submission(10));
    const auto paid = submit_job(site, 10, quote.penalty, nullptr, &submissions);
    assert(paid.result == LO_OK && paid.penalty == 125);
    assert(!needs_submission(10) && needs_submission(12) && completed_offer_ids(site)->count(10));
    assert(session.offers.at(14).phase == Phase::queued);
    job_api.inspect_job = [](uintptr_t, int32_t, LO_JobRepairVisitor, void*) { return LO_OK; };
    assert(submit_job(site, 12).result == LO_OK && !needs_submission(12));

    inspection_map.cash_penalties[10].violation_base = 425;
    inspection_map.reputation_enabled = true;
    inspection_map.reputation_penalties.violations = 1;
    save_authored(inspection_map);
    std::fill(completed.begin(), completed.end(), uint8_t{0});
    load_slot({{10, Phase::accepted}});
    sync_mission_land(site, &job_api);
    completed[0] = 1;
    const auto mission_quote = submit_job(site, 10, -1, nullptr, &submissions);
    assert(mission_quote.result == LO_CONFLICT && mission_quote.penalty == 425 &&
           mission_quote.reputation_penalty == 1 && needs_submission(10));
    assert(submit_job(site, 10, 125, nullptr, &submissions).result == LO_CONFLICT && needs_submission(10));
    assert(submit_job(site, 10, 425, nullptr, &submissions).result == LO_OK && !needs_submission(10));

    OfferFile instant_pad{{10, 14}};
    instant_pad.prerequisites = {{14, {10}}};
    instant_pad.requirements[10].vehicle_categories = VehicleRequirements{};
    instant_pad.requirements[14].vehicle_categories = VehicleRequirements{};
    save_authored(instant_pad);
    area_at(0, TaskKind::level, 80.6f, 99.56f, 0.f, 4.f, 4.f);
    LO_ApiV9 preview_access{};
    preview_access.job_site_mode = [](uintptr_t, LO_JobSiteMode* mode) {
        *mode = LO_JOB_SITE_READ_ONLY;
        return LO_OK;
    };
    LO_ApiV9 normal_access{};
    normal_access.job_site_mode = [](uintptr_t, LO_JobSiteMode* mode) {
        *mode = LO_JOB_SITE_TRACKED;
        return LO_OK;
    };
    normal_access.base.base.base.replace_job_work = [](uintptr_t, const LO_JobArea* work, uint32_t count) {
        registered_job_sites.clear();
        for (uint32_t index = 0; index < count; ++index) registered_job_sites.insert(work[index].mission);
        return LO_OK;
    };
    normal_access.base.base.base.needs_job_inspection = [](uintptr_t, int32_t id, uint8_t* required) {
        *required = id == 10 && registered_job_sites.count(id);
        return LO_OK;
    };
    for (const float pay : {0.f, 1000.f}) {
        std::fill(completed.begin(), completed.end(), uint8_t{0});
        write_native(tasks[0].bytes.data(), task_pay_offset, pay);
        load_slot({{10, Phase::pending}});
        session.objective_previews = preview_job_objectives(nullptr, site, {10});
        assert(pending_rows(site).front().payout == (pay == 0 ? "$0" : "$1,000"));
        assert(missions_api->decide_offer(site, 10, DM_OFFER_ACCEPTED) == DM_RESULT_OK);
        assert(!active_job_rows(site).front().ready_to_submit);
        // The first native update after resume finds the already-level pad complete.
        update_mission(site, reinterpret_cast<void*>(&finish_first_native_objective), false);
        assert(completed_offer_ids(site, true, true)->count(10) && !completed_offer_ids(site)->count(10));
        if (pay == 0) {
            auto partial = borrow_vector(completed);
            partial.count = 1;
            write_native(state.data(), completed_missions_offset, partial);
            assert(active_job_rows(site).front().ready_to_submit);
            write_native(state.data(), completed_missions_offset, borrow_vector(completed));
        }
        assert(active_job_rows(site).front().id == 10 && active_job_rows(site).front().ready_to_submit);
        assert(has_active_job(site) && mission_locked(14));
        const auto saved_ready = roundtrip();
        load_slot(saved_ready);
        assert(active_job_rows(site).front().ready_to_submit);
        auto* jobs_context = ImGui::CreateContext();
        auto& jobs_io = ImGui::GetIO();
        jobs_io.IniFilename = nullptr;
        jobs_io.DisplaySize = {1024.f, 768.f};
        jobs_io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
        frame_gui.context = jobs_context;
        frame_gui.font_regular = jobs_io.Fonts->AddFontDefault();
        frame_gui.scale = 1.f;
        std::string submission_controls;
        render_pending_rows(site, active_job_rows(site), &submission_controls);
        assert(!hidden_missions(site, MissionView::pause)[0]);
        assert(submission_controls.find("Submit job") != std::string::npos);
        ImGui::DestroyContext(jobs_context);
        frame_gui = {};
        if (pay == 0) {
            const auto preview = submit_job(site, 10, -1, nullptr, &submissions, &preview_access);
            assert(preview.result == LO_OK && preview.read_only && preview.repairs.empty() && preview.penalty == 0);
        } else {
            LO_ApiV9 unavailable_land{};
            unavailable_land.job_site_mode = [](uintptr_t, LO_JobSiteMode*) { return LO_UNAVAILABLE; };
            assert(submit_job(site, 10, -1, nullptr, &submissions, &unavailable_land).result == LO_UNAVAILABLE);
            assert(needs_submission(10) && mission_locked(14));
            write_native(state.data(), jobs_enabled_offset, uint8_t{0});
            const auto warning = submit_job(site, 10, -1, nullptr, &submissions, &normal_access);
            assert(registered_job_sites.count(10) && warning.result == LO_CONFLICT && warning.penalty == 25 &&
                   !warning.repairs.empty());
            assert(needs_submission(10) && mission_locked(14));
            const auto confirmed = submit_job(site, 10, warning.penalty, nullptr, &submissions, &normal_access);
            assert(confirmed.result == LO_OK && confirmed.penalty == 25 && !registered_job_sites.count(10));
            write_native(state.data(), jobs_enabled_offset, uint8_t{1});
        }
        assert(completed_offer_ids(site)->count(10) && !needs_submission(10) &&
               session.offers.at(14).phase == Phase::queued);
        load_slot(roundtrip());
        assert(!needs_submission(10) && completed_offer_ids(site)->count(10));
        assert(hidden_missions(site, MissionView::pause)[0] && !hidden_missions(site)[0]);
        assert(active_job_rows(site).empty());
    }
    SavedDecisions legacy_contracts{{10, Phase::accepted}, {12, Phase::accepted}};
    upgrade_saved_submissions(site, legacy_contracts, {});
    assert(legacy_contracts.at(10).submission == Submission::legacy &&
           legacy_contracts.at(12).submission == Submission::required);

    OfferFile reputation_map{{10, 14}};
    reputation_map.reputation_enabled = true;
    reputation_map.reputation = {{10, {0, 3}}, {12, {3, 2}}, {14, {5, 0}}};
    reputation_map.prerequisites = {{14, {12}}};
    reputation_map.parcel_purchase_unlocks = {{14, 3}};
    reputation_map.requirements[10].vehicle_categories = VehicleRequirements{};
    reputation_map.requirements[14].vehicle_categories = VehicleRequirements{};
    save_authored(reputation_map);
    std::fill(completed.begin(), completed.end(), uint8_t{0});
    load_slot({{10, Phase::pending}}, {}, {}, &purchase_land);
    std::optional<uint64_t> displayed_reputation;
    assert(pending_rows(site, &displayed_reputation).front().reward == 3);
    assert(displayed_reputation == 0 && mission_locked(12) && mission_locked(14));
    assert(missions_api->unlock_offer(site, 12) == DM_RESULT_LOCKED);
    assert(missions_api->decide_offer(site, 10, DM_OFFER_ACCEPTED) == DM_RESULT_OK);
    completed[0] = 1;
    grant_completion_unlocks(site);
    assert(session.reputation_points == 0 && mission_locked(12));
    assert(submit_job(site, 10).result == LO_OK);
    grant_completion_unlocks(site);
    assert(session.reputation_points == 3 && !mission_locked(12) && mission_locked(14));
    std::vector<std::string> reputation_save;
    write_save_decisions(capture_rows(reputation_save), session.saved_decisions,
                         {}, session.purchased_parcels, {}, session.reputation_awards);
    const auto restored_reputation = simulate_restore(reputation_save);
    assert((restored_reputation.reputation_awards == ReputationAwards{{10, 3}}));
    load_slot(restored_reputation.decisions, {}, {}, &purchase_land, {}, restored_reputation.reputation_awards);
    grant_completion_unlocks(site);
    assert(session.reputation_points == 3 && session.reputation_awards.size() == 1);
    completed[1] = 1;
    grant_completion_unlocks(site);
    assert(session.reputation_points == 5 && mission_locked(14));
    assert(missions_api->unlock_offer(site, 14) == DM_RESULT_LOCKED);
    publish_purchase(site, LO_BUY, 1);
    grant_completion_unlocks(site);
    assert(session.offers.at(14).phase == Phase::queued);
    release_next();
    assert(session.offers.at(14).phase == Phase::pending &&
           missions_api->decide_offer(site, 14, DM_OFFER_ACCEPTED) == DM_RESULT_OK);
    completed[2] = 1;
    assert(submit_job(site, 14).result == LO_OK);
    assert(session.reputation_points == 5 && session.reputation_awards.at(14) == 0);

    reputation_map.reputation_enabled = false;
    save_authored(reputation_map);
    std::fill(completed.begin(), completed.end(), uint8_t{0});
    load_slot({}, {}, {}, nullptr);
    displayed_reputation.reset();
    pending_rows(site, &displayed_reputation);
    assert(!displayed_reputation && !mission_locked(12) && load_offer_file(sidecar).reputation.at(12).required == 3);

    reputation_map.reputation_enabled = true;
    save_authored(reputation_map);
    load_slot({{10, Phase::abandoned}}, {}, {}, &purchase_land);
    completed[0] = 1;
    grant_completion_unlocks(site);
    assert(session.reputation_points == 0 && mission_locked(12));
    reset_session();

    OfferFile reputation_loss_map{{10, 14}};
    reputation_loss_map.reputation_enabled = true;
    reputation_loss_map.reputation = {{10, {0, 5}}, {14, {8, 1}}};
    reputation_loss_map.reputation_penalties = {3, 2};
    reputation_loss_map.cash_penalties[10] = {425, 200};
    reputation_loss_map.requirements[10].vehicle_categories = VehicleRequirements{};
    reputation_loss_map.requirements[14].vehicle_categories = VehicleRequirements{};
    reputation_loss_map.requirements[10].site_resources = "Access to the quarry crusher";
    save_authored(reputation_loss_map);
    const ReputationAwards previous_earnings{{99, 5}};
    std::fill(completed.begin(), completed.end(), uint8_t{0});

    load_slot({{10, Phase::pending}}, {}, {}, nullptr, {}, previous_earnings);
    const auto normal = pending_rows(site, nullptr, &normal_access).front();
    const auto preview = pending_rows(site, nullptr, &preview_access).front();
    const auto no_land = pending_rows(site, nullptr, nullptr).front();
    assert(normal.site_resources == "Access to the quarry crusher");
    assert(normal.reward == 5 && normal.abandon_rep == 3 && normal.violation_rep == 2);
    assert(preview.reward == 5 && preview.abandon_rep == 3 && !preview.violation_rep);
    assert(normal.abandon_fee == 200 && normal.fine == "Fine from $425, rising with volume");
    assert(preview.abandon_fee == 200 && preview.fine.empty());
    assert(no_land.abandon_fee == 200 && no_land.fine.empty());
    session.reputation.at(10).reward = 0;
    assert(!pending_rows(site, nullptr, &normal_access).front().reward);
    session.reputation.at(10).reward = 5;
    session.reputation_enabled = false;
    const auto without_rep = pending_rows(site, nullptr, &normal_access).front();
    assert(!without_rep.reward && !without_rep.abandon_rep && !without_rep.violation_rep);
    session.reputation_enabled = true;
    assert(missions_api->decide_offer(site, 10, DM_OFFER_ACCEPTED) == DM_RESULT_OK);
    write_native(state.data(), mission_balance_offset, (std::numeric_limits<double>::infinity)());
    assert(abandonment_api->abandon_offer(site, 10) == DM_RESULT_ERROR);
    assert(session.offers.at(10).phase == Phase::accepted && session.reputation_points == 5);
    write_native(state.data(), mission_balance_offset, 100.0);
    assert(abandonment_api->abandon_offer(site, 10) == DM_RESULT_OK);
    assert(abandonment_api->abandon_offer(site, 10) == DM_RESULT_OK);
    assert(read_game(site + mission_balance_offset, native_balance) && native_balance == -100.0);
    assert(session.reputation_points == 2 && session.reputation_losses.size() == 1 &&
           session.reputation_losses.at(10) == 3);
    std::vector<std::string> loss_save;
    write_save_decisions(capture_rows(loss_save), session.saved_decisions,
                         {}, {}, {}, session.reputation_awards, session.reputation_losses);
    const auto saved_loss = simulate_restore(loss_save);
    load_slot(saved_loss.decisions, {}, {}, nullptr, {}, saved_loss.reputation_awards, saved_loss.reputation_losses);
    assert(abandonment_api->abandon_offer(site, 10) == DM_RESULT_OK && session.reputation_points == 2);
    assert(read_game(site + mission_balance_offset, native_balance) && native_balance == -100.0);

    load_slot({{10, Phase::pending}}, {}, {}, nullptr, {}, previous_earnings);
    assert(missions_api->decide_offer(site, 10, DM_OFFER_ACCEPTED) == DM_RESULT_OK);
    completed[0] = 1;
    assert(needs_submission(10));
    assert(abandonment_api->abandon_offer(site, 10) == DM_RESULT_OK);
    assert(read_game(site + mission_balance_offset, native_balance) && native_balance == -100.0);

    LO_ApiV10 confirmed{};
    confirmed.submit_confirmed_job = [](uintptr_t, int32_t id, int64_t accepted, int64_t* quoted,
                                       LO_JobRepairVisitor visit, void* user, LO_JobPenaltyQuote price, void* pricing) {
        assert(id == 10);
        const LO_JobRepair patch{3, {48, 32}, {49, 33}, 6.0, 0};
        *quoted = price(&patch, 1, 1.0, pricing);
        visit(&patch, user);
        return accepted == *quoted ? LO_OK : LO_CONFLICT;
    };
    normal_access.base.base.base.needs_job_inspection = [](uintptr_t, int32_t id, uint8_t* required) {
        *required = id == 10 && registered_job_sites.count(id);
        return LO_OK;
    };
    struct PenaltyCase { double map_maximum; MissionCashPenalties mission; int64_t cash; };
    const PenaltyCase penalty_cases[] = {
        {0, {425, 200}, 0},
        {100'000, {0, 200}, 0},
        {100'000, {425, 200}, 4250},
        {100'000, {425, 200, 2.0, {}}, 42'500},
        {100'000, {425, 200, {}, 0}, 0},
        {100'000, {425, 200, {}, 900}, 900},
        {0, {425, 200, 2.0, 900}, 900},
    };
    for (const auto& [maximum, mission, cash] : penalty_cases) {
        reputation_loss_map.job_penalties.maximum = maximum;
        reputation_loss_map.cash_penalties[10] = mission;
        save_authored(reputation_loss_map);
        std::fill(completed.begin(), completed.end(), uint8_t{0});
        load_slot({{10, Phase::pending}}, {}, {}, nullptr, {}, previous_earnings);
        assert(missions_api->decide_offer(site, 10, DM_OFFER_ACCEPTED) == DM_RESULT_OK);
        completed[0] = 1;
        const auto warning = submit_job(site, 10, -1, nullptr, nullptr, &normal_access, &confirmed);
        assert(warning.result == LO_CONFLICT && warning.penalty == cash && warning.reputation_penalty == 2 &&
               warning.can_confirm_violations && session.reputation_points == 5 && needs_submission(10));
        assert(session.reputation_losses.empty() && mission_locked(14));
        const auto result = submit_job(site, 10, cash, nullptr, nullptr, &normal_access, &confirmed);
        assert(result.result == LO_OK && result.penalty == cash && result.reputation_lost == 2);
        grant_completion_unlocks(site);
        assert(session.reputation_awards.at(10) == 0 && session.reputation_losses.at(10) == 2 &&
               session.reputation_points == 3 && mission_locked(14));
        assert(submit_job(site, 10).result != LO_OK && session.reputation_points == 3);
    }
    std::fill(completed.begin(), completed.end(), uint8_t{0});
    load_slot({{10, Phase::pending}}, {}, {}, nullptr, {}, {{99, 1}});
    assert(missions_api->decide_offer(site, 10, DM_OFFER_ACCEPTED) == DM_RESULT_OK);
    assert(abandonment_api->abandon_offer(site, 10) == DM_RESULT_OK);
    assert(session.reputation_points == 0 && session.reputation_losses.at(10) == 1);

    // No sidecar, malformed TOML and unsupported formats all follow the paced draw.
    // The native level objective would ordinarily suggest a dozer.
    fs::remove(sidecar);
    has_paid_vehicles = true;
    std::vector<PauseJobsView::TaskBytes> grading(1);
    write_native(grading[0].bytes.data(), 0, static_cast<int>(TaskKind::level));
    write_native(grading[0].bytes.data(), task_size_x_offset, 10.f);
    write_native(grading[0].bytes.data(), task_size_z_offset, 10.f);
    write_native(missions[0].bytes.data(), mission_tasks_offset, borrow_vector(grading));
    for (const std::string configuration : {"", "format = 99\n", "format = 1\ndynamic_mission_ids = [10,\n"}) {
        if (!configuration.empty()) std::ofstream(sidecar) << configuration;
        vanilla_slot();
        assert(session.offers.empty() && session.vanilla_ids == MissionIds({10, 12, 14}));
        assert(!has_visibility_rules() && hidden_missions(site) == std::vector<uint8_t>({0, 0, 0}));
        load_slot();
        assert(session.offers.size() == 3 && !pending_on(site) && !session.reputation_enabled);
        assert(session.prerequisites.empty() && session.parcel_purchase_unlocks.empty() && session.locked_regular.empty());
        assert(session.offers.at(12).title == "Secret foundation");
        for (const auto& [id, offer] : session.offers) {
            assert(offer.phase == Phase::queued && offer.can_accept && !requires_equipment(offer) && !offer.vehicle);
            assert(change_offer(site, id, Phase::accepted) == DM_RESULT_NOT_OFFERED);
        }
        assert(hidden_missions(site) == std::vector<uint8_t>({1, 1, 1}));
        advance_offer_pacing(site, 0, 0);
        advance_offer_pacing(site, 1, 500);
        assert(!pending_on(site) && session.remaining_pacing_work);
        const auto delay = session.remaining_pacing_work;
        advance_offer_pacing(site, 1, 1000);
        assert(session.remaining_pacing_work == delay);
        release_next();
        assert(pending_on(site) == 1);
        const auto first = pending_rows(site).front().id;
        assert(change_offer(site, first, Phase::accepted) == DM_RESULT_OK);
        release_next();
        const auto second = pending_rows(site).front().id;
        assert(change_offer(site, second, Phase::rejected) == DM_RESULT_OK);
        load_slot(roundtrip(), 8000u);
        assert(session.offers.at(first).phase == Phase::accepted && needs_submission(first));
        assert(session.offers.at(second).phase == Phase::rejected && session.remaining_pacing_work == 8000u);
        assert(fs::exists(sidecar) == !configuration.empty());
        if (!configuration.empty()) {
            std::ifstream file(sidecar);
            assert(std::string(std::istreambuf_iterator<char>(file), {}) == configuration);
        }
    }
    completed[0] = 1;
    load_slot({{12, Phase::abandoned}});
    assert(!session.offers.count(10) && session.offers.at(12).phase == Phase::abandoned);
    completed[0] = 0;

    // Legacy maps store positive IDs only. An unlisted job still respects
    // its authored prerequisites and the editor can opt out another job.
    std::ofstream(sidecar) << "format = 1\ndynamic_mission_ids = [12]\n[mission_prerequisites]\n14 = [10]\n";
    load_slot();
    assert(session.offers.size() == 3 && !requires_equipment(session.offers.at(10)));
    assert(session.offers.at(14).phase == Phase::locked && session.prerequisites.at(14).count(10));
    vanilla_slot();
    assert(session.vanilla_ids == MissionIds{10} && session.offers.count(12));
    assert(session.offers.at(14).phase == Phase::locked && session.prerequisites.at(14).count(10));
    std::ofstream(sidecar) << "format = 1\n[missions.10]\ncontract = true\n[missions.12]\ncontract = \"no\"\n"
                              "[missions.14]\ncontract = false\n";
    load_slot();
    assert(session.offers.size() == 1 && session.offers.at(10).phase == Phase::queued);
    vanilla_slot();
    assert(session.offers.size() == 1 && session.offers.count(10) && !requires_equipment(session.offers.at(10)));
    assert(hidden_missions(site) == std::vector<uint8_t>({1, 0, 0}));

    std::ofstream(sidecar) << "format = 1\n[missions.10]\ncontract = false\n[missions.12]\ncontract = false\n"
                              "[mission_prerequisites]\n14 = [10]\n";
    load_slot();
    state[online_offset] = 1;
    assert(hidden_missions(site) == std::vector<uint8_t>({1, 0, 1}));
    state[online_offset] = 0;

    // A built-in site uses its native title and brief. A save reopened on that
    // site restores decisions even though there is no editable player path.
    const std::string stock_path = "data/sites/valley/valley.toml";
    const std::string native_title = "Stock grading";
    const std::string native_brief = "Finish the slope";
    write_native(state.data(), site_filename_offset, NativeString{stock_path.data(), stock_path.size(), {}});
    write_native(missions[0].bytes.data(), mission_title_offset, NativeString{native_title.data(), native_title.size(), {}});
    write_native(missions[0].bytes.data(), mission_brief_offset, NativeString{native_brief.data(), native_brief.size(), {}});
    load_slot();
    assert(session.offers.size() == 3 && session.offers.at(10).title == native_title);
    assert(session.offers.at(10).brief == native_brief && !requires_equipment(session.offers.at(10)));
    hooks_ready = true;
    const auto* provider = &checkpoint_provider;
    SMApi manager{};
    save_manager = &manager;
    SMContext ctx{};
    ctx.size = sizeof ctx;
    strcpy_s(ctx.session, "test-playthrough");
    const auto notify = [&](SMEvent event) { provider->observe(event, &ctx, "", nullptr); };
    const auto start = [&] {
        ctx.ready = 0;
        ctx.role = SM_UNKNOWN;
        notify(SM_LAUNCH_REQUESTED);
    };
    const auto identify = [&](SMRole role) {
        ctx.role = role;
        notify(SM_IDENTITY_RESOLVED);
    };
    const auto signal_ready = [&] {
        ctx.ready = 1;
        notify(SM_SESSION_READY);
        assert(launch.ready && launch.opened);
    };
    const auto record = [](const std::string& data, unsigned version = checkpoint_version) {
        return SMRecord{mod_id, "state", SM_CHECKPOINT, version, 0, data.data(), static_cast<uint32_t>(data.size())};
    };
    const auto save_bytes = +[](const SMRecord* row, void* sink) -> int32_t {
        assert(validate_missions(row, nullptr) == SM_OK);
        static_cast<std::string*>(sink)->assign(static_cast<const char*>(row->bytes), row->length);
        return SM_OK;
    };
    const auto load_world = [&] {
        update_mission(site, reinterpret_cast<void*>(+[](uintptr_t) {}), true);
        assert(session.rules_failed && !solo_session(site) && !session.offers_ready);
    };
    start();
    load_world();
    identify(SM_SOLO);
    std::string old_rows, migrated;
    for (const auto& row : first_slot)
        if (starts_with(row, "dynamic_missions:")) old_rows += row + "\n";
    const auto old = record(old_rows, 1);
    assert(provider->migrate(&old, save_bytes, &migrated, nullptr) == SM_OK);
    const auto managed = record(migrated);
    assert(provider->restore(&managed, nullptr) == SM_OK);
    assert(launch.restored->decisions == first_decisions);
    std::string corrupt = migrated + "10:invalid\n";
    const auto malformed = record(corrupt);
    assert(provider->validate(&malformed, nullptr) == SM_INVALID);
    std::string bad_old = old_rows + "dynamic_missions:2:12:unknown\n";
    const auto bad_legacy = record(bad_old, 1);
    assert(provider->migrate(&bad_legacy, save_bytes, &migrated, nullptr) == SM_INVALID);
    signal_ready();
    if (session.loading.valid()) session.loading.wait();
    update_offers();
    assert(session.offers.at(10).phase == Phase::accepted && session.offers.at(12).phase == Phase::rejected);
    write_native(state.data(), site_filename_offset, NativeString{filename.data(), filename.size(), {}});

    // A mixed site can explicitly opt out of fallback for a regular mission.
    OfferFile mixed{{12}};
    mixed.regular_ids = MissionIds{14};
    mixed.reputation_enabled = true;
    mixed.reputation[12] = {10, 2};
    mixed.vehicles[12] = MissionVehicle{"dozer", "yard_dozer", false, true};
    save_offer_file(sidecar, mixed);
    load_slot();
    assert(session.offers.at(10).phase == Phase::queued && !requires_equipment(session.offers.at(10)));
    assert(session.offers.at(12).phase == Phase::locked && session.offers.at(12).vehicle);
    assert(!session.offers.count(14) && !hidden_missions(site)[2]);

    // The handshake can race site startup. Neither host nor guest advances contracts.
    std::string captured;
    const auto capture = [&] {
        captured.clear();
        const auto rc = provider->collect(&ctx, save_bytes, &captured, nullptr);
        if (ctx.role == SM_GUEST) return rc == SM_UNAVAILABLE && captured.empty();
        return rc == SM_OK;
    };
    const auto saved_state = [&] { return decode_missions(record(captured), false); };
    auto reject = +[](const SMRecord*, void*) -> int32_t { return SM_IO_ERROR; };
    assert(provider->collect(&ctx, reject, nullptr, nullptr) == SM_IO_ERROR);
    assert(capture() && !captured.empty());
    assert(saved_state().default_contracts && legacy.default_contracts);
    assert(simulate_restore({std::string(vanilla_defaults)}).default_contracts); // Missing header.

    // Exercise real provider discovery and the approved launch window for two saves on one map.
    setup::installed = true;
    setup::discover_sections();
    assert(setup::registered.size() == 1 && setup::registered.front().provider == &mission_provider);
    const auto wide_path = path.wstring();
    const NativeString entry{reinterpret_cast<const char*>(wide_path.data()), wide_path.size(), {}};
    NativeRange maps{reinterpret_cast<uintptr_t>(&entry), 1, 1};
    setup::register_paths = reinterpret_cast<uintptr_t>(&maps);
    const NativeString map_name{filename.data(), filename.size(), {}};
    setup::original_run = reinterpret_cast<void*>(+[](uintptr_t world, uintptr_t, uintptr_t, uintptr_t, uintptr_t,
        uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t,
        uintptr_t, uintptr_t, uintptr_t) {
        update_mission(world, reinterpret_cast<void*>(+[](uintptr_t) {}), true);
        assert(launch_default_contracts(true)); // One launch cannot consume the choice twice.
        return 1;
    });
    const auto start_save = [&](unsigned action, bool use_defaults, bool cancel = false) {
        setup::begin_draft(0, action);
        assert(setup::draft && setup::draft->sections.size() == 1);
        const auto& section = setup::draft->sections.front();
        DTNewSaveWidgets widgets{};
        widgets.size = sizeof widgets;
        widgets.checkbox = [](const char*, int32_t* checked) -> int32_t {
            assert(*checked == 1);
            *checked = 0;
            return 1;
        };
        if (!use_defaults) assert(section.provider->draw(section.state, &widgets));
        if (cancel) {
            setup::discard(setup::draft);
            assert(launch_default_contracts(true));
            return;
        }
        start();
        setup::approved = std::exchange(setup::draft, std::nullopt);
        assert(setup::run_site(site, 0, reinterpret_cast<uintptr_t>(&map_name),
                               0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0) == 1);
        if (action == setup::host_new_action) state[online_offset] = state[host_offset] = 1;
        identify(action == setup::host_new_action ? SM_HOST : SM_SOLO);
        signal_ready();
        assert(!setup::approved && !setup::launching && session.default_contracts == use_defaults);
        if (session.loading.valid()) session.loading.wait();
        update_offers();
        assert(session.offers_ready);
    };
    start_save(setup::new_action, false, true);
    start_save(setup::new_action, false);
    assert(session.vanilla_ids == MissionIds{10} && !session.offers.count(10) && !session.offers.count(14));
    assert(session.offers.at(12).phase == Phase::locked && session.offers.at(12).vehicle);
    assert(hidden_missions(site) == std::vector<uint8_t>({0, 1, 0}));
    fs::remove(sidecar);
    start_save(setup::new_action, false);
    assert(session.offers.empty() && !has_visibility_rules());
    assert(provider->collect(&ctx, reject, nullptr, nullptr) == SM_IO_ERROR);
    assert(capture() && !saved_state().default_contracts);
    const auto vanilla_save = captured;
    start_save(setup::new_action, true);
    assert(session.offers.size() == 3 && capture() && saved_state().default_contracts);
    start();
    load_world();
    identify(SM_SOLO);
    const auto prior = record(vanilla_save);
    assert(provider->restore(&prior, nullptr) == SM_OK);
    signal_ready();
    if (session.loading.valid()) session.loading.wait();
    update_offers();
    assert(session.offers_ready && !session.default_contracts && session.offers.empty());
    assert(capture() && !saved_state().default_contracts);
    start_save(setup::host_new_action, false);
    state[online_offset] = state[host_offset] = 1;
    assert(capture() && !saved_state().default_contracts);
    assert(hidden_missions(site) == std::vector<uint8_t>({0, 0, 0}));
    state[host_offset] = 0;
    assert(!capture() && captured.empty()); // role changed mid-session
    start();
    load_world();
    identify(SM_GUEST);
    assert(provider->restore(&prior, nullptr) == SM_UNAVAILABLE);
    signal_ready();
    assert(capture() && captured.empty());
    state[online_offset] = 0;
    setup::installed = false;
    assert(launch_default_contracts(true));
    std::cout << "New Save Settings, mixed rules, vanilla checkpoints and Host New passed.\n";

    SavedDecision active_job{Phase::accepted, 21.5};
    active_job.submission = Submission::required;
    active_job.vehicle_action = VehicleAction::pending;
    const SavedDecisions frozen{{10, Phase::pending}, {12, active_job}};
    const ReputationAwards earnings{{99, 4}};
    mixed.dynamic_ids = {10, 12, 14};
    mixed.requirements[10].vehicle_categories.emplace();
    mixed.regular_ids.clear();
    mixed.prerequisites[14] = {12};
    save_offer_file(sidecar, mixed);
    for (const bool late : {false, true}) {
        for (const bool host : {false, true}) {
            state[online_offset] = !late;
            state[host_offset] = host;
            start();
            load_world();
            state[online_offset] = 1;
            identify(host ? SM_HOST : SM_GUEST);
            signal_ready();
            state[online_offset] = !late;
            load_slot(frozen, 4000u, {3}, &purchase_land, {12}, earnings, {{88, 1}});
            state[online_offset] = 1;
            assert(missions_api->decide_offer(site, 10, DM_OFFER_ACCEPTED) == DM_RESULT_UNAVAILABLE);
            assert(missions_api->unlock_offer(site, 14) == DM_RESULT_UNAVAILABLE);
            assert(abandonment_api->abandon_offer(site, 12) == DM_RESULT_UNAVAILABLE);
            assert(missions_api->visit_offers(site, record_offer, &observed) == DM_RESULT_UNAVAILABLE);
            assert(!pending_on(site) && pending_rows(site).empty() && active_job_rows(site).empty());
            assert(hidden_missions(site) == std::vector<uint8_t>({1, 1, 1}));
            write_native(state.data(), jobs_enabled_offset, uint8_t{1});
            update_mission(site, reinterpret_cast<void*>(+[](uintptr_t s) {
                assert(!*reinterpret_cast<uint8_t*>(s + jobs_enabled_offset));
            }), false);
            assert(state[jobs_enabled_offset]);
            completed[1] = 1;
            assert(submit_job(site, 12).result == LO_UNAVAILABLE);
            write_native(state.data(), mission_balance_offset, 100.0);
            credit_task(site, 1, credit);
            assert(read_game(site + mission_balance_offset, native_balance) && native_balance == 100.0);
            const int before = grants;
            update_mission_vehicles(site, 700, &placed);
            assert(grants == before);
            advance_offer_pacing(site, 100, 0);
            advance_offer_pacing(site, 110, 5000);
            grant_completion_unlocks(site, ReputationLoss{12, 1});
            assert(!session.last_pacing_sample && session.reputation_points == 3 && mission_locked(14));
            if (purchase_listener) publish_purchase(site, LO_BUY, 1);
            assert(session.purchased_parcels == std::set<int>{3});
            assert(capture());
            if (host) {
                const auto restored = saved_state();
                assert(restored.decisions == frozen && restored.pacing_work == 4000u);
                assert(restored.purchased_parcels == std::set<int>{3} && restored.inspection_jobs == MissionIds{12});
                assert(restored.reputation_awards == earnings && restored.reputation_losses.at(88) == 1);
            } else assert(captured.empty());
            completed[1] = 0;
            state[online_offset] = state[host_offset] = 0;
            assert(change_offer(site, 10, Phase::accepted) == DM_RESULT_UNAVAILABLE);
            assert(capture());
            assert(host ? saved_state().decisions == frozen : captured.empty());
        }
    }
    start();
    load_world();
    identify(SM_SOLO);
    signal_ready();
    load_slot(frozen, 4000u);
    assert(change_offer(site, 10, Phase::accepted) == DM_RESULT_OK);
    assert(capture() && saved_state().decisions.at(10).phase == Phase::accepted);
    notify(SM_RECOVERY_REQUIRED);
    assert(!capture() && !solo_session(site));
    signal_ready();
    assert(capture() && saved_state().decisions.at(10).phase == Phase::accepted);
    notify(SM_SESSION_CLOSED);
    assert(!enabled.load() && !session.site && !capture());
    std::cout << "Default contracts, failed saves, hosted checkpoints and late role changes passed.\n";

    fs::remove(sidecar);
    fs::remove(path);
    for (auto dir = path.parent_path(); dir != profile_root; dir = dir.parent_path()) fs::remove(dir);
    fs::remove(profile_root);
    std::cout << "Mission pacing, eligibility, payouts, sequential missions, saves, vehicle delivery, parcel access, submission, cash penalties, and reputation passed.\n";
}
