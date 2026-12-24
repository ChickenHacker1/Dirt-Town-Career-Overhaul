#define DYNAMIC_MISSIONS_EDITOR_TEST
#include "../editor_mod.cpp"

#include <array>
#include <cassert>
#include <fstream>
#include <iostream>

namespace {

constexpr char dynamic_label[] = "Contract-style mission##dynamic_missions";
constexpr char unlock_label[] = "Start locked (API)##dynamic_missions";
bool toggle_offer = false;
bool toggle_unlock = false;
bool toggle_debug_pacing = false;
bool toggle_reputation = false;
bool section_open = true;
bool stock_sections_finished = false;
bool displayed_section = false;
bool displayed_offer = false;
bool offer_checked = false;
bool displayed_unlock = false;
bool unlock_checked = false;
bool displayed_reputation = false;
bool displayed_debug_pacing = false;
bool debug_pacing_checked = false;
int native_footer_calls = 0;
int requested_navigation = -1;

bool fake_header(const char* label, int flags) {
    assert(stock_sections_finished && !displayed_section);
    assert(std::strcmp(label, "Dynamic Missions##dynamic_missions") == 0 && flags == 0);
    displayed_section = true;
    return section_open;
}

bool fake_checkbox(const char* label, bool* value) {
    assert(stock_sections_finished && displayed_section && section_open);
    if (std::strcmp(label, enable_reputation_label) == 0) {
        assert(!displayed_reputation && !displayed_debug_pacing);
        displayed_reputation = true;
        if (!std::exchange(toggle_reputation, false)) return false;
        *value = !*value;
        return true;
    }
    if (std::strcmp(label, debug_offer_pacing_label) == 0) {
        assert(displayed_reputation && !displayed_debug_pacing);
        displayed_debug_pacing = true;
        if (std::exchange(toggle_debug_pacing, false)) {
            debug_pacing_checked = *value = !*value;
            return true;
        }
        debug_pacing_checked = *value;
        return false;
    }
    if (std::strcmp(label, unlock_label) == 0) {
        assert(displayed_offer && !displayed_reputation);
        displayed_unlock = true;
        unlock_checked = *value;
        if (!std::exchange(toggle_unlock, false)) return false;
        *value = !*value;
        return true;
    }
    assert(std::strcmp(label, dynamic_label) == 0);
    displayed_offer = true;
    offer_checked = *value;
    if (!std::exchange(toggle_offer, false)) return false;
    *value = !*value;
    return true;
}

void fake_pop_text_wrap() {
    assert(stock_sections_finished);
    ++native_footer_calls;
}

void fake_editor(uintptr_t, uintptr_t, uintptr_t) {
    assert(!displayed_section && !displayed_offer);
    stock_sections_finished = true;
    draw_mission_footer();
    current_editor_draw->goto_mission = std::exchange(requested_navigation, -1);
    stock_sections_finished = false;
}

template<class T, size_t N>
void put(std::array<uint8_t, N>& bytes, size_t offset, const T& value) {
    assert(offset + sizeof(value) <= bytes.size());
    std::memcpy(bytes.data() + offset, &value, sizeof(value));
}

void test_mission_navigation(uintptr_t site, int target) {
    alignas(uintptr_t) std::array<uint8_t, editor_protection_tool_offset + sizeof(int)> editor{};
    char search[] = "level";
    put(editor, editor_task_search_buffer_offset, reinterpret_cast<uintptr_t>(search));
    put(editor, editor_task_search_length_offset, std::strlen(search));
    put(editor, editor_task_to_place_offset, 3);
    put(editor, editor_protection_tool_offset, 2);
    select_editor_mission = [](uintptr_t site, int id) {
        assert(!stock_sections_finished);
        std::memcpy(reinterpret_cast<void*>(site + selected_mission_offset), &id, sizeof id);
    };
    displayed_section = displayed_offer = displayed_unlock = displayed_reputation = displayed_debug_pacing = false;
    requested_navigation = target;
    draw_mission_editor(site, reinterpret_cast<uintptr_t>(editor.data()), 0);
    int selected = -1, cache = 0, task = 0, protection = -1;
    size_t length = 1;
    const auto address = reinterpret_cast<uintptr_t>(editor.data());
    assert(read_game(site + selected_mission_offset, selected) && selected == target);
    assert(read_game(address + editor_site_cache_revision_offset, cache) && cache == -1);
    assert(read_game(address + editor_task_to_place_offset, task) && task == -1);
    assert(read_game(address + editor_protection_tool_offset, protection) && protection == 0);
    assert(read_game(address + editor_task_search_length_offset, length) && length == 0 && !search[0]);
    select_editor_mission = nullptr;
}

struct FakeSite {
    std::array<uint8_t, selected_mission_offset + sizeof(int)> fields{};
    std::array<uint8_t, mission_stride * 3> missions{};
    std::array<uint8_t, task_stride * 4> tasks{};
    std::string filename;

    explicit FakeSite(const fs::path& path) : filename(path.u8string()) {
        put(fields, site_filename_offset, reinterpret_cast<uintptr_t>(filename.data()));
        put(fields, site_filename_offset + sizeof(uintptr_t), filename.size());
    }

    void set_missions(std::initializer_list<int> ids, int selected) {
        const auto first = reinterpret_cast<uintptr_t>(missions.data());
        put(fields, site_missions_offset, first);
        put(fields, site_missions_offset + sizeof(uintptr_t), ids.size());
        put(fields, site_missions_offset + 2 * sizeof(uintptr_t), missions.size() / mission_stride);
        put(fields, selected_mission_offset, selected);
        size_t index = 0;
        for (const auto id : ids) put(missions, mission_id_offset + mission_stride * index++, id);
    }

    void set_tasks(size_t mission, std::initializer_list<TaskParameters> parameters) {
        const auto first = reinterpret_cast<uintptr_t>(tasks.data());
        const auto range = NativeRange{first, parameters.size(), tasks.size() / task_stride};
        put(missions, mission * mission_stride + mission_tasks_offset, range);
        size_t task = 0;
        for (const auto& data : parameters) {
            put(tasks, task, static_cast<int>(data.kind));
            put(tasks, task + task_size_x_offset, data.size_x);
            put(tasks, task + task_size_z_offset, data.size_z);
            put(tasks, task + task_share_offset, data.share);
            put(tasks, task + task_tonnes_offset, data.tonnes);
            put(tasks, task + task_depth_offset, data.depth);
            task += task_stride;
        }
    }

    void draw() {
        displayed_section = false;
        displayed_offer = false;
        displayed_unlock = false;
        displayed_reputation = false;
        displayed_debug_pacing = false;
        const auto before = native_footer_calls;
        draw_mission_editor(reinterpret_cast<uintptr_t>(fields.data()), 0, 0);
        assert(native_footer_calls == before + 1);
    }

    void wait_for_checkbox() {
        for (int n = 0; n < 500; ++n) {
            draw();
            if (displayed_offer) return;
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        throw std::runtime_error("Contract-style mission checkbox never appeared");
    }
};

}

int main() {
    const TerrainPick terrain = [](uintptr_t site, uintptr_t camera, float x, float y, float width, float height,
                                    GroundHit* hit, void*) {
        assert(site == 10 && camera == 20 && x == 96 && y == 240 && width == 1080 && height == 750);
        *hit = {-12.5, 8, 64.25, 0};
        return true;
    };
    const auto location = pick_spawn_location(terrain, 10, 20, 96, 240, 1080, 750);
    assert((location == std::array<float, 2>{-12.5f, 64.25f}));
    assert(!pick_spawn_location(terrain, 10, 20, 96, 750, 1080, 750));
    assert(!pick_spawn_location(terrain, 10, 0, 96, 240, 1080, 750));
    const TerrainPick miss = [](uintptr_t, uintptr_t, float, float, float, float, GroundHit*, void*) { return false; };
    assert(!pick_spawn_location(miss, 10, 20, 96, 240, 1080, 750));
    assert(vehicle_catalog_category("medium_loader", "Medium wheel loader") == VehicleCategory::loader);
    assert(vehicle_catalog_category("custom_tip", "Tipper dump truck") == VehicleCategory::hauler);
    assert(vehicle_catalog_category("compactor", "Road compactor") == VehicleCategory::roller);
    assert(vehicle_catalog_category("hooklift", "Hook lift") == VehicleCategory::carrier);
    assert(vehicle_catalog_category("custom_vehicle", "Custom vehicle") == VehicleCategory::other);

    const auto unique = L"dt-editor-test-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
                        std::to_wstring(GetTickCount64());
    const auto home = fs::temp_directory_path() / unique;
    const auto parent = home / L"Dirt Town" / L"test-profile" / L"sites" / L"test-yard";
    const auto path = parent / L"test-yard.toml";
    const auto physical_sidecar = dynamic_missions::offer_flags_path(path);
    fs::create_directories(parent);
    assert(SetEnvironmentVariableW(L"APPDATA", home.c_str()));

    MLApi loader{};
    loader.Log = [](const char*, const char* format, ...) { std::cerr << format << '\n'; };
    loader.Toast = [](const char* message) { std::cerr << message << '\n'; };
    api = &loader;
    original_editor = reinterpret_cast<void*>(&fake_editor);
    original_pop_text_wrap = reinterpret_cast<void*>(&fake_pop_text_wrap);
    draw_header = fake_header;
    draw_checkbox = fake_checkbox;

    FakeSite original(path);
    original.set_missions({0}, 0);
    original.wait_for_checkbox();
    assert(offer_checked && displayed_unlock && !unlock_checked);
    assert(site_settings.at(path.lexically_normal()).flags.offers.requirements.at(0).vehicle_categories->empty());
    assert(!fs::exists(physical_sidecar)); // Viewing defaults never edits a map.
    toggle_offer = true;
    original.draw(); // An explicit regular choice stays regular.
    assert(displayed_debug_pacing && !debug_pacing_checked);
    original.set_missions({0}, -1);
    toggle_debug_pacing = true;
    original.draw();
    assert(displayed_debug_pacing && debug_pacing_checked && !displayed_offer);
    original.set_missions({0}, 0);
    section_open = false;
    original.draw();
    assert(displayed_section && !displayed_offer && !displayed_reputation && !displayed_debug_pacing);
    section_open = true;

    original.draw();
    assert(!offer_checked);
    original.set_missions({0, 4}, 4);
    original.set_tasks(1, {{TaskKind::level, 10.75f, 10.5f}});
    original.draw();
    assert(offer_checked);
    assert(displayed_unlock && !unlock_checked);
    toggle_unlock = true;
    original.draw();
    original.draw();
    assert(unlock_checked);
    const auto original_site = reinterpret_cast<uintptr_t>(original.fields.data());
    test_mission_navigation(original_site, 0);
    test_mission_navigation(original_site, 4);
    const auto grading = suggest_requirements(mission_tasks(original_site, 4).value());
    assert(grading.vehicle_categories.size() == 1);
    assert(grading.vehicle_categories.count(VehicleCategory::dozer));
    assert(!grading.vehicle_categories.at(VehicleCategory::dozer));
    assert(grading.size_estimates.at(VehicleCategory::dozer).minimum == 2.0);
    assert(grading.size_estimates.at(VehicleCategory::dozer).maximum == 6.25);
    const std::vector<double> dozers{6.12, 4.08, 4.26, 70.0, 1.9};
    assert(constrain_vehicle_range(grading.size_estimates.at(VehicleCategory::dozer), dozers) ==
           (VehicleSizeRange{4.08, 6.12}));
    assert(constrain_vehicle_range({4.08, 4.08}, dozers) == (VehicleSizeRange{4.08, 4.08}));
    assert(!constrain_vehicle_range({4.5, 6.0}, dozers));
    assert(!constrain_vehicle_range({7.0, 8.0}, dozers));
    assert(!constrain_vehicle_range({2.0, 6.25}, {}));
    assert(grading.site_resources.empty() && grading.needs_review);
    original.set_tasks(1, {{TaskKind::level, 4.0f, 12.0f},
                           {TaskKind::fill, 0, 0, 0, 64.0f},
                           {TaskKind::cover, 10.0f, 20.0f, 0.5f, 0, 0.25f}});
    const auto combined = suggest_requirements(mission_tasks(original_site, 4).value());
    assert(combined.vehicle_categories.size() == 2);
    assert(combined.vehicle_categories.count(VehicleCategory::dozer));
    assert(combined.vehicle_categories.count(VehicleCategory::loader));
    assert(combined.size_estimates.at(VehicleCategory::dozer).maximum == 2.25);
    assert(!constrain_vehicle_range(combined.size_estimates.at(VehicleCategory::dozer), {4.08, 4.26, 6.12}));
    assert(combined.size_estimates.at(VehicleCategory::hauler).minimum == 5.0);
    assert(combined.size_estimates.at(VehicleCategory::hauler).maximum == 20.0);
    assert(combined.size_estimates.at(VehicleCategory::loader).minimum == 1.3);
    assert(combined.size_estimates.at(VehicleCategory::excavator).maximum == 5.0);
    assert(combined.site_resources == "Source of the specified material" && combined.needs_review);
    const auto covering = suggest_requirements({{TaskKind::cover, 10.0f, 20.0f, 0.5f, 0, 0.25f}});
    assert(covering.size_estimates.at(VehicleCategory::hauler).maximum == 12.5);
    assert(suggest_requirements({{TaskKind::todo}}).incomplete_objective);
    assert(suggest_requirements({{TaskKind::level}, {TaskKind::pile}}).size_estimates.empty());
    VehicleSizeRange size;
    assert(parse_size_bound("2.5", size.minimum) && size.minimum == 2.5);
    assert(parse_size_bound("8", size.maximum) && size.valid());
    assert(parse_size_bound("2", size.maximum) && !size.valid());
    assert(!parse_size_bound("-1", size.minimum));
    assert(!parse_size_bound("nan", size.minimum));
    assert(!parse_size_bound("3 metres", size.minimum));
    assert(parse_size_bound("", size.minimum) && !size.minimum && size.valid());

    const framework::StationRow catalog[] = {
        {"dozer", "Dozer", 0, framework::station_vehicle_kind},
        {"custom_loader", "Custom loader", 0, framework::station_vehicle_kind},
        {"custom_loader", "Duplicate", 0, framework::station_vehicle_kind},
        {"bucket", "Bucket", 0, 0x101},
        {"trailer", "Trailer", 0, 0x102},
        {"invalid id", "Invalid ID", 0, framework::station_vehicle_kind},
    };
    const auto vehicles = catalog_vehicles({catalog, std::size(catalog)});
    assert(vehicles == VehicleCatalog({{"custom_loader", "Custom loader"}, {"dozer", "Dozer"}}));

    auto frame = prepare_editor(original_site);
    frame.settings->flags.offers.requirements[4] = {
        VehicleIds{"dozer", "custom_loader"}, std::string{}, std::string("Small dozer"), std::nullopt};
    queue_save(frame);

    original.set_missions({4, 0, 8}, 8);
    original.draw();
    assert(frame.settings->flags.offers.requirements.at(8).vehicle_categories->empty());
    assert(offer_checked && displayed_unlock && !unlock_checked);
    toggle_unlock = true;
    original.draw();
    original.draw();
    assert(unlock_checked);
    frame = prepare_editor(original_site);
    frame.settings->flags.offers.requirements[8].vehicle_categories = VehicleRequirements{
        {VehicleCategory::dozer, VehicleSizeRange{std::nullopt, 4.5}},
        {VehicleCategory::hauler, VehicleSizeRange{5.0, 18.0}},
        {VehicleCategory::loader, VehicleSizeRange{1.25, std::nullopt}},
        {VehicleCategory::excavator, std::nullopt},
        {VehicleCategory::roller, VehicleSizeRange{}},
    };
    MissionVehicle unconfigured;
    assert(!unconfigured.spawn && !unconfigured.grant_access);
    unconfigured.model = "dozer";
    unconfigured.existing_name = "dozer_2";
    assert(!valid_mission_vehicle(unconfigured));
    frame.settings->flags.offers.vehicles[4] = MissionVehicle{"dozer", {}, true, false, (*location)[0], (*location)[1], 90.f};
    frame.settings->flags.offers.vehicles[8] = MissionVehicle{"dozer", "dozer_2", false, true};
    auto& offers = frame.settings->flags.offers;
    offers.scheduled_unlock_ids.insert(8);
    assert(can_set_unlock_reward(offers, 0, 4));
    assert(can_set_unlock_reward(offers, 4, 8));
    offers.unlock_rewards = {{0, 4}, {4, 8}};
    assert(!can_set_unlock_reward(offers, 8, 4));
    assert(!can_set_unlock_reward(offers, 8, 8));
    assert(!can_set_unlock_reward(offers, 4, 0));
    queue_save(frame);

    FakeSite reopened(path);
    reopened.set_missions({8, 0, 4}, 4);
    reopened.wait_for_checkbox();
    assert(offer_checked && displayed_unlock && unlock_checked);
    assert(displayed_debug_pacing && debug_pacing_checked);
    const auto restored = load_offer_file(physical_sidecar);
    assert(restored.debug_fast_offers);
    assert(restored.dynamic_ids == MissionIds({4, 8}));
    assert(restored.regular_ids == MissionIds({0}));
    assert(restored.api_unlock_ids == MissionIds({4, 8}));
    assert(restored.scheduled_unlock_ids == MissionIds({8}));
    assert((restored.unlock_rewards == MissionUnlockRewards{{0, 4}, {4, 8}}));
    const auto& delivery = restored.vehicles.at(4);
    assert(delivery.spawn && !delivery.grant_access && delivery.model == "dozer" &&
           delivery.x == (*location)[0] && delivery.z == (*location)[1] && delivery.yaw == 90.f);
    const auto& loan = restored.vehicles.at(8);
    assert(!loan.spawn && loan.grant_access && loan.existing_name == "dozer_2");
    assert(restored.requirements.at(4).required_vehicles == VehicleIds({"dozer", "custom_loader"}));
    assert(restored.requirements.at(4).site_resources == "");
    assert(restored.requirements.at(4).legacy_equipment_note == "Small dozer");
    assert(!restored.requirements.at(4).vehicle_categories);
    const auto& categories = restored.requirements.at(8).vehicle_categories.value();
    assert(categories.size() == 5);
    assert(categories.at(VehicleCategory::roller) == VehicleSizeRange{});
    assert(!categories.at(VehicleCategory::excavator));
    assert(!categories.at(VehicleCategory::dozer)->minimum && categories.at(VehicleCategory::dozer)->maximum == 4.5);
    assert(categories.at(VehicleCategory::hauler)->minimum == 5.0 && categories.at(VehicleCategory::hauler)->maximum == 18.0);
    assert(categories.at(VehicleCategory::loader)->minimum == 1.25 && !categories.at(VehicleCategory::loader)->maximum);

    reopened.set_missions({8, 0}, 0);
    reopened.draw();
    reopened.set_missions({0, 4, 8}, 4);
    reopened.draw();
    assert(offer_checked);
    toggle_offer = true;
    reopened.draw();
    reopened.draw();
    assert(!offer_checked);
    site_settings.at(path.lexically_normal()).saving.wait();
    const auto after_delete = load_offer_file(physical_sidecar);
    assert(after_delete.dynamic_ids == MissionIds({8}));
    assert(after_delete.api_unlock_ids == MissionIds({8}));
    assert(after_delete.scheduled_unlock_ids == MissionIds({8}));
    assert(after_delete.requirements.count(8) && after_delete.requirements.at(4).vehicle_categories->empty());
    assert(after_delete.regular_ids == MissionIds({0, 4}));
    assert(after_delete.vehicles.size() == 1 && after_delete.vehicles.count(8));
    assert(after_delete.unlock_rewards.empty());
    auto empty_override = after_delete;
    empty_override.requirements.at(8).vehicle_categories = VehicleRequirements{};
    save_offer_file(physical_sidecar, empty_override);
    const auto empty_restored = load_offer_file(physical_sidecar);
    assert(empty_restored.requirements.at(8).vehicle_categories.value().empty());

    reopened.set_missions({0, 4, 8}, 8);
    frame = prepare_editor(reinterpret_cast<uintptr_t>(reopened.fields.data()));
    assert(can_set_unlock_reward(frame.settings->flags.offers, 0, 8));
    frame.settings->flags.offers.unlock_rewards.emplace(0, 8);
    toggle_unlock = true;
    reopened.draw();
    assert(frame.settings->flags.offers.unlock_rewards.empty());
    assert(frame.settings->flags.offers.scheduled_unlock_ids.empty());

    toggle_offer = true;
    reopened.draw();
    assert(displayed_unlock && !unlock_checked);
    toggle_offer = true;
    reopened.draw();
    assert(displayed_unlock && !unlock_checked);
    toggle_debug_pacing = true;
    reopened.draw();
    assert(displayed_debug_pacing && !debug_pacing_checked);
    site_settings.at(path.lexically_normal()).saving.wait();
    const auto toggled_off = load_offer_file(physical_sidecar);
    assert(toggled_off.api_unlock_ids.empty() && !toggled_off.debug_fast_offers);

    // The regular source and regular follow-up can be linked before either is a contract.
    frame = prepare_editor(reinterpret_cast<uintptr_t>(reopened.fields.data()));
    auto& sequential = frame.settings->flags.offers;
    assert(!sequential.dynamic_ids.count(0) && !sequential.dynamic_ids.count(4));
    assert(set_mission_prerequisite(sequential, 4, 0, true));
    assert(set_mission_prerequisite(sequential, 4, 8, true));
    assert(!set_mission_prerequisite(sequential, 8, 4, true));
    assert(!set_mission_prerequisite(sequential, 0, 4, true));
    assert(!set_mission_prerequisite(sequential, 4, 4, true));
    sequential.parcel_purchase_unlocks = {{4, 31}, {8, 31}};
    sequential.job_penalties = {125, 2.5, 900};
    assert(!sequential.reputation_enabled);
    sequential.reputation = {{4, {25, 5}}, {8, {10, 0}}};
    sequential.reputation_penalties = {3, 2};
    sequential.cash_penalties = {{4, {0, 275, 1.5, 0}}, {8, {600, 0, {}, 2500}}, {0, {std::nullopt, 50}}};
    toggle_reputation = true;
    reopened.draw();
    frame.settings->saving.wait();
    const auto saved_sequence = load_offer_file(physical_sidecar);
    assert((saved_sequence.prerequisites == MissionPrerequisites{{4, {0, 8}}}));
    assert(saved_sequence.parcel_purchase_unlocks == sequential.parcel_purchase_unlocks);
    assert(saved_sequence.job_penalties.base == 125 && saved_sequence.job_penalties.tenfold_volume == 2.5 &&
           saved_sequence.job_penalties.maximum == 900);
    assert(saved_sequence.reputation_enabled && saved_sequence.reputation.at(4).required == 25 &&
           saved_sequence.reputation.at(4).reward == 5 && saved_sequence.reputation.at(8).reward == 0);
    assert(saved_sequence.reputation_penalties.abandon == 3 && saved_sequence.reputation_penalties.violations == 2);
    assert(saved_sequence.cash_penalties.at(4).violation_base == 0 && saved_sequence.cash_penalties.at(4).abandon == 275);
    assert(saved_sequence.cash_penalties.at(4).tenfold_volume == 1.5 && saved_sequence.cash_penalties.at(4).maximum == 0);
    assert(saved_sequence.cash_penalties.at(8).violation_base == 600 && saved_sequence.cash_penalties.at(8).abandon == 0);
    assert(!saved_sequence.cash_penalties.at(8).tenfold_volume && saved_sequence.cash_penalties.at(8).maximum == 2500);
    assert(!saved_sequence.cash_penalties.at(0).violation_base && saved_sequence.cash_penalties.at(0).abandon == 50);
    const auto& growth = job_penalty_settings[1];
    assert(parse_job_penalty_setting("0.01", growth) == 0.01 && parse_job_penalty_setting("2.5", growth) == 2.5);
    assert(!parse_job_penalty_setting("0", growth) && !parse_job_penalty_setting("10001", growth));
    assert(parse_mission_cash_penalty(" 100000 ") == 100'000 && parse_mission_cash_penalty("0") == 0);
    assert(!parse_mission_cash_penalty("100001") && !parse_mission_cash_penalty("-1") &&
           !parse_mission_cash_penalty("1.5") && !parse_mission_cash_penalty(""));

    reopened.set_missions({4, 8, 0}, 4);
    toggle_offer = true;
    reopened.draw();
    toggle_offer = true;
    reopened.draw();
    assert(!sequential.dynamic_ids.count(4) && sequential.prerequisites.at(4) == MissionIds({0, 8}));
    reopened.set_missions({4, 0}, 4);
    reopened.draw();
    frame.settings->saving.wait();
    const auto pruned_sequence = load_offer_file(physical_sidecar);
    assert((pruned_sequence.prerequisites == MissionPrerequisites{{4, {0}}}));
    assert((pruned_sequence.parcel_purchase_unlocks == std::map<int, int>{{4, 31}}));
    assert(pruned_sequence.job_penalties.tenfold_volume == 2.5);
    assert(pruned_sequence.reputation.size() == 1 && pruned_sequence.reputation.at(4).required == 25);
    assert(pruned_sequence.cash_penalties.size() == 2 && !pruned_sequence.cash_penalties.count(8));

    const auto legacy_penalty_path = parent / L"legacy-job-penalty.toml";
    {
        std::ofstream legacy_file(legacy_penalty_path);
        legacy_file << "format = 1\ndynamic_mission_ids = [4]\n"
                       "[job_submission_penalty]\nminimum = 75\nper_cubic_metre = 200\nmaximum = 1500\n"
                       "[mission_cash_penalties.4]\nviolations = 125\nabandon = 50\n";
    }
    const auto migrated = load_offer_file(legacy_penalty_path);
    assert(migrated.job_penalties.base == 75 && migrated.job_penalties.tenfold_volume == 4 &&
           migrated.job_penalties.maximum == 1500);
    assert(migrated.cash_penalties.at(4).violation_base == 125 && migrated.cash_penalties.at(4).abandon == 50);
    assert(!migrated.cash_penalties.at(4).tenfold_volume && !migrated.cash_penalties.at(4).maximum);
    save_offer_file(legacy_penalty_path, migrated);
    assert(load_offer_file(legacy_penalty_path).job_penalties.base == 75);
    auto cleared = saved_sequence;
    cleared.cash_penalties.at(4).tenfold_volume.reset();
    cleared.cash_penalties.at(4).maximum.reset();
    save_offer_file(legacy_penalty_path, cleared);
    const auto inherited = load_offer_file(legacy_penalty_path);
    const auto inherited_rates = submission_penalty_rates(inherited.job_penalties, inherited.cash_penalties.at(4));
    assert(inherited_rates.tenfold_volume == 2.5 && inherited_rates.maximum == 900);
    fs::remove(legacy_penalty_path);

    OfferFile legacy_pair{{8}, {}, {8}, {}, {{0, 8}, {4, 8}}};
    assert(set_mission_prerequisite(legacy_pair, 8, 4, false));
    assert((legacy_pair.prerequisites == MissionPrerequisites{{8, {0}}}));
    assert(legacy_pair.unlock_rewards.empty() && !legacy_pair.api_unlock_ids.count(8));

    FakeSite other(home / L"data" / L"sites" / L"valley" / L"valley.toml");
    other.set_missions({0}, 0);
    other.draw();
    assert(!displayed_offer);
    fs::remove(physical_sidecar);
    fs::remove(parent);
    fs::remove(parent.parent_path());
    fs::remove(parent.parent_path().parent_path());
    fs::remove(home / L"Dirt Town");
    fs::remove(home);
    std::cout << "Editor defaults, requirements, locked offers, unlock rewards, sidecar reload, reorder, and deletion passed.\n";
}
