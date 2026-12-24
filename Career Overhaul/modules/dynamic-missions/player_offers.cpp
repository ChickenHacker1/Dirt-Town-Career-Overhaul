#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "player_offers.hpp"
#include "../save-manager/package/save_manager/save_manager_api.h"
#include "land_ownership.hpp"
#include "job_penalties.hpp"
#include "native_site.hpp"
#include "offer_details.hpp"
#include "package/dynamic_missions/dynamic_missions_api.h"
#include "../cash-control/package/cash_control/cash_control_api.h"
#include "installed_sizes.hpp"
#include "../../shared-gui/gui.hpp"
#include "../../shared-gui/new_save_client.hpp"
#include "../../shared-gui/paper_pager.hpp"
#include "../paid-vehicles/package/paid_vehicles/paid_vehicles_api.h"

#include <toml.hpp>

#include <algorithm>
#include <atomic>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstring>
#include <fstream>
#include <intrin.h>
#include <mutex>
#include <new>
#include <random>

namespace dynamic_missions {
namespace {

constexpr char mod_id[] = "dynamic_missions";
constexpr char mission_land_setting[] = "enable mission land ownership";
constexpr uintptr_t jobs_enabled_offset = 0x5F34;
constexpr uintptr_t task_progress_offset = 0x16818;
constexpr uintptr_t completed_missions_offset = 0x2408;
constexpr uintptr_t mission_balance_offset = 0x114D0;
constexpr uintptr_t editor_mode_offset = 0x10740;
constexpr uintptr_t read_only_offset = 0x163BA;
constexpr uintptr_t online_offset = 0x163B8;
constexpr uintptr_t host_offset = 0x15B39;
constexpr uint32_t mission_update = 0xE97740;
constexpr uint32_t load_mission_call = 0xFCF1CD;
constexpr uint32_t tick_mission_call = 0x11B0B16;
constexpr uint32_t credit_task_rva = 0xE7CFB0;
constexpr uint32_t credit_queued_task_call = 0xE7E2B5;
constexpr uint32_t credit_loaded_task_call = 0xE97986;
constexpr uint32_t credit_updated_task_call = 0xE9A6E6;
constexpr uint32_t level_markers_call = 0xEACED6;
constexpr uint32_t level_markers_rva = 0xF077E0;
constexpr uint32_t pause_menu_call = 0x12BA003;
constexpr uint32_t pause_menu = 0x12B2A30;
constexpr uint32_t empty_jobs_text_call = 0x12B49E4;
constexpr uint32_t tracking_help_text_call = 0x12B5E49;
constexpr uint32_t paper_text = 0x133C3B0;
constexpr uint32_t empty_jobs_height_call = 0x12B49EE;
constexpr uint32_t tracking_help_height_call = 0x12B5E53;
constexpr uint32_t paper_font_height = 0x133C160;
// The native menu multiplies these two font-height results before reserving
// vertical space for the Jobs text.
constexpr float empty_jobs_line_spacing = 1.4f;
constexpr float tracking_help_line_spacing = 1.3f;
constexpr uint32_t hud_detail_call = 0x9749FA;
constexpr uint32_t hud_detail = 0x1284000;
constexpr uint32_t native_tracker_call = 0x97F31C;
constexpr uint32_t native_tracker = 0x130E040;
constexpr uint32_t native_tracker_wrap_call = 0x130E20F;
constexpr uint32_t push_text_wrap = 0x1842F80;
constexpr uintptr_t tracker_site_offset = 0x5EA8;
constexpr uintptr_t hide_hud_rva = 0x1D296B0;
// The HUD branch now reads settings + 0x5F into R15B. Only the other two flags are on the stack.
constexpr uintptr_t hud_visible_rva = 0x2095FBF;
constexpr uintptr_t hud_obscured_slot = 0xAAD;
constexpr uintptr_t job_tracker_visible_slot = 0xAB3;
constexpr std::string_view decision_prefix = "dynamic_missions:2:";
constexpr std::string_view decision_header = "dynamic_missions:2:decisions";
// Older checkpoints implicitly use contracts. Only the opt-out needs a record.
constexpr std::string_view vanilla_defaults = "dynamic_missions:2:default_contracts:0";
constexpr std::string_view legacy_decision_prefix = "dynamic_missions:1:";
constexpr std::string_view pacing_prefix = "dynamic_missions:2:offer_pacing:";
constexpr std::string_view parcel_purchase_prefix = "dynamic_missions:2:parcel_purchase:";
constexpr std::string_view job_inspection_prefix = "dynamic_missions:2:job_inspection:";
constexpr std::string_view reputation_award_prefix = "dynamic_missions:2:reputation:";
constexpr std::string_view reputation_loss_prefix = "dynamic_missions:2:reputation_loss:";
constexpr uint32_t milliseconds_per_second = 1000;
constexpr uint32_t normal_offer_rate = 4;
constexpr uint32_t debug_offer_multiplier = 10;
constexpr uint32_t max_pacing_work = 120 * milliseconds_per_second * normal_offer_rate;
constexpr char missing_equipment_note[] = "Required equipment missing";

enum class Phase { locked, pending, accepted, rejected, waiting_for_equipment, queued, abandoned, unlocked_regular };
enum class VehicleAction { ready, pending, skipped };
enum class Submission { legacy, required, submitted };
struct SavedDecision {
    Phase phase;
    std::optional<double> actual_payout;
    VehicleAction vehicle_action = VehicleAction::ready;
    Submission submission = Submission::legacy;

    SavedDecision(Phase phase, std::optional<double> payout = std::nullopt)
        : phase(phase), actual_payout(payout) {}

    bool operator==(const SavedDecision& other) const {
        return phase == other.phase && actual_payout == other.actual_payout && vehicle_action == other.vehicle_action &&
            submission == other.submission;
    }
};
using SavedDecisions = std::map<int, SavedDecision>;
using ReputationAwards = std::map<int, int>;
using ReputationLosses = std::map<int, int>;

struct ReputationLoss {
    int mission;
    int points;
};

struct OfferDescription {
    std::string title;
    std::string brief;
    bool starts_locked = false;
    RequirementOverrides requirements;
    std::optional<MissionVehicle> vehicle;
    bool scheduled_unlock = false;
};

struct LoadedOffers {
    std::map<int, OfferDescription> descriptions;
    MissionUnlockRewards unlock_rewards;
    bool debug_fast_offers = false;
    std::map<std::string, LO_Point, std::less<>> authored_machines;
    MissionPrerequisites prerequisites;
    MissionIds locked_regular;
    std::map<int, int> parcel_purchase_unlocks;
    JobPenaltyRates job_penalties;
    bool reputation_enabled = false;
    std::map<int, MissionReputation> reputation;
    ReputationPenalties reputation_penalties;
    std::map<int, MissionCashPenalties> cash_penalties;
    MissionIds default_contracts;
    MissionIds vanilla_ids;
    std::string configuration_error;
    bool invalid_rules = false;
};

enum class EquipmentMatch { unverified, missing, supplied, owned };

struct EquipmentRequirement {
    std::string label;
    std::string model;
    VehicleCategory category = VehicleCategory::none;
    VehicleSizeRange range;
    EquipmentMatch match = EquipmentMatch::unverified;
};

struct Offer {
    std::string title;
    Phase phase = Phase::pending;
    std::string brief;
    std::vector<EquipmentRequirement> equipment;
    bool unresolved = false;
    bool can_accept = true;
    std::optional<MissionVehicle> vehicle;
    bool scheduled_unlock = false;
    std::string site_resources;
};

struct MarketVehicle {
    std::string id;
    VehicleCategory category;
    bool owned;
    bool affordable;
    bool stock;
};

struct EquipmentAccess {
    bool can_offer;
    bool can_accept;
};

struct PacingSample {
    uint32_t tick;
    ULONGLONG time;
};

enum class Role { solo, host, guest, unknown };

Role current_role(uintptr_t site) {
    uint8_t online = 0, host = 0;
    if (!site || !read_game(site + online_offset, online)) return Role::unknown;
    if (!online) return Role::solo;
    if (!read_game(site + host_offset, host)) return Role::unknown;
    return host ? Role::host : Role::guest;
}

struct Session {
    uintptr_t site = 0;
    Role network_role = Role::solo;
    bool default_contracts = true;
    MissionIds vanilla_ids;
    bool has_paid_vehicles = false;
    bool debug_fast_offers = false;
    JobPenaltyRates job_penalties;
    bool reputation_enabled = false;
    std::map<int, MissionReputation> reputation;
    ReputationPenalties reputation_penalties;
    std::map<int, MissionCashPenalties> cash_penalties;
    ReputationAwards reputation_awards;
    ReputationLosses reputation_losses;
    uint64_t reputation_points = 0;
    std::future<LoadedOffers> loading;
    std::map<int, Offer> offers;
    MissionUnlockRewards unlock_rewards;
    MissionPrerequisites prerequisites;
    MissionIds locked_regular;
    MissionIds progression_sources;
    std::map<int, int> parcel_purchase_unlocks;
    std::set<int> purchased_parcels;
    const LO_Api* land_purchases = nullptr;
    const LO_ApiV11* pending_purchase_history = nullptr;
    uint64_t purchase_subscription = 0;
    uintptr_t purchase_generation = 0;
    SavedDecisions saved_decisions;
    bool offers_ready = false;
    bool rules_failed = false;
    std::optional<uint32_t> preview_tick;
    ObjectivePreviews objective_previews;
    fs::path mods_folder;
    VehicleIds measured_models;
    std::future<std::map<std::string, VehicleMeasurement, std::less<>>> loading_measurements;
    std::map<std::string, VehicleMeasurement, std::less<>> measurements;
    ULONGLONG next_equipment_check = 0;
    std::optional<PacingSample> last_pacing_sample;
    std::optional<uint32_t> remaining_pacing_work;
    std::optional<uint32_t> vehicle_tick;
    struct DeliveryRetry {
        ULONGLONG due;
        bool spawned;
    };
    std::map<int, DeliveryRetry> delivery_retries;
    std::set<std::pair<std::string, std::string>> vehicle_loans;
    std::map<std::string, LO_Point, std::less<>> authored_machines;
    std::vector<LO_WorkArea> published_work;
    const LO_ApiV6* job_land = nullptr;
    std::vector<LO_JobArea> published_job_work;
    MissionIds inspection_jobs;
};

struct PendingOfferRow {
    int id;
    std::string title;
    std::string brief;
    std::string payout;
    int reward;
    int abandon_rep;
    int violation_rep;
    int abandon_fee;
    std::string fine;
    std::vector<ObjectiveLine> objectives;
    const char* blocked_reason;
    std::vector<EquipmentRequirement> equipment;
    std::string provided_model;
    std::string site_resources;
};

struct ActiveJobRow {
    int id;
    std::string title;
    bool ready_to_submit = false;
    bool contract = true;
    bool waiting_for_vehicle = false;
    bool delivery_failed = false;
};

struct AbandonReview {
    uintptr_t site;
    ActiveJobRow job;
};

struct JobInspectionReview {
    uintptr_t site;
    int mission;
    LO_Result result;
    std::vector<LO_JobRepair> repairs;
    int64_t penalty = 0;
    bool read_only = false;
    int reputation_penalty = 0;
    int reputation_lost = 0;
    bool can_confirm_violations = false;
};

const MLApi* api;
// Gameplay starts only on Save Manager's launch notification.
bool hooks_ready = false;
const SMApi* save_manager = nullptr;
std::atomic<bool> enabled{false};

struct MissionDraft {
    int32_t default_contracts = 1;
    bool used = false;
};

const DTNewSaveProvider mission_provider{
    DT_NEW_SAVE_V1, sizeof(DTNewSaveProvider), mod_id, "Dynamic Missions",
    [](const wchar_t*) -> void* { return new (std::nothrow) MissionDraft{}; },
    [](void* data, const DTNewSaveWidgets* ui) -> int32_t {
        if (!data || !ui || ui->size < offsetof(DTNewSaveWidgets, text_field) || !ui->checkbox) return 1;
        ui->checkbox("Default to contract jobs", &static_cast<MissionDraft*>(data)->default_contracts);
        if (ui->size >= offsetof(DTNewSaveWidgets, begin_settings) && ui->tooltip)
            ui->tooltip("Gradually offer unconfigured jobs as contracts. Turn off for vanilla jobs. Map rules still apply.");
        return 1;
    },
    [](void* data) { delete static_cast<MissionDraft*>(data); },
    nullptr, nullptr
};

bool launch_default_contracts(bool saved) {
    auto* draft = static_cast<MissionDraft*>(framework::gui::new_save::launch_settings(mod_id));
    if (!draft || std::exchange(draft->used, true)) return saved;
    return draft->default_contracts != 0;
}

std::atomic<bool> payout_tracking_installed{false};
std::atomic<bool> pending_tracker_installed{false};
std::mutex session_mutex;
Session session;
uintptr_t next_purchase_generation = 0;
thread_local uintptr_t pause_site = 0;
thread_local const std::vector<ActiveJobRow>* pause_active_jobs = nullptr;
thread_local std::optional<AbandonReview> abandon_review;
thread_local std::optional<JobInspectionReview> inspection_review;
thread_local std::optional<int> requested_submission;
thread_local bool refresh_job_access_after_pause = false;
thread_local float offer_list_height = 0.0f;
struct JobsSelection {
    int offer = -1;
    size_t page = 0;
    int active = -1;
};
thread_local JobsSelection jobs_selection;
thread_local const char* tracker_pending_text = nullptr;
thread_local bool tracker_header_drawn = false;
thread_local MLImGui& frame_gui = game_frame_gui;

void* original_load;
void* original_tick;
void* original_credit_queued;
void* original_credit_loaded;
void* original_credit_updated;
void* original_level_markers;
void* original_pause;
void* original_empty_text;
void* original_tracking_help;
void* original_empty_jobs_height;
void* original_tracking_help_height;
void* original_hud_detail;
void* original_native_tracker;
void* original_native_tracker_wrap;

using MissionUpdate = void (*)(uintptr_t);
using PauseMenu = int (*)(uintptr_t, unsigned, uintptr_t, bool, unsigned, unsigned,
                          uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, bool,
                          uintptr_t, uintptr_t, unsigned, uintptr_t);
using PaperText = void (*)(uintptr_t, unsigned, uint64_t, const char*, float, unsigned);
using PaperFontHeight = float (*)(unsigned);
using HudDetail = void (*)(uintptr_t, bool);
using NativeTracker = __m128 (*)(uintptr_t, bool, uintptr_t, uintptr_t, uintptr_t, float, uintptr_t, uintptr_t,
                                 const NativeRange*);
struct NativeString { const char* data; size_t size; char storage[16]; };

bool starts_with(std::string_view text, std::string_view prefix) {
    return text.substr(0, prefix.size()) == prefix;
}

void decode_decision(std::string_view encoded, SavedDecisions& decisions) {
    const auto separator = encoded.find(':');
    if (separator == std::string_view::npos) return;
    int id = -1;
    const auto end = encoded.data() + separator;
    const auto parsed = std::from_chars(encoded.data(), end, id);
    if (parsed.ec != std::errc{} || parsed.ptr != end || id < 0) return;
    const auto phase = encoded.substr(separator + 1);
    const auto entry = decisions.try_emplace(id, Phase::locked).first;
    auto& decision = entry->second;
    if (phase == "accepted") {
        if (decision.phase != Phase::abandoned) decision.phase = Phase::accepted;
    } else if (phase == "rejected") {
        if (decision.phase != Phase::accepted && decision.phase != Phase::abandoned) decision.phase = Phase::rejected;
    } else if (phase == "abandoned") {
        decision.phase = Phase::abandoned;
    } else if (phase == "unlocked") {
        if (decision.phase == Phase::locked || decision.phase == Phase::queued) decision.phase = Phase::pending;
    } else if (phase == "unlocked_queued") {
        if (decision.phase == Phase::locked) decision.phase = Phase::queued;
    } else if (phase == "unlocked_regular") {
        if (decision.phase == Phase::locked) decision.phase = Phase::unlocked_regular;
    } else if (phase == "vehicle_pending") {
        if (decision.vehicle_action != VehicleAction::skipped) decision.vehicle_action = VehicleAction::pending;
    } else if (phase == "vehicle_skipped") {
        decision.vehicle_action = VehicleAction::skipped;
    } else if (phase == "awaiting_submission") {
        if (decision.submission == Submission::legacy) decision.submission = Submission::required;
    } else if (phase == "submitted") {
        decision.submission = Submission::submitted;
    } else if (starts_with(phase, "payout:")) {
        const auto amount = phase.substr(7);
        double value = 0.0;
        const auto parsed_amount = std::from_chars(amount.data(), amount.data() + amount.size(), value);
        if (parsed_amount.ec == std::errc{} && parsed_amount.ptr == amount.data() + amount.size() &&
            std::isfinite(value) && value >= 0.0)
            decision.actual_payout = value;
    }
}

struct SaveOfferStrings {
    SavedDecisions decisions;
    std::optional<uint32_t> pacing_work;
    std::set<int> purchased_parcels;
    MissionIds inspection_jobs;
    ReputationAwards reputation_awards;
    ReputationLosses reputation_losses;
    bool default_contracts = true;
};

SaveOfferStrings read_save_decisions(const std::vector<std::string_view>& strings, std::string_view site_name) {
    SaveOfferStrings result;
    SavedDecisions legacy;
    bool has_header = false;
    const auto previous_prefix = std::string(legacy_decision_prefix) + std::string(site_name) + ':';
    for (const auto text : strings) {
        if (starts_with(text, decision_prefix)) {
            if (text == decision_header) has_header = true;
            else if (text == vanilla_defaults) result.default_contracts = false;
            else if (starts_with(text, pacing_prefix)) {
                const auto encoded = text.substr(pacing_prefix.size());
                const auto end = encoded.data() + encoded.size();
                uint32_t work = 0;
                const auto parsed = std::from_chars(encoded.data(), end, work);
                if (parsed.ec == std::errc{} && parsed.ptr == end && work > 0 && work <= max_pacing_work)
                    result.pacing_work = work;
            } else if (starts_with(text, parcel_purchase_prefix)) {
                const auto encoded = text.substr(parcel_purchase_prefix.size());
                const auto end = encoded.data() + encoded.size();
                int parcel = 0;
                const auto parsed = std::from_chars(encoded.data(), end, parcel);
                if (parsed.ec == std::errc{} && parsed.ptr == end && parcel > 0)
                    result.purchased_parcels.insert(parcel);
            } else if (starts_with(text, job_inspection_prefix)) {
                const auto encoded = text.substr(job_inspection_prefix.size());
                const auto end = encoded.data() + encoded.size();
                int mission = -1;
                const auto parsed = std::from_chars(encoded.data(), end, mission);
                if (parsed.ec == std::errc{} && parsed.ptr == end && mission >= 0)
                    result.inspection_jobs.insert(mission);
            } else if (starts_with(text, reputation_award_prefix) || starts_with(text, reputation_loss_prefix)) {
                const bool loss = starts_with(text, reputation_loss_prefix);
                const auto prefix = loss ? reputation_loss_prefix : reputation_award_prefix;
                const auto encoded = text.substr(prefix.size());
                const auto split = encoded.find(':');
                if (split == encoded.npos) continue;
                const auto middle = encoded.data() + split;
                const auto end = encoded.data() + encoded.size();
                int mission = -1;
                int points = -1;
                const auto id = std::from_chars(encoded.data(), middle, mission);
                const auto amount = std::from_chars(middle + 1, end, points);
                if (id.ec == std::errc{} && id.ptr == middle && mission >= 0 &&
                    amount.ec == std::errc{} && amount.ptr == end && points >= 0 && points <= max_mission_reputation)
                    (loss ? result.reputation_losses : result.reputation_awards).try_emplace(mission, points);
            } else decode_decision(text.substr(decision_prefix.size()), result.decisions);
        } else if (starts_with(text, legacy_decision_prefix)) {
            if (!site_name.empty() && starts_with(text, previous_prefix)) decode_decision(text.substr(previous_prefix.size()), legacy);
        }
    }
    if (!has_header) {
        result.default_contracts = true;
        result.decisions = std::move(legacy);
        result.pacing_work.reset();
        result.purchased_parcels.clear();
        result.inspection_jobs.clear();
        result.reputation_awards.clear();
        result.reputation_losses.clear();
    }
    for (auto it = result.decisions.begin(); it != result.decisions.end();) {
        if (it->second.phase == Phase::locked) {
            it = result.decisions.erase(it);
            continue;
        }
        if (it->second.phase != Phase::accepted) {
            it->second.vehicle_action = VehicleAction::ready;
            it->second.submission = Submission::legacy;
            if (it->second.phase != Phase::abandoned) it->second.actual_payout.reset();
        }
        ++it;
    }
    return result;
}

std::optional<LO_Point> authored_point(const toml::table& row) {
    const auto x = row["x"].value<double>();
    const auto z = row["z"].value<double>();
    if (x && z && std::isfinite(*x) && std::isfinite(*z) &&
        std::abs(*x) <= 1e7 && std::abs(*z) <= 1e7) return LO_Point{*x, *z};
    return std::nullopt;
}

LoadedOffers load_offers(const fs::path& path, const MissionIds& ids, bool read_work_locations,
                         bool has_land_purchases = false, bool default_contracts = true) {
    LoadedOffers loaded;
    OfferFile offers;
    try {
        if (!path.empty()) offers = load_offer_file(checked_sidecar(path, local_sites_root()));
    } catch (const std::exception& error) {
        // Discard the whole invalid file, never a subset of its restrictions.
        loaded.configuration_error = error.what();
        loaded.invalid_rules = true;
    }
    prune_unlock_rewards(offers, ids);
    // Older maps may define rules for an ID without listing a contract flag.
    // A prerequisite reference alone does not configure the source job.
    MissionIds candidates;
    for (const int id : ids) {
        if (offers.dynamic_ids.count(id) || offers.regular_ids.count(id)) continue;
        if (default_contracts || offers.requirements.count(id) || offers.vehicles.count(id) ||
            offers.api_unlock_ids.count(id) || offers.unlock_rewards.count(id) || offers.prerequisites.count(id) ||
            offers.parcel_purchase_unlocks.count(id) || offers.reputation.count(id) || offers.cash_penalties.count(id))
            candidates.insert(id);
        else loaded.vanilla_ids.insert(id);
    }
    loaded.default_contracts = add_default_contracts(offers, candidates);
    loaded.unlock_rewards = std::move(offers.unlock_rewards);
    loaded.debug_fast_offers = offers.debug_fast_offers;
    loaded.prerequisites = std::move(offers.prerequisites);
    loaded.job_penalties = offers.job_penalties;
    loaded.cash_penalties = std::move(offers.cash_penalties);
    loaded.reputation_enabled = offers.reputation_enabled;
    if (loaded.reputation_enabled) {
        loaded.reputation = std::move(offers.reputation);
        loaded.reputation_penalties = offers.reputation_penalties;
    }
    const auto needs_reputation = [&](int id) {
        const auto rules = loaded.reputation.find(id);
        return rules != loaded.reputation.end() && rules->second.required > 0;
    };
    if (has_land_purchases) loaded.parcel_purchase_unlocks = std::move(offers.parcel_purchase_unlocks);
    for (const int id : ids) {
        if (!offers.dynamic_ids.count(id) && (offers.api_unlock_ids.count(id) || loaded.prerequisites.count(id) ||
                                             loaded.parcel_purchase_unlocks.count(id) || needs_reputation(id)))
            loaded.locked_regular.insert(id);
    }
    auto& descriptions = loaded.descriptions;
    for (const auto id : offers.dynamic_ids) {
        if (!ids.count(id)) continue;
        auto& description = descriptions[id];
        const bool unlocks_through_progress = loaded.prerequisites.count(id) || loaded.parcel_purchase_unlocks.count(id) ||
            needs_reputation(id);
        description.starts_locked = unlocks_through_progress || offers.api_unlock_ids.count(id) != 0;
        description.scheduled_unlock = unlocks_through_progress || offers.scheduled_unlock_ids.count(id) != 0;
        if (const auto fields = offers.requirements.find(id); fields != offers.requirements.end())
            description.requirements = fields->second;
        if (const auto vehicle = offers.vehicles.find(id); vehicle != offers.vehicles.end())
            description.vehicle = vehicle->second;
    }
    // Vanilla and other non-local sites use native text only. Never open a
    // companion file outside the profile's editable sites directory.
    if (path.empty() || (descriptions.empty() && !read_work_locations)) return loaded;
    toml::table site;
    try {
        std::ifstream file(path, std::ios::binary);
        if (!file) throw std::runtime_error("Cannot open the local site");
        site = toml::parse(file, path.u8string());
    } catch (const std::exception& error) {
        // Missing display metadata cannot undo valid mission rules.
        if (loaded.configuration_error.empty()) loaded.configuration_error = error.what();
    }
    if (read_work_locations) {
        for (const auto& [key, node] : site) {
            if (const auto* row = node.as_table()) {
                if (const auto point = authored_point(*row))
                    loaded.authored_machines.emplace(key.str(), *point);
            }
        }
    }
    if (const auto first = descriptions.find(0); first != descriptions.end()) {
        first->second.title = site["mission"]["title"].value_or(std::string{});
        first->second.brief = site["mission"]["brief"].value_or(std::string{});
    }
    std::map<int, std::string> task_names;
    if (const auto* recipe = site["recipe"].as_array()) {
        for (const auto& node : *recipe) {
            const auto* row = node.as_table();
            if (!row || (*row)["disabled"].value_or(false)) continue;
            const auto tool = (*row)["tool"].value_or(std::string_view{});
            if (read_work_locations && (tool == "machine" || tool == "spawn" || tool == "spawn_delete")) {
                const auto name = (*row)["name"].value_or((*row)["machine"].value_or(std::string{}));
                if (!name.empty()) {
                    if (tool == "spawn_delete") loaded.authored_machines.erase(name);
                    else if (const auto point = authored_point(*row))
                        loaded.authored_machines.insert_or_assign(name, *point);
                }
            }
            const auto id = (*row)["mission"].value_or(0);
            const auto description = descriptions.find(id);
            if (description == descriptions.end()) continue;
            if (tool == "mission_delete") {
                description->second.title.clear();
                description->second.brief.clear();
                task_names.erase(id);
            }
            if (tool == "mission_set" && (*row)["kind"].value_or(std::string_view{}) == "mission") {
                description->second.title = (*row)["title"].value_or(description->second.title);
                description->second.brief = (*row)["brief"].value_or(description->second.brief);
            }
            if (tool == "task_add" && !task_names.count(id)) {
                const auto kind = (*row)["kind"].value_or(std::string_view{});
                auto task = (*row)["name"].value_or(std::string{});
                if (kind == "level" && !task.empty()) task = "Level " + task;
                task_names.emplace(id, std::move(task));
            }
        }
    }
    for (auto& [id, description] : descriptions) {
        if (!description.title.empty()) continue;
        const auto task = task_names.find(id);
        if (task != task_names.end()) description.title = task->second;
    }
    return loaded;
}

HMODULE paid_vehicles_module() {
    auto module = GetModuleHandleW(L"paid_vehicles.dll");
    if (!module) module = GetModuleHandleW(L"paid_vehicles.1.dll");
    return module;
}

// The handshake can finish after terrain load. A disconnect must not turn
// a guest's copy of a hosted career into an authoritative solo session.
struct ManagedLaunch {
    std::string id;
    unsigned role = SM_UNKNOWN;
    bool ready = false;
    bool opened = false;
    bool defaults = true;
    std::optional<SaveOfferStrings> restored;
};
ManagedLaunch launch;

Role session_role(uintptr_t site) {
    if (!site || session.site != site || (!launch.id.empty() && !launch.ready)) return Role::unknown;
    const auto role = current_role(site);
    if (role == Role::guest || role == Role::host) session.network_role = role;
    return role == Role::solo ? session.network_role : role;
}

bool solo_session(uintptr_t site) {
    return session_role(site) == Role::solo;
}

void record_parcel_purchase(const LO_OwnershipChange* change, void* user) noexcept {
    if (!change || change->action != LO_BUY || !change->player_owned || change->id <= 0) return;
    try {
        const std::lock_guard lock(session_mutex);
        if (solo_session(change->site) && session.purchase_subscription &&
            session.purchase_generation == reinterpret_cast<uintptr_t>(user)) {
            session.purchased_parcels.insert(change->id);
        }
    } catch (const std::exception& error) {
        api->Log(mod_id, "Unable to record parcel purchase: %s", error.what());
    }
}

void reset_session() {
    if (session.purchase_subscription) session.land_purchases->unsubscribe(session.purchase_subscription);
    session = {};
    jobs_selection = {};
    abandon_review.reset();
    inspection_review.reset();
    requested_submission.reset();
    refresh_job_access_after_pause = false;
}

void begin_session(uintptr_t site, SavedDecisions saved = {}, std::optional<uint32_t> pacing_work = {},
                   bool has_paid_vehicles = paid_vehicles_module() != nullptr,
                   std::set<int> purchased_parcels = {}, const LO_ApiV5* land = land_ownership_api(),
                   MissionIds inspection_jobs = {}, ReputationAwards reputation_awards = {},
                   ReputationLosses reputation_losses = {}, bool default_contracts = true) {
    reset_session();
    session.site = site;
    session.default_contracts = default_contracts;
    session.has_paid_vehicles = has_paid_vehicles;
    const bool solo = solo_session(site);
    const auto path = local_site_path(site, local_sites_root());
    const auto ids = mission_ids(site);
    if (!ids) {
        session.rules_failed = true;
        return;
    }
    session.purchased_parcels = std::move(purchased_parcels);
    for (const auto& [id, points] : reputation_awards) session.reputation_points += static_cast<uint64_t>(points);
    for (const auto& [id, points] : reputation_losses)
        session.reputation_points -= (std::min)(session.reputation_points, static_cast<uint64_t>(points));
    session.reputation_awards = std::move(reputation_awards);
    session.reputation_losses = std::move(reputation_losses);
    for (const int id : inspection_jobs)
        if (!solo || ids->count(id)) session.inspection_jobs.insert(id);
    session.saved_decisions = std::move(saved);
    session.remaining_pacing_work = pacing_work;
    if (ids->empty()) {
        session.offers_ready = true;
        return;
    }
    if (!path.empty()) session.mods_folder = path.parent_path().parent_path().parent_path() / L"mods";
    session.land_purchases = solo ? land_purchase_api(land) : nullptr;
    if (session.land_purchases) {
        session.pending_purchase_history = land_history_api();
        session.purchase_generation = ++next_purchase_generation;
        session.purchase_subscription = session.land_purchases->subscribe(
            record_parcel_purchase, reinterpret_cast<void*>(session.purchase_generation));
        if (!session.purchase_subscription) api->Log(mod_id, "Unable to subscribe to Land Ownership purchases");
    }
    session.loading = run_on_worker([path, ids = *ids, default_contracts, read_work_locations = land != nullptr,
                                     has_land_purchases = session.purchase_subscription != 0 || !solo] {
        return load_offers(path, ids, read_work_locations, has_land_purchases, default_contracts);
    });
}

size_t pending_count() {
    size_t count = 0;
    for (const auto& [id, offer] : session.offers)
        if (offer.phase == Phase::pending) ++count;
    return count;
}

std::string pending_label(size_t count) {
    return std::to_string(count) + (count == 1 ? " pending job available" : " pending jobs available");
}

bool requires_equipment(const Offer& offer) {
    return offer.unresolved || !offer.equipment.empty();
}

std::string size_bound(double value) {
    char buffer[32];
    const auto result = std::to_chars(std::begin(buffer), std::end(buffer), value);
    return std::string(buffer, result.ptr);
}

std::string equipment_label(const VehicleCategorySpec& spec, const VehicleSizeRange& range) {
    std::string label = spec.label;
    if (!spec.size_label || (!range.minimum && !range.maximum)) return label;
    label += std::string(" — ") + spec.size_label + ": ";
    if (!range.minimum) return label + "up to " + size_bound(*range.maximum);
    if (!range.maximum) return label + "at least " + size_bound(*range.minimum);
    label += size_bound(*range.minimum);
    if (range.minimum != range.maximum) label += " to " + size_bound(*range.maximum);
    return label;
}

void resolve_requirements(Offer& offer, int id, RequirementOverrides fields) {
    // Authored instructions are useful even with no equipment checks or vehicle provider.
    if (fields.site_resources && fields.site_resources->find_first_not_of(" \t\r\n") != std::string::npos)
        offer.site_resources = std::move(*fields.site_resources);
    if (fields.required_vehicles && (!fields.required_vehicles->empty() || !fields.vehicle_categories)) {
        for (const auto& model : *fields.required_vehicles)
            offer.equipment.push_back({model, model});
        return;
    }
    if (fields.vehicle_categories && fields.vehicle_categories->empty()) return;
    const auto tasks = mission_tasks(session.site, id);
    const auto suggestions = tasks ? suggest_requirements(*tasks) : RequirementSuggestions{};
    const auto& categories = fields.vehicle_categories ? *fields.vehicle_categories : suggestions.vehicle_categories;
    for (const auto& spec : vehicle_categories) {
        const auto limits = categories.find(spec.category);
        if (limits == categories.end()) continue;
        const auto estimate = suggestions.size_estimates.find(spec.category);
        const auto range = limits->second.value_or(estimate == suggestions.size_estimates.end()
            ? VehicleSizeRange{} : estimate->second);
        offer.equipment.push_back({equipment_label(spec, range), {}, spec.category, range});
    }
    offer.unresolved = !fields.vehicle_categories &&
        (!tasks || suggestions.incomplete_objective ||
         (fields.legacy_equipment_note && !fields.legacy_equipment_note->empty() && offer.equipment.empty()));
}

std::optional<MissionIds> completed_offer_ids(uintptr_t site, bool require_all = false, bool native = false);

std::string native_mission_text(uintptr_t address) {
    NativeString text{};
    if (!read_game(address, text) || !text.size || text.size > 4096) return {};
    std::string result(text.size, '\0');
    if (!copy_from_game(reinterpret_cast<uintptr_t>(text.data), result.data(), result.size())) return {};
    return result;
}

void fill_missing_descriptions(uintptr_t site, LoadedOffers& loaded) {
    const auto missions = native_range(site + site_missions_offset, mission_stride);
    if (!missions || loaded.descriptions.empty()) return;
    for (auto mission = missions->first; mission < missions->end(mission_stride); mission += mission_stride) {
        int id = -1;
        if (!read_game(mission + mission_id_offset, id)) continue;
        const auto entry = loaded.descriptions.find(id);
        if (entry == loaded.descriptions.end()) continue;
        auto& description = entry->second;
        if (description.title.empty()) description.title = native_mission_text(mission + mission_title_offset);
        if (description.brief.empty()) description.brief = native_mission_text(mission + mission_brief_offset);
    }
}

void update_offers() {
    if (session.loading.valid() &&
        session.loading.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        try {
            auto loaded = session.loading.get();
            const bool solo = solo_session(session.site);
            fill_missing_descriptions(session.site, loaded);
            if (!loaded.configuration_error.empty() && api) {
                if (api->Log) api->Log(mod_id, "Mission configuration unavailable: %s", loaded.configuration_error.c_str());
                if (solo && api->Toast) api->Toast(loaded.invalid_rules
                    ? (session.default_contracts ? "Mission settings unavailable. Using contracts without requirements."
                                                 : "Mission settings unavailable. Using vanilla jobs.")
                    : "Some site details could not be read. Keeping the saved mission rules.");
            }
            const auto completed = loaded.default_contracts.empty() ? std::nullopt :
                completed_offer_ids(session.site, false, true);
            session.vanilla_ids = std::move(loaded.vanilla_ids);
            session.job_penalties = loaded.job_penalties;
            session.cash_penalties = std::move(loaded.cash_penalties);
            session.reputation_enabled = loaded.reputation_enabled;
            session.reputation = std::move(loaded.reputation);
            session.reputation_penalties = loaded.reputation_penalties;
            session.debug_fast_offers = loaded.debug_fast_offers;
            session.authored_machines = std::move(loaded.authored_machines);
            for (const int id : loaded.locked_regular) {
                if (!session.saved_decisions.count(id)) session.locked_regular.insert(id);
            }
            for (auto& [id, description] : loaded.descriptions) {
                const auto saved = session.saved_decisions.find(id);
                // A native job finished before this mod was enabled must not be offered again.
                if (loaded.default_contracts.count(id) && completed && completed->count(id) &&
                    (saved == session.saved_decisions.end() || saved->second.phase == Phase::unlocked_regular)) continue;
                if (description.title.empty()) description.title = "Mission " + std::to_string(id);
                Offer offer{std::move(description.title), description.starts_locked ? Phase::locked : Phase::queued,
                            std::move(description.brief)};
                offer.vehicle = std::move(description.vehicle);
                offer.scheduled_unlock = description.scheduled_unlock;
                resolve_requirements(offer, id, std::move(description.requirements));
                if (saved != session.saved_decisions.end()) {
                    if (solo && saved->second.phase == Phase::unlocked_regular) saved->second.phase = Phase::queued;
                    offer.phase = saved->second.phase;
                    if (solo && !session.has_paid_vehicles && saved->second.vehicle_action == VehicleAction::pending)
                        saved->second.vehicle_action = VehicleAction::skipped;
                }
                if (session.has_paid_vehicles && requires_equipment(offer)) {
                    offer.can_accept = false;
                    if (offer.phase == Phase::queued) offer.phase = Phase::waiting_for_equipment;
                }
                session.offers.emplace(id, std::move(offer));
            }
            session.unlock_rewards = std::move(loaded.unlock_rewards);
            session.prerequisites = std::move(loaded.prerequisites);
            for (const auto& link : session.unlock_rewards) session.progression_sources.insert(link.first);
            for (const auto& link : session.prerequisites)
                session.progression_sources.insert(link.second.begin(), link.second.end());
            session.parcel_purchase_unlocks = std::move(loaded.parcel_purchase_unlocks);
            session.offers_ready = true;
            const auto pending = pending_count();
            if (solo && pending && !pending_tracker_installed.load()) api->Toast(pending_label(pending).c_str());
        } catch (const std::exception& error) {
            session.rules_failed = true;
            if (api && api->Log) api->Log(mod_id, "Unable to load site offer: %s", error.what());
        }
    }
}

const PVOwnershipApi* paid_vehicles_api() {
    const auto module = paid_vehicles_module();
    if (!module) return nullptr;
    const auto get_api = reinterpret_cast<PVGetOwnershipApiFn>(GetProcAddress(module, "PVGetOwnershipApi"));
    const auto* market = get_api ? get_api(PV_OWNERSHIP_API_V1) : nullptr;
    return market && market->version == PV_OWNERSHIP_API_V1 && market->size >= sizeof(PVOwnershipApi) &&
           market->visit_vehicles ? market : nullptr;
}

const PVPlacedVehicleApi* placed_vehicle_api() {
    const auto module = paid_vehicles_module();
    if (!module) return nullptr;
    const auto query = reinterpret_cast<PVGetPlacedVehicleApiFn>(GetProcAddress(module, "PVGetPlacedVehicleApi"));
    const auto* placed = query ? query(PV_PLACED_VEHICLE_API_V1) : nullptr;
    return placed && placed->version == PV_PLACED_VEHICLE_API_V1 && placed->size >= sizeof(PVPlacedVehicleApi) &&
           placed->available && placed->validate && placed->spawn && placed->set_access ? placed : nullptr;
}

std::string mission_vehicle_name(int id, const MissionVehicle& vehicle) {
    return vehicle.spawn ? "dm_" + std::to_string(id) : vehicle.existing_name;
}

int32_t mission_vehicle_status(uintptr_t site, int id, const MissionVehicle& vehicle,
                               const PVPlacedVehicleApi* placed) {
    if (!placed || !placed->available(site)) return PV_PLACED_VEHICLE_UNAVAILABLE;
    const auto name = mission_vehicle_name(id, vehicle);
    return placed->validate(site, vehicle.model.c_str(), name.c_str(), vehicle.spawn, vehicle.x, vehicle.z, vehicle.yaw);
}

std::optional<std::vector<MarketVehicle>> read_market(uintptr_t site, const PVOwnershipApi* market) {
    if (!market) return std::nullopt;
    std::vector<MarketVehicle> vehicles;
    const auto collect = [](const PVVehicleOffer* offer, void* user) {
        auto& list = *static_cast<std::vector<MarketVehicle>*>(user);
        list.push_back({offer->item_id, vehicle_category(offer->category), offer->owned != 0,
                        offer->affordable != 0, offer->stock != 0});
    };
    if (market->visit_vehicles(site, collect, &vehicles) != PV_VISIT_OK) return std::nullopt;
    return vehicles;
}

void update_measurements(const std::vector<MarketVehicle>& vehicles) {
    if (session.loading_measurements.valid()) {
        if (session.loading_measurements.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        session.measurements = session.loading_measurements.get();
    }
    VehicleIds mods;
    for (const auto& vehicle : vehicles) {
        if (!vehicle.stock) mods.insert(vehicle.id);
    }
    if (mods == session.measured_models) return;
    session.loading_measurements = run_on_worker([path = session.mods_folder, mods] {
        return installed_sizes(path, mods);
    });
    session.measured_models = std::move(mods);
    session.measurements.clear();
}

std::optional<VehicleMeasurement> measurement_for(const MarketVehicle& vehicle) {
    if (vehicle.stock) return stock_vehicle_measurement(vehicle.id);
    const auto found = session.measurements.find(vehicle.id);
    return found == session.measurements.end() ? std::nullopt : std::optional{found->second};
}

bool matches_requirement(const EquipmentRequirement& requirement, const MarketVehicle& vehicle) {
    if (!requirement.model.empty()) return requirement.model == vehicle.id;
    const auto measured = measurement_for(vehicle);
    const auto category = measured ? vehicle_category(measured->category) : vehicle.category;
    if (category != requirement.category) return false;
    const auto& [minimum, maximum] = requirement.range;
    if (!minimum && !maximum) return true;
    if (!measured) return false;
    const auto size = match_size(measured->size);
    return (!minimum || size >= *minimum) && (!maximum || size <= *maximum);
}

EquipmentAccess equipment_access(Offer& offer, const std::vector<MarketVehicle>* market,
                                 std::string_view supplied = {}) {
    if (!market) {
        for (auto& requirement : offer.equipment) requirement.match = EquipmentMatch::unverified;
        return {false, false};
    }
    EquipmentAccess access{!requires_equipment(offer), true};
    for (auto& requirement : offer.equipment) {
        requirement.match = EquipmentMatch::missing;
        for (const auto& vehicle : *market) {
            if (!matches_requirement(requirement, vehicle)) continue;
            access.can_offer |= vehicle.affordable || vehicle.owned || vehicle.id == supplied;
            if (vehicle.owned) {
                requirement.match = EquipmentMatch::owned;
                break;
            }
            if (vehicle.id == supplied) requirement.match = EquipmentMatch::supplied;
        }
        access.can_accept &= requirement.match != EquipmentMatch::missing;
    }
    return offer.unresolved ? EquipmentAccess{false, false} : access;
}

void refresh_equipment_offers(uintptr_t site, const PVOwnershipApi* market) {
    if (!solo_session(site) || !session.has_paid_vehicles) return;
    const auto vehicles = read_market(site, market);
    if (vehicles) update_measurements(*vehicles);
    for (auto& entry : session.offers) {
        auto& offer = entry.second;
        if (!requires_equipment(offer) || (offer.phase != Phase::waiting_for_equipment &&
            offer.phase != Phase::queued && offer.phase != Phase::pending)) continue;
        const std::string_view supplied = offer.vehicle && offer.vehicle->grant_access &&
                mission_vehicle_status(site, entry.first, *offer.vehicle, placed_vehicle_api()) == PV_PLACED_VEHICLE_OK
            ? std::string_view(offer.vehicle->model) : std::string_view{};
        const auto access = equipment_access(offer, vehicles ? &*vehicles : nullptr, supplied);
        offer.can_accept = access.can_accept;
        if (offer.phase != Phase::pending)
            offer.phase = access.can_offer ? Phase::queued : Phase::waiting_for_equipment;
    }
}

// Call with session_mutex held.
int32_t offer_session_status(uintptr_t site) {
    if (!enabled.load() || !solo_session(site)) return DM_RESULT_UNAVAILABLE;
    if (session.loading.valid()) return DM_RESULT_LOADING;
    return session.offers_ready ? DM_RESULT_OK : DM_RESULT_UNAVAILABLE;
}

// Both the API and mission rewards use the same save-backed unlock.
void unlock_locked_offer(int id, Offer& offer) {
    if (offer.phase != Phase::locked) return;
    if (offer.scheduled_unlock) {
        // Keep the earned unlock in the save while equipment and the draw determine its live phase.
        session.saved_decisions.insert_or_assign(id, SavedDecision{Phase::queued});
        offer.phase = session.has_paid_vehicles && requires_equipment(offer) ?
            Phase::waiting_for_equipment : Phase::queued;
    } else {
        session.saved_decisions.insert_or_assign(id, SavedDecision{Phase::pending});
        offer.phase = Phase::pending;
        session.preview_tick.reset();
    }
}

void unlock_regular_mission(int id) {
    session.saved_decisions.insert_or_assign(id, SavedDecision{Phase::unlocked_regular});
    session.locked_regular.erase(id);
}

bool mission_locked(int id) {
    if (session.locked_regular.count(id)) return true;
    const auto offer = session.offers.find(id);
    return offer != session.offers.end() && offer->second.phase == Phase::locked;
}

// Regular missions can still advance a solo career through native completion
// flags. Keep unrelated native jobs playable while the contract system is paused.
bool managed_online(int id) {
    return session.reputation_enabled || session.offers.count(id) || session.inspection_jobs.count(id) ||
        session.progression_sources.count(id) || session.saved_decisions.count(id);
}

bool has_visibility_rules() {
    return session.rules_failed || session.loading.valid() || !session.offers.empty() || !session.locked_regular.empty() ||
        (session.job_land && !session.inspection_jobs.empty()) ||
        (session.offers_ready && !solo_session(session.site));
}

bool sync_mission_land(uintptr_t site, const LO_ApiV6* available = land_job_api(), bool republish = false);

int32_t change_offer(uintptr_t site, int id, Phase target, const PVOwnershipApi* market = nullptr,
                     const PVPlacedVehicleApi* placed = nullptr) {
    const std::lock_guard lock(session_mutex);
    const auto status = offer_session_status(site);
    if (status != DM_RESULT_OK) return status;
    const auto offer = session.offers.find(id);
    if (offer == session.offers.end()) return DM_RESULT_UNKNOWN_OFFER;
    const auto current = offer->second.phase;
    if (current == Phase::waiting_for_equipment) return DM_RESULT_EQUIPMENT_REQUIRED;
    if (current == Phase::queued) return DM_RESULT_NOT_OFFERED;
    if (current == Phase::locked) return DM_RESULT_LOCKED;
    if (current != Phase::pending) return DM_RESULT_ALREADY_DECIDED;
    std::string_view supplied;
    const bool accepting = target == Phase::accepted;
    if (accepting && session.has_paid_vehicles && offer->second.vehicle) {
        if (!placed) placed = placed_vehicle_api();
        const auto& vehicle = *offer->second.vehicle;
        if (mission_vehicle_status(site, id, vehicle, placed) != PV_PLACED_VEHICLE_OK)
            return DM_RESULT_VEHICLE_UNAVAILABLE;
        if (vehicle.grant_access) supplied = vehicle.model;
    }
    if (accepting && session.has_paid_vehicles && requires_equipment(offer->second)) {
        const auto vehicles = read_market(site, market ? market : paid_vehicles_api());
        if (vehicles) update_measurements(*vehicles);
        offer->second.can_accept = equipment_access(offer->second, vehicles ? &*vehicles : nullptr, supplied).can_accept;
        if (!offer->second.can_accept) return DM_RESULT_EQUIPMENT_REQUIRED;
    }
    SavedDecision decision{target};
    if (accepting) decision.submission = Submission::required;
    if (accepting && payout_tracking_installed.load()) decision.actual_payout = 0.0;
    if (accepting && offer->second.vehicle)
        decision.vehicle_action = session.has_paid_vehicles ? VehicleAction::pending : VehicleAction::skipped;
    session.saved_decisions.insert_or_assign(id, decision);
    offer->second.phase = target;
    if (accepting && land_job_api()) {
        if (pause_site == site) refresh_job_access_after_pause = true;
        else sync_mission_land(site);
    }
    return DM_RESULT_OK;
}

bool waiting_for_vehicle(int id) {
    const auto saved = session.saved_decisions.find(id);
    const auto offer = session.offers.find(id);
    return saved != session.saved_decisions.end() && saved->second.phase == Phase::accepted &&
           saved->second.vehicle_action == VehicleAction::pending &&
           offer != session.offers.end() && offer->second.vehicle.has_value();
}

bool needs_submission(int id) {
    const auto decision = session.saved_decisions.find(id);
    if (decision != session.saved_decisions.end() && decision->second.phase == Phase::accepted) {
        if (decision->second.submission == Submission::required) return true;
        if (decision->second.submission == Submission::submitted) return false;
    }
    return session.job_land && session.inspection_jobs.count(id);
}

std::optional<MissionIds> completed_offer_ids(uintptr_t site, bool require_all, bool native) {
    const auto missions = native_range(site + site_missions_offset, mission_stride);
    const auto completed = native_range(site + completed_missions_offset, 1);
    if (!missions || !completed) return std::nullopt;

    MissionIds ids;
    const auto mission_count = missions->count;
    const auto count = std::min(mission_count, completed->count);
    if (require_all && count != mission_count) return std::nullopt;
    if (!count) return ids;
    std::vector<uint8_t> flags(count);
    if (!copy_from_game(completed->first, flags.data(), flags.size())) return std::nullopt;
    for (size_t i = 0; i < count; ++i) {
        if (!flags[i]) continue;
        int id = -1;
        if (!read_game(missions->first + i * mission_stride + mission_id_offset, id)) return std::nullopt;
        if (native || !needs_submission(id)) ids.insert(id);
    }
    return ids;
}

void upgrade_saved_submissions(uintptr_t site, SavedDecisions& decisions, const MissionIds& inspections) {
    const auto finished = completed_offer_ids(site, true, true);
    for (auto& [id, decision] : decisions) {
        if (decision.phase == Phase::accepted && decision.submission == Submission::legacy &&
            (inspections.count(id) || (finished && !finished->count(id))))
            decision.submission = Submission::required;
    }
}

// Call with session_mutex held. Native completion is stored in the same terrain save.
bool mission_land_enabled() {
    if (!api || !api->Setting) return true;
    char value[16]{};
    api->Setting(mod_id, mission_land_setting, value, sizeof value);
    return !value[0] || _stricmp(value, "on") == 0 || _stricmp(value, "true") == 0 || std::strcmp(value, "1") == 0;
}

std::optional<LO_WorkArea> task_work_area(uintptr_t task, TaskKind kind) {
    bool rectangle = false;
    switch (kind) {
        case TaskKind::level: case TaskKind::fill: case TaskKind::rock: case TaskKind::clear:
        case TaskKind::stones: case TaskKind::strip: case TaskKind::pile: case TaskKind::blown:
        case TaskKind::gap: case TaskKind::drain: case TaskKind::rescue: case TaskKind::cover:
        case TaskKind::scrub:
            rectangle = true;
            break;
        case TaskKind::reach: case TaskKind::island:
            break;
        case TaskKind::find: {
            NativeString machine{};
            if (!read_game(task + task_machine_name_offset, machine) || !machine.size || machine.size > 128)
                return std::nullopt;
            std::string name(machine.size, '\0');
            if (!copy_from_game(reinterpret_cast<uintptr_t>(machine.data), name.data(), name.size()))
                return std::nullopt;
            const auto found = session.authored_machines.find(name);
            if (found == session.authored_machines.end()) return std::nullopt;
            return LO_WorkArea{LO_WORK_CIRCLE, found->second, 0, 0, 0};
        }
        default:
            return std::nullopt;
    }
    float x = 0, z = 0, width = 0, depth = 0, yaw = 0;
    if (!read_game(task + task_center_x_offset, x) || !read_game(task + task_center_z_offset, z) ||
        !std::isfinite(x) || !std::isfinite(z) || std::abs(x) > 1e7 || std::abs(z) > 1e7)
        return std::nullopt;
    if (!rectangle) {
        if (read_game(task + task_radius_offset, width) && std::isfinite(width) && width >= 0 && width <= 2e7)
            return LO_WorkArea{LO_WORK_CIRCLE, {x, z}, width, 0, 0};
    } else if (read_game(task + task_size_x_offset, width) && read_game(task + task_size_z_offset, depth) &&
               read_game(task + task_yaw_offset, yaw) && std::isfinite(yaw) &&
               width > 0 && width <= 2e7 && depth > 0 && depth <= 2e7) {
        return LO_WorkArea{LO_WORK_RECTANGLE, {x, z}, width, depth, yaw};
    }
    return std::nullopt;
}

bool has_terrain_objective(TaskKind kind) {
    switch (kind) {
    case TaskKind::level: case TaskKind::fill: case TaskKind::strip: case TaskKind::island:
    case TaskKind::pile: case TaskKind::blown: case TaskKind::gap: case TaskKind::drain: case TaskKind::cover:
        return true;
    default:
        return false;
    }
}

std::optional<std::vector<LO_JobArea>> active_work_areas(uintptr_t site, bool inspections) {
    uint8_t jobs_enabled = 0;
    if (!read_game(site + jobs_enabled_offset, jobs_enabled)) return std::nullopt;
    const auto missions = native_range(site + site_missions_offset, mission_stride);
    const auto completed = native_range(site + completed_missions_offset, 1);
    const auto tasks = native_range(site + gameplay_tasks_offset, task_stride);
    if (!missions || !completed || !tasks) return std::nullopt;

    const auto count = missions->count;
    const auto completed_count = (std::min)(count, completed->count);
    std::vector<uint8_t> done(count);
    if (completed_count && !copy_from_game(completed->first, done.data(), completed_count)) return std::nullopt;
    std::vector<int> ids(count);
    for (size_t index = 0; index < count; ++index) {
        int id = -1;
        if (!read_game(missions->first + index * mission_stride + mission_id_offset, id)) return std::nullopt;
        ids[index] = id;
        if (needs_submission(id) || (inspections && session.inspection_jobs.count(id))) done[index] = 0;
        else if (!jobs_enabled) done[index] = 1;
        const auto offer = session.offers.find(id);
        // Regular jobs are active by default. Dynamic jobs need acceptance.
        if (session.locked_regular.count(id) || (offer != session.offers.end() && offer->second.phase != Phase::accepted))
            done[index] = 1;
    }
    std::vector<LO_JobArea> areas;
    for (auto task = tasks->first; task < tasks->end(task_stride); task += task_stride) {
        int index = -1;
        int kind = -1;
        if (!read_game(task + task_mission_index_offset, index) || !read_game(task, kind)) return std::nullopt;
        if (index < 0 || static_cast<size_t>(index) >= count || done[index]) continue;
        const auto task_kind = static_cast<TaskKind>(kind);
        if (const auto area = task_work_area(task, task_kind))
            areas.push_back({ids[index], *area, static_cast<uint8_t>(has_terrain_objective(task_kind))});
    }
    return areas;
}

bool same_work_area(const LO_WorkArea& a, const LO_WorkArea& b) {
    return a.shape == b.shape && a.center.x == b.center.x && a.center.z == b.center.z &&
        a.width == b.width && a.depth == b.depth && a.yaw_degrees == b.yaw_degrees;
}

void update_mission_land(uintptr_t site, const LO_ApiV5* land, bool enabled_for_player) {
    if (!land || !solo_session(site) || !session.offers_ready) return;
    const auto jobs = enabled_for_player ? active_work_areas(site, false) : std::optional{std::vector<LO_JobArea>{}};
    if (!jobs) return;
    std::vector<LO_WorkArea> work;
    work.reserve(jobs->size());
    for (const auto& job : *jobs) work.push_back(job.area);
    if (std::equal(work.begin(), work.end(), session.published_work.begin(), session.published_work.end(), same_work_area))
        return;
    if (land->replace_work_access(site, mod_id, work.data(), static_cast<uint32_t>(work.size())) == LO_OK)
        session.published_work = std::move(work);
}

bool sync_mission_land(uintptr_t site, const LO_ApiV6* available, bool republish) {
    if (!solo_session(site) || !session.offers_ready) return false;
    const bool enabled_for_player = mission_land_enabled();
    const auto* land = land_ownership_api();
    const auto* jobs = session.job_land ? session.job_land : available;
    if (!enabled_for_player && session.job_land) {
        if (session.job_land->replace_job_work(site, nullptr, 0) != LO_OK) return false;
        session.job_land = nullptr;
        session.published_job_work.clear();
        session.inspection_jobs.clear();
    }
    if (!enabled_for_player || !jobs) {
        update_mission_land(site, land, enabled_for_player);
        return false;
    }
    auto work = active_work_areas(site, true);
    if (!work) return false;
    const auto same_job_area = [](const LO_JobArea& a, const LO_JobArea& b) {
        return a.mission == b.mission && a.terrain_work == b.terrain_work && same_work_area(a.area, b.area);
    };
    if (republish || session.job_land != jobs || !std::equal(work->begin(), work->end(), session.published_job_work.begin(),
                                              session.published_job_work.end(), same_job_area)) {
        if (jobs->replace_job_work(site, work->data(), static_cast<uint32_t>(work->size())) != LO_OK) {
            if (!session.job_land) update_mission_land(site, land, true);
            return false;
        }
        session.job_land = jobs;
        session.published_job_work = std::move(*work);
        update_mission_land(site, land, false);
    }
    MissionIds active;
    for (const auto& area : session.published_job_work) active.insert(area.mission);
    for (auto it = session.inspection_jobs.begin(); it != session.inspection_jobs.end();) {
        if (!active.count(*it)) it = session.inspection_jobs.erase(it);
        else ++it;
    }
    for (const int id : active) {
        if (session.vanilla_ids.count(id) || session.inspection_jobs.count(id)) continue;
        uint8_t required = 0;
        if (jobs->needs_job_inspection(site, id, &required) == LO_OK && required) {
            session.inspection_jobs.insert(id);
        }
    }
    return true;
}

// Call with session_mutex held. Native completion is stored in the same terrain save.
MissionReputation mission_reputation(int id) {
    const auto found = session.reputation.find(id);
    return found == session.reputation.end() ? MissionReputation{} : found->second;
}

int grant_completion_unlocks(uintptr_t site, std::optional<ReputationLoss> loss = {}) {
    if (!solo_session(site) || !session.offers_ready) return 0;
    // The land tick can follow mission restore. Keep listening for live buys
    // while waiting for the current playthrough's ledger to become available.
    if (session.pending_purchase_history && !session.parcel_purchase_unlocks.empty()) {
        const auto result = session.pending_purchase_history->visit_purchases(site,
            [](int32_t parcel, void* user) {
                if (parcel > 0) static_cast<std::set<int>*>(user)->insert(parcel);
            }, &session.purchased_parcels);
        if (result == LO_OK) session.pending_purchase_history = nullptr;
    }
    const bool has_mission_conditions = !session.unlock_rewards.empty() || !session.prerequisites.empty();
    if (!session.reputation_enabled && !has_mission_conditions && session.parcel_purchase_unlocks.empty()) return 0;
    const bool has_locked_missions = !session.locked_regular.empty() ||
        std::any_of(session.offers.begin(), session.offers.end(), [](const auto& entry) {
            return entry.second.phase == Phase::locked;
        });
    if (!has_locked_missions && !session.reputation_enabled) return 0;
    // A native completion flag is eligible only for a mission that was active
    // when this check began. A stale flag cannot advance a freshly opened link.
    MissionIds eligible;
    if (has_mission_conditions || session.reputation_enabled) {
        if (auto completed = completed_offer_ids(site, !session.reputation_enabled)) {
            for (const auto id : *completed) {
                const auto source = session.offers.find(id);
                if (!session.locked_regular.count(id) &&
                    (source == session.offers.end() || source->second.phase == Phase::accepted))
                    eligible.insert(id);
            }
        }
    }
    if (session.reputation_enabled) {
        for (const int id : eligible) {
            if (session.reputation_awards.count(id)) continue;
            const int reward = loss && loss->mission == id && loss->points > 0 ? 0 : mission_reputation(id).reward;
            session.reputation_awards.emplace(id, reward);
            session.reputation_points += static_cast<uint64_t>(reward);
        }
    }
    int deducted = 0;
    if (session.reputation_enabled && loss && loss->points > 0) {
        const auto applied = (std::min)(session.reputation_points, static_cast<uint64_t>(loss->points));
        if (session.reputation_losses.try_emplace(loss->mission, static_cast<int>(applied)).second) {
            session.reputation_points -= applied;
            deducted = static_cast<int>(applied);
        }
    }
    if (!has_locked_missions) return deducted;
    const auto unlock = [](int id) {
        if (static_cast<uint64_t>(mission_reputation(id).required) > session.reputation_points) return;
        const auto parcel = session.parcel_purchase_unlocks.find(id);
        if (parcel != session.parcel_purchase_unlocks.end() && !session.purchased_parcels.count(parcel->second)) return;
        const auto target = session.offers.find(id);
        if (target != session.offers.end()) unlock_locked_offer(id, target->second);
        else if (session.locked_regular.count(id)) unlock_regular_mission(id);
    };
    MissionIds legacy_targets;
    for (const auto& [source, target] : session.unlock_rewards) {
        legacy_targets.insert(target);
        if (eligible.count(source)) unlock(target);
    }
    for (const auto& [target, sources] : session.prerequisites) {
        if (mission_locked(target) && std::includes(eligible.begin(), eligible.end(), sources.begin(), sources.end()))
            unlock(target);
    }
    const auto has_completion_condition = [&](int target) {
        return session.prerequisites.count(target) || legacy_targets.count(target);
    };
    for (const auto& [target, parcel] : session.parcel_purchase_unlocks)
        if (!has_completion_condition(target)) unlock(target);
    for (const auto& [target, reputation] : session.reputation)
        if (reputation.required > 0 && !session.parcel_purchase_unlocks.count(target) && !has_completion_condition(target))
            unlock(target);
    return deducted;
}

constexpr ULONGLONG delivery_retry_ms = 5000;

// Only queue from the pause panel. Paid Vehicles expects gameplay callbacks.
bool retry_delivery(uintptr_t site, int id) {
    const std::lock_guard lock(session_mutex);
    const auto retry = session.delivery_retries.find(id);
    if (offer_session_status(site) != DM_RESULT_OK || !waiting_for_vehicle(id) ||
        retry == session.delivery_retries.end()) return false;
    retry->second.due = 0;
    return true;
}

void update_mission_vehicles(uintptr_t site, uint32_t tick, const PVPlacedVehicleApi* placed,
                             ULONGLONG now = GetTickCount64()) {
    if (!solo_session(site) || !session.has_paid_vehicles || session.vehicle_tick == tick) return;
    session.vehicle_tick = tick;
    const auto completed = completed_offer_ids(site);
    if (!completed) return;

    decltype(session.vehicle_loans) wanted;
    for (auto& [id, decision] : session.saved_decisions) {
        const auto offer = session.offers.find(id);
        if (decision.phase != Phase::accepted || decision.vehicle_action == VehicleAction::skipped ||
            offer == session.offers.end() || !offer->second.vehicle || completed->count(id)) continue;
        const auto retry = session.delivery_retries.find(id);
        if (retry != session.delivery_retries.end() && now < retry->second.due) continue;
        const auto& vehicle = *offer->second.vehicle;
        const auto name = mission_vehicle_name(id, vehicle);
        const auto key = std::make_pair(vehicle.model, name);
        const bool pending = decision.vehicle_action == VehicleAction::pending;
        bool spawned = retry != session.delivery_retries.end() && retry->second.spawned;
        int32_t result = placed && placed->available(site) ? PV_PLACED_VEHICLE_OK : PV_PLACED_VEHICLE_UNAVAILABLE;
        if (result == PV_PLACED_VEHICLE_OK && vehicle.spawn && pending && !spawned) {
            result = placed->spawn(site, vehicle.model.c_str(), name.c_str(), vehicle.x, vehicle.z, vehicle.yaw);
            spawned = result == PV_PLACED_VEHICLE_OK;
        }
        if (result == PV_PLACED_VEHICLE_OK && vehicle.grant_access) {
            if (!session.vehicle_loans.count(key) && !wanted.count(key))
                result = placed->set_access(site, vehicle.model.c_str(), name.c_str(), PV_VEHICLE_ACCESS_FORCE_ALLOW);
            if (result == PV_PLACED_VEHICLE_OK) wanted.insert(key);
            else if (result == PV_PLACED_VEHICLE_MISSING) spawned = false;
        }
        if (result == PV_PLACED_VEHICLE_OK) {
            decision.vehicle_action = VehicleAction::ready;
            session.delivery_retries.erase(id);
            continue;
        }
        // Keep a successful spawn while retrying the entry grant. A restored
        // pending delivery uses the same idempotent dm_<id> instance name.
        const bool first_failure = session.delivery_retries.insert_or_assign(
            id, Session::DeliveryRetry{now + delivery_retry_ms, spawned}).second;
        if (first_failure && api) {
            if (api->Log) api->Log(mod_id, "Mission %d vehicle unavailable (%d), retrying", id, result);
            if (api->Toast) api->Toast(pending ? "Waiting for vehicle delivery. Open Jobs to retry or cancel for free."
                                               : "Mission vehicle access unavailable. Retrying automatically.");
        }
    }
    for (const auto& loan : session.vehicle_loans) {
        if (wanted.count(loan)) continue;
        if (!placed || placed->set_access(site, loan.first.c_str(), loan.second.c_str(),
                                         PV_VEHICLE_ACCESS_FOLLOW_OWNERSHIP) != PV_PLACED_VEHICLE_OK)
            wanted.insert(loan);
    }
    session.vehicle_loans = std::move(wanted);
}

bool has_active_job(uintptr_t site) {
    const auto missions = native_range(site + site_missions_offset, mission_stride);
    const auto completed = native_range(site + completed_missions_offset, 1);
    if (!missions || !completed) return true;

    for (auto item = missions->first; item < missions->end(mission_stride); item += mission_stride) {
        int id = -1;
        if (!read_game(item + mission_id_offset, id)) return true;
        const auto offer = session.offers.find(id);
        if (session.locked_regular.count(id) || (offer != session.offers.end() && offer->second.phase != Phase::accepted))
            continue;
        const auto index = (item - missions->first) / mission_stride;
        uint8_t done = 0;
        if (needs_submission(id) || index >= completed->count ||
            !read_game(completed->first + index, done) || !done)
            return true;
    }
    return false;
}

MissionCashPenalties mission_cash_penalties(int id) {
    const auto found = session.cash_penalties.find(id);
    return found == session.cash_penalties.end() ? MissionCashPenalties{} : found->second;
}

bool charge_abandonment(uintptr_t site, int amount) {
    auto address = site + mission_balance_offset;
    auto module = GetModuleHandleW(L"cash_control.dll");
    if (!module) module = GetModuleHandleW(L"cash_control.1.dll");
    if (module) {
        const auto get_api = reinterpret_cast<CCGetCashApiFn>(GetProcAddress(module, "CCGetCashApi"));
        const auto* cash = get_api ? get_api(CC_CASH_API_V1) : nullptr;
        if (cash && cash->version == CC_CASH_API_V1 && cash->size >= sizeof(CCCashApi) && cash->balance_slot) {
            double* managed = nullptr;
            const auto result = cash->balance_slot(site, &managed);
            if (result != CC_CASH_UNMANAGED) {
                if (result != CC_CASH_ACTIVE || !managed) return false;
                address = reinterpret_cast<uintptr_t>(managed);
            }
        }
    }
    double balance = 0;
    if (!read_game(address, balance) || !std::isfinite(balance)) return false;
    const double remaining = balance - amount;
    if (!std::isfinite(remaining) || std::abs(balance - remaining - amount) > 0.005) return false;
    SIZE_T written = 0;
    return WriteProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(address), &remaining, sizeof(remaining),
                              &written) && written == sizeof(remaining);
}

int32_t end_contract(uintptr_t site, int32_t id, bool cancel_delivery) noexcept {
    if (id < 0) return DM_RESULT_INVALID_ARGUMENT;
    try {
        const std::lock_guard lock(session_mutex);
        const auto status = offer_session_status(site);
        if (status != DM_RESULT_OK) return status;
        const auto offer = session.offers.find(id);
        if (offer == session.offers.end()) return DM_RESULT_UNKNOWN_OFFER;
        if (offer->second.phase == Phase::abandoned) return DM_RESULT_OK;
        if (offer->second.phase != Phase::accepted) return DM_RESULT_NOT_ACTIVE;
        const bool free_cancel = waiting_for_vehicle(id) && session.delivery_retries.count(id);
        // A confirmation left open across a successful retry must never turn into a paid abandonment.
        if (cancel_delivery && !free_cancel) return DM_RESULT_NOT_ACTIVE;
        const auto decision = session.saved_decisions.find(id);
        if (decision == session.saved_decisions.end() || decision->second.phase != Phase::accepted)
            return DM_RESULT_ERROR;
        if (!free_cancel) {
            const auto done = completed_offer_ids(site, true, true);
            if (!done) return DM_RESULT_ERROR;
            const bool objectives_done = done->count(id) != 0;
            if (objectives_done && !needs_submission(id)) return DM_RESULT_NOT_ACTIVE;
            const int fee = mission_cash_penalties(id).abandon;
            if (fee > 0 && !objectives_done && !charge_abandonment(site, fee)) return DM_RESULT_ERROR;
        }
        session.delivery_retries.erase(id);
        decision->second.phase = offer->second.phase = Phase::abandoned;
        decision->second.vehicle_action = VehicleAction::ready;
        decision->second.submission = Submission::legacy;
        session.inspection_jobs.erase(id);
        session.preview_tick.reset();
        session.vehicle_tick.reset();
        if (!free_cancel && session.reputation_enabled && session.reputation_penalties.abandon > 0)
            grant_completion_unlocks(site, ReputationLoss{id, session.reputation_penalties.abandon});
        if (session.job_land) sync_mission_land(site);
        return DM_RESULT_OK;
    } catch (...) {
        return DM_RESULT_ERROR;
    }
}

int32_t abandon_offer(uintptr_t site, int32_t id) noexcept {
    return end_contract(site, id, false);
}

std::mt19937& offer_random() {
    static std::mt19937 random(std::random_device{}());
    return random;
}

uint32_t offer_delay(bool first_offer) {
    const auto seconds = std::uniform_int_distribution<uint32_t>(first_offer ? 45 : 105, first_offer ? 60 : 120)
        (offer_random());
    return seconds * milliseconds_per_second * normal_offer_rate;
}

// Recheck the rate against the current jobs without rerolling the delay or
// throwing away the time already spent waiting.
void advance_offer_pacing(uintptr_t site, uint32_t tick, ULONGLONG now) {
    if (!solo_session(site)) return;
    const auto previous = std::exchange(session.last_pacing_sample, PacingSample{tick, now});
    if (!previous || previous->tick == tick) return;
    const auto elapsed = now - previous->time;
    if (elapsed > 10 * milliseconds_per_second) return;

    std::vector<int> eligible;
    for (const auto& [id, offer] : session.offers) {
        if (offer.phase == Phase::queued) eligible.push_back(id);
    }
    if (eligible.empty()) return;
    if (!session.remaining_pacing_work) session.remaining_pacing_work = offer_delay(true);

    const auto pending = pending_count();
    const uint32_t rate = pending >= 3 ? 2 : (has_active_job(site) ? normal_offer_rate : 5);
    auto& remaining = *session.remaining_pacing_work;
    const auto multiplier = session.debug_fast_offers ? debug_offer_multiplier : 1u;
    const auto work = rate * multiplier * static_cast<uint32_t>(elapsed);
    if (work < remaining) {
        remaining -= work;
        return;
    }

    const auto chosen = std::uniform_int_distribution<size_t>(0, eligible.size() - 1)(offer_random());
    const auto id = eligible[chosen];
    session.saved_decisions.insert_or_assign(id, SavedDecision{Phase::pending});
    session.offers.at(id).phase = Phase::pending;
    session.preview_tick.reset();
    remaining = offer_delay(false);
    if (!pending_tracker_installed.load()) api->Toast(pending_label(pending + 1).c_str());
}

int32_t visit_offer_snapshot(uintptr_t site, DMMissionOfferVisitor visitor, void* user, bool include_abandoned) noexcept {
    if (!visitor) return DM_RESULT_INVALID_ARGUMENT;
    try {
        std::map<int, Offer> offers;
        MissionIds completed;
        std::map<int, double> payouts;
        {
            const std::lock_guard lock(session_mutex);
            const auto status = offer_session_status(site);
            if (status != DM_RESULT_OK) return status;
            offers = session.offers;
            if (payout_tracking_installed.load()) {
                for (const auto& [id, decision] : session.saved_decisions)
                    if (decision.actual_payout) payouts.emplace(id, *decision.actual_payout);
            }
            if (std::any_of(offers.begin(), offers.end(), [](const auto& entry) {
                    return entry.second.phase == Phase::accepted;
                })) {
                auto ids = completed_offer_ids(site);
                if (!ids) return DM_RESULT_ERROR;
                completed = std::move(*ids);
            }
        }

        for (const auto& [id, offer] : offers) {
            int32_t state = DM_OFFER_PENDING;
            if (offer.phase == Phase::locked) state = DM_OFFER_LOCKED;
            if (offer.phase == Phase::waiting_for_equipment) state = DM_OFFER_WAITING_FOR_EQUIPMENT;
            if (offer.phase == Phase::queued) state = DM_OFFER_QUEUED;
            if (offer.phase == Phase::rejected) state = DM_OFFER_REJECTED;
            if (offer.phase == Phase::abandoned)
                state = include_abandoned ? DM_OFFER_ABANDONED : DM_OFFER_REJECTED;
            if (offer.phase == Phase::accepted) {
                state = completed.count(id) ? DM_OFFER_COMPLETED : DM_OFFER_ACCEPTED;
            }
            const auto payout = payouts.find(id);
            const bool show_payout = payout != payouts.end() && (include_abandoned || offer.phase != Phase::abandoned);
            const DMMissionOffer info{id, state, offer.title.c_str(), offer.brief.c_str(),
                                      show_payout ? payout->second : DM_PAYOUT_UNAVAILABLE};
            visitor(&info, user);
        }
        return DM_RESULT_OK;
    } catch (...) {
        return DM_RESULT_ERROR;
    }
}

int32_t visit_offers(uintptr_t site, DMMissionOfferVisitor visitor, void* user) noexcept {
    return visit_offer_snapshot(site, visitor, user, false);
}

int32_t visit_offers_v2(uintptr_t site, DMMissionOfferVisitor visitor, void* user) noexcept {
    return visit_offer_snapshot(site, visitor, user, true);
}

int32_t decide_pending_offer(uintptr_t site, int32_t id, int32_t decision) noexcept {
    if (id < 0 || (decision != DM_OFFER_ACCEPTED && decision != DM_OFFER_REJECTED))
        return DM_RESULT_INVALID_ARGUMENT;
    try {
        return change_offer(site, id, decision == DM_OFFER_ACCEPTED ? Phase::accepted : Phase::rejected);
    } catch (...) {
        return DM_RESULT_ERROR;
    }
}

int32_t unlock_offer(uintptr_t site, int32_t id) noexcept {
    if (id < 0) return DM_RESULT_INVALID_ARGUMENT;
    try {
        const std::lock_guard lock(session_mutex);
        const auto status = offer_session_status(site);
        if (status != DM_RESULT_OK) return status;
        if ((session.prerequisites.count(id) || session.parcel_purchase_unlocks.count(id) ||
             mission_reputation(id).required > 0) && mission_locked(id)) {
            grant_completion_unlocks(site);
            if (mission_locked(id)) return DM_RESULT_LOCKED;
            return DM_RESULT_OK;
        }
        const auto offer = session.offers.find(id);
        if (offer == session.offers.end()) {
            if (session.locked_regular.count(id)) {
                unlock_regular_mission(id);
                return DM_RESULT_OK;
            }
            const auto saved = session.saved_decisions.find(id);
            return saved != session.saved_decisions.end() && saved->second.phase == Phase::unlocked_regular ?
                DM_RESULT_OK : DM_RESULT_UNKNOWN_OFFER;
        }
        const auto current = offer->second.phase;
        if (current == Phase::queued || current == Phase::waiting_for_equipment) {
            const auto saved = session.saved_decisions.find(id);
            if (saved != session.saved_decisions.end() && saved->second.phase == Phase::queued) return DM_RESULT_OK;
            return current == Phase::queued ? DM_RESULT_NOT_OFFERED : DM_RESULT_EQUIPMENT_REQUIRED;
        }
        unlock_locked_offer(id, offer->second);
        return DM_RESULT_OK;
    } catch (...) {
        return DM_RESULT_ERROR;
    }
}

constexpr DMMissionApi mission_api{DM_MISSION_API_V1, sizeof(DMMissionApi),
                                   &visit_offers, &decide_pending_offer, &unlock_offer, sizeof(DMMissionOffer)};
constexpr DMMissionApiV2 mission_api_v2{{DM_MISSION_API_V2, sizeof(DMMissionApiV2),
    &visit_offers_v2, &decide_pending_offer, &unlock_offer, sizeof(DMMissionOffer)}, &abandon_offer};

enum class MissionView { gameplay, pause };

std::vector<uint8_t> hidden_missions(uintptr_t site, MissionView view = MissionView::gameplay) {
    const auto native = native_range(site + site_missions_offset, mission_stride);
    std::vector<uint8_t> hidden;
    if (!native) return hidden;
    // Filter only the temporary menu projection. Evaluation, saves and unlocks
    // still need every completion flag at its original mission index.
    std::vector<uint8_t> finished;
    if (view == MissionView::pause) {
        const auto done = native_range(site + completed_missions_offset, 1);
        if (!done) return {};
        finished.resize(std::min(done->count, native->count));
        if (!finished.empty() && !copy_from_game(done->first, finished.data(), finished.size())) return {};
    }
    const bool suspended = !solo_session(site);
    hidden.reserve(native->count);
    for (auto item = native->first; item < native->end(mission_stride); item += mission_stride) {
        int id = -1;
        if (!read_game(item + mission_id_offset, id)) return {};
        const auto offer = session.offers.find(id);
        const bool delivering = waiting_for_vehicle(id);
        const bool closed = hidden.size() < finished.size() && finished[hidden.size()] &&
                            !session.vanilla_ids.count(id) && !needs_submission(id);
        hidden.push_back(closed || session.rules_failed || session.loading.valid() || session.locked_regular.count(id) ||
                         (suspended && managed_online(id)) ||
                         (offer != session.offers.end() && (offer->second.phase != Phase::accepted || delivering)));
    }
    return hidden;
}

void refresh_offer_previews(uintptr_t site) {
    uint32_t tick = 0;
    if (!read_game(site + gameplay_tick_offset, tick)) return;
    MissionIds pending;
    {
        const std::lock_guard lock(session_mutex);
        if (!solo_session(site) || session.preview_tick == tick) return;
        for (const auto& [id, offer] : session.offers) {
            if (offer.phase == Phase::pending) pending.insert(id);
        }
    }
    if (pending.empty()) return;
    auto previews = preview_job_objectives(api->game, site, pending);
    const std::lock_guard lock(session_mutex);
    if (session.site == site) {
        session.objective_previews = std::move(previews);
        session.preview_tick = tick;
    }
}

bool hidden_index(const std::vector<uint8_t>& hidden, int index) {
    return index >= 0 && static_cast<size_t>(index) < hidden.size() && hidden[index];
}

struct BlockedTasks {
    struct Task {
        uintptr_t address;
        size_t index;
        int kind;
        uint8_t done;
        bool had_progress;
    };
    uintptr_t site;
    std::vector<Task> masked;

    BlockedTasks(uintptr_t site, const std::vector<uint8_t>& hidden) : site(site) {
        const auto flat = native_range(site + gameplay_tasks_offset, task_stride);
        if (!flat) return;
        const auto progress = native_range(site + task_progress_offset, task_progress_stride);
        for (auto item = flat->first; item < flat->end(task_stride); item += task_stride) {
            int group = -1;
            int kind = -1;
            if (!read_game(item + task_mission_index_offset, group) || !hidden_index(hidden, group) ||
                !read_game(item, kind)) continue;
            const size_t index = (item - flat->first) / task_stride;
            uint8_t done = 0;
            const bool had_progress = progress && index < progress->count &&
                read_game(progress->first + index * task_progress_stride, done);
            masked.push_back({item, index, kind, done, had_progress});
        }
        for (const auto& task : masked) {
            // The native todo task never completes or earns a payment.
            *reinterpret_cast<int*>(task.address) = static_cast<int>(TaskKind::todo);
            if (task.had_progress)
                *reinterpret_cast<uint8_t*>(progress->first + task.index * task_progress_stride) = 0;
        }
    }

    ~BlockedTasks() {
        const auto progress = native_range(site + task_progress_offset, task_progress_stride);
        for (const auto& task : masked) {
            *reinterpret_cast<int*>(task.address) = task.kind;
            if (task.had_progress && progress && task.index < progress->count)
                *reinterpret_cast<uint8_t*>(progress->first + task.index * task_progress_stride) = task.done;
        }
    }
};

void update_mission(uintptr_t site, void* original, bool loading_site) noexcept {
    const auto update = reinterpret_cast<MissionUpdate>(original);
    std::optional<BlockedTasks> blocked;
    bool hide_all = false;
    if (loading_site && site && enabled.load()) {
        uint8_t editor = 0, read_only = 0;
        if (read_game(site + editor_mode_offset, editor) && read_game(site + read_only_offset, read_only) &&
            (editor || read_only)) enabled = false;
    }
    if (site && enabled.load()) {
        try {
            std::vector<uint8_t> hidden;
            {
                const std::lock_guard lock(session_mutex);
                if (loading_site) {
                    // This hook runs inside terrain load, before the account and role
                    // resolve. Block native payouts until the matching snapshot opens.
                    reset_session();
                    session.site = site;
                    session.rules_failed = true;
                    launch.defaults = launch_default_contracts(true);
                }
                const bool was_ready = session.offers_ready;
                update_offers();
                const bool solo = solo_session(site);
                if (solo && !was_ready && session.offers_ready && land_job_api()) sync_mission_land(site);
                else if (solo && session.offers_ready && !session.job_land && mission_land_enabled()) {
                    const auto* access = land_job_site_api();
                    LO_JobSiteMode mode{};
                    if (access && access->job_site_mode(site, &mode) == LO_OK && mode == LO_JOB_SITE_TRACKED)
                        sync_mission_land(site, &access->base.base.base);
                }
                if (has_visibility_rules()) hidden = hidden_missions(site);
            }
            hide_all = !hidden.empty() && std::all_of(hidden.begin(), hidden.end(), [](uint8_t hide) { return hide; });
            if (!hide_all && std::any_of(hidden.begin(), hidden.end(), [](uint8_t hide) { return hide; }))
                blocked.emplace(site, hidden);
        } catch (const std::exception& error) {
            api->Log(mod_id, "Unable to update site offers: %s", error.what());
        }
    }
    if (hide_all) {
        auto& native_jobs = *reinterpret_cast<uint8_t*>(site + jobs_enabled_offset);
        const auto previous = std::exchange(native_jobs, uint8_t{0});
        update(site);
        native_jobs = previous;
    } else {
        update(site);
    }
}

void load_mission(uintptr_t site) { update_mission(site, original_load, true); }
void tick_mission(uintptr_t site) { update_mission(site, original_tick, false); }

std::optional<int> credited_mission_id(uintptr_t site, size_t task_index) {
    const auto tasks = native_range(site + gameplay_tasks_offset, task_stride);
    const auto missions = native_range(site + site_missions_offset, mission_stride);
    if (!tasks || !missions || task_index >= tasks->count)
        return std::nullopt;
    int mission_index = -1;
    if (!read_game(tasks->first + task_index * task_stride + task_mission_index_offset, mission_index) ||
        mission_index < 0 || static_cast<size_t>(mission_index) >= missions->count)
        return std::nullopt;
    int id = -1;
    if (!read_game(missions->first + mission_index * mission_stride + mission_id_offset, id) || id < 0)
        return std::nullopt;
    return id;
}

constexpr uint32_t checkpoint_version = 2;
#include "task_receipts.inl"

void credit_task(uintptr_t site, size_t task_index, void* original) {
    bool managed = false;
    const auto credit = reinterpret_cast<CreditTask>(original);
    const auto mission = site && enabled.load() ? credited_mission_id(site, task_index) : std::nullopt;
    if (mission) {
        const std::lock_guard lock(session_mutex);
        if (session.site == site) {
            if (session.rules_failed || session.loading.valid() || session.locked_regular.count(*mission) ||
                waiting_for_vehicle(*mission)) return;
            const bool solo = solo_session(site);
            if (!solo && managed_online(*mission)) return;
            const auto offer = session.offers.find(*mission);
            if (offer != session.offers.end() && offer->second.phase != Phase::accepted) return;
            managed = solo && launch.opened && offer != session.offers.end();
        }
    }
    const bool record_payout = mission && payout_tracking_installed.load();
    double before = 0.0;
    const bool read_before = record_payout && read_game(site + mission_balance_offset, before);
    if (managed) {
        if (!pay_contract_task(site, *mission, task_index, credit)) return;
    } else credit(site, task_index);
    if (!record_payout) return;

    // This native call credits one task. The mission update as a whole can
    // credit several tasks, and the surrounding tick also processes sales.
    double after = 0.0;
    const bool has_amount = read_before && read_game(site + mission_balance_offset, after);
    const double amount = after - before;
    const std::lock_guard lock(session_mutex);
    if (session.site != site) return;
    const auto decision = session.saved_decisions.find(*mission);
    if (decision == session.saved_decisions.end() || decision->second.phase != Phase::accepted ||
        !decision->second.actual_payout) return;
    auto& total = decision->second.actual_payout;
    if (!has_amount || amount < 0.0 || !std::isfinite(*total + amount)) total.reset();
    else *total += amount;
}

void credit_queued_task(uintptr_t site, size_t task) { credit_task(site, task, original_credit_queued); }
void credit_loaded_task(uintptr_t site, size_t task) { credit_task(site, task, original_credit_loaded); }
void credit_updated_task(uintptr_t site, size_t task) { credit_task(site, task, original_credit_updated); }

template<class T>
NativeRange borrow_vector(std::vector<T>& values) {
    const auto first = reinterpret_cast<uintptr_t>(values.data());
    return {first, values.size(), values.size()};
}

struct BorrowedRange {
    uintptr_t address;
    NativeRange previous{};
    BorrowedRange(uintptr_t address, NativeRange value) : address(address) {
        std::memcpy(&previous, reinterpret_cast<const void*>(address), sizeof previous);
        std::memcpy(reinterpret_cast<void*>(address), &value, sizeof value);
    }
    ~BorrowedRange() { std::memcpy(reinterpret_cast<void*>(address), &previous, sizeof previous); }
};

template<class Push>
void write_save_decisions(Push push, const SavedDecisions& decisions,
                          std::optional<uint32_t> pacing_work = {}, const std::set<int>& purchased_parcels = {},
                          const MissionIds& inspection_jobs = {}, const ReputationAwards& reputation_awards = {},
                          const ReputationLosses& reputation_losses = {}, bool default_contracts = true) {
    push(decision_header);
    if (!default_contracts) push(vanilla_defaults);
    if (pacing_work) push(std::string(pacing_prefix) + std::to_string(*pacing_work));
    for (const int parcel : purchased_parcels) push(std::string(parcel_purchase_prefix) + std::to_string(parcel));
    for (const int mission : inspection_jobs) push(std::string(job_inspection_prefix) + std::to_string(mission));
    for (const auto& [mission, points] : reputation_awards)
        push(std::string(reputation_award_prefix) + std::to_string(mission) + ':' + std::to_string(points));
    for (const auto& [mission, points] : reputation_losses)
        push(std::string(reputation_loss_prefix) + std::to_string(mission) + ':' + std::to_string(points));
    for (const auto& [id, decision] : decisions) {
        const char* state = nullptr;
        switch (decision.phase) {
        case Phase::locked: continue;
        case Phase::waiting_for_equipment: continue;
        case Phase::queued: state = ":unlocked_queued"; break;
        case Phase::pending: state = ":unlocked"; break;
        case Phase::accepted: state = ":accepted"; break;
        case Phase::unlocked_regular: state = ":unlocked_regular"; break;
        case Phase::rejected: state = ":rejected"; break;
        case Phase::abandoned: state = ":rejected"; break; // Older builds still keep the offer closed.
        }
        const auto prefix = std::string(decision_prefix) + std::to_string(id);
        push(prefix + state);
        if (decision.phase == Phase::abandoned) push(prefix + ":abandoned");
        if (decision.phase == Phase::accepted && decision.vehicle_action == VehicleAction::pending)
            push(prefix + ":vehicle_pending");
        if (decision.phase == Phase::accepted && decision.vehicle_action == VehicleAction::skipped)
            push(prefix + ":vehicle_skipped");
        if (decision.phase == Phase::accepted && decision.submission == Submission::required)
            push(prefix + ":awaiting_submission");
        if (decision.phase == Phase::accepted && decision.submission == Submission::submitted)
            push(prefix + ":submitted");
        if (decision.actual_payout) {
            char amount[48];
            const auto encoded = std::to_chars(std::begin(amount), std::end(amount), *decision.actual_payout);
            if (encoded.ec == std::errc{}) push(prefix + ":payout:" + std::string(amount, encoded.ptr));
        }
    }
}

#include "mission_checkpoint.inl"

// The pause menu indexes missions, completion and tracking in parallel.
// Keep the task indices intact for its task-progress lookups, and compact only
// visible missions in a view that exists for the duration of the draw.
struct PauseJobsView {
    struct alignas(16) MissionBytes { std::array<uint8_t, mission_stride> bytes; };
    struct alignas(16) TaskBytes { std::array<uint8_t, task_stride> bytes; };
    std::vector<MissionBytes> missions;
    std::vector<TaskBytes> tasks;
    std::vector<uint8_t> completed;
    std::vector<uint8_t> tracking;
    std::vector<size_t> original_indices;
    NativeRange original_tracking{};

    bool prepare(uintptr_t site, uintptr_t tracker, const std::vector<uint8_t>& hidden) {
        const auto native = native_range(site + site_missions_offset, mission_stride);
        const auto flat = native_range(site + gameplay_tasks_offset, task_stride);
        const auto done = native_range(site + completed_missions_offset, 1);
        const auto tracked = native_range(tracker, 1);
        if (!native || !flat || !done || !tracked || native->count != hidden.size())
            return false;
        original_tracking = *tracked;
        std::vector<int> mapping(hidden.size(), -1);
        for (size_t i = 0; i < hidden.size(); ++i) {
            if (hidden[i]) continue;
            mapping[i] = static_cast<int>(missions.size());
            original_indices.push_back(i);
            missions.emplace_back();
            uint8_t complete = 0;
            uint8_t track = 0;
            if (!copy_from_game(native->first + i * mission_stride, missions.back().bytes.data(), mission_stride) ||
                (i < done->count && !read_game(done->first + i, complete)) ||
                (i < tracked->count && !read_game(tracked->first + i, track))) return false;
            completed.push_back(complete);
            tracking.push_back(track);
        }
        tasks.resize(flat->count);
        if (!tasks.empty() && !copy_from_game(flat->first, tasks.data(), tasks.size() * task_stride)) return false;
        for (auto& task : tasks) {
            int group = -1;
            std::memcpy(&group, task.bytes.data() + task_mission_index_offset, sizeof group);
            const int projected = group >= 0 && static_cast<size_t>(group) < mapping.size() ? mapping[group] : -1;
            std::memcpy(task.bytes.data() + task_mission_index_offset, &projected, sizeof projected);
            if (projected < 0) {
                const int kind = static_cast<int>(TaskKind::todo);
                std::memcpy(task.bytes.data(), &kind, sizeof kind);
            }
        }
        return true;
    }

    void update_tracking() const {
        for (size_t i = 0; i < tracking.size(); ++i) {
            const auto index = original_indices[i];
            if (index < original_tracking.count)
                *reinterpret_cast<uint8_t*>(original_tracking.first + index) = tracking[i];
        }
    }
};

bool prepare_level_marker_tasks(uintptr_t site, const std::vector<uint8_t>& hidden,
                                std::vector<PauseJobsView::TaskBytes>& tasks) {
    if (std::none_of(hidden.begin(), hidden.end(), [](uint8_t hide) { return hide; })) return false;
    const auto flat = native_range(site + gameplay_tasks_offset, task_stride);
    if (!flat || !flat->count) return false;
    tasks.resize(flat->count);
    if (!copy_from_game(flat->first, tasks.data(), tasks.size() * task_stride)) return false;

    bool masked = false;
    for (auto& task : tasks) {
        int kind = -1;
        int group = -1;
        std::memcpy(&kind, task.bytes.data(), sizeof kind);
        std::memcpy(&group, task.bytes.data() + task_mission_index_offset, sizeof group);
        if (kind != static_cast<int>(TaskKind::level) || !hidden_index(hidden, group)) continue;
        const int placeholder = static_cast<int>(TaskKind::todo);
        std::memcpy(task.bytes.data(), &placeholder, sizeof placeholder);
        masked = true;
    }
    return masked;
}

void draw_level_markers(uintptr_t site) {
    const auto draw = reinterpret_cast<void (*)(uintptr_t)>(original_level_markers);
    std::vector<PauseJobsView::TaskBytes> tasks;
    bool projected = false;
    if (enabled.load()) {
        try {
            std::vector<uint8_t> hidden;
            {
                const std::lock_guard lock(session_mutex);
                if (session.site == site && has_visibility_rules())
                    hidden = hidden_missions(site);
            }
            projected = prepare_level_marker_tasks(site, hidden, tasks);
        } catch (const std::exception& error) {
            api->Log(mod_id, "Unable to filter level markers: %s", error.what());
        }
    }
    if (projected) {
        // The renderer walks the flat task array and draws only level entries.
        // Keep indices and substitute the array only for this draw call.
        const BorrowedRange visible_tasks(site + gameplay_tasks_offset, borrow_vector(tasks));
        draw(site);
    } else {
        draw(site);
    }
}

struct alignas(16) TaskProgressBytes { std::array<uint8_t, task_progress_stride> bytes{}; };

std::vector<ActiveJobRow> active_job_rows(uintptr_t site) {
    const std::lock_guard lock(session_mutex);
    if (offer_session_status(site) != DM_RESULT_OK) return {};
    const auto done = completed_offer_ids(site, false, true);
    if (!done) return {};
    std::vector<ActiveJobRow> rows;
    for (const auto& [id, offer] : session.offers) {
        if (offer.phase != Phase::accepted) continue;
        if (waiting_for_vehicle(id))
            rows.push_back({id, offer.title, false, true, true, session.delivery_retries.count(id) != 0});
        else if (!done->count(id)) rows.push_back({id, offer.title});
        else if (needs_submission(id)) rows.push_back({id, offer.title, true, true});
    }
    if (!session.job_land || session.inspection_jobs.empty()) return rows;
    if (const auto missions = native_range(site + site_missions_offset, mission_stride)) {
        for (auto mission = missions->first; mission < missions->end(mission_stride); mission += mission_stride) {
            int id = -1;
            if (!read_game(mission + mission_id_offset, id) || !done->count(id) ||
                !needs_submission(id) || session.offers.count(id)) continue;
            auto name = native_mission_text(mission + mission_title_offset);
            if (name.empty()) name = "Mission " + std::to_string(id);
            rows.push_back({id, std::move(name), true, false});
        }
    }
    return rows;
}

JobInspectionReview submit_job(uintptr_t site, int id, int64_t accepted_penalty = -1,
                               const LO_ApiV7* submissions = land_job_submission_api(),
                               const LO_ApiV8* priced = land_priced_job_api(),
                               const LO_ApiV9* access = land_job_site_api(),
                               const LO_ApiV10* confirmations = land_job_confirmation_api()) {
    JobInspectionReview review{site, id, LO_UNAVAILABLE, {}};
    const std::lock_guard lock(session_mutex);
    if (offer_session_status(site) != DM_RESULT_OK || waiting_for_vehicle(id) || !needs_submission(id)) return review;
    const auto done = completed_offer_ids(site, false, true);
    if (!done || !done->count(id)) return review;
    uint8_t inspect = 0;
    if (mission_land_enabled()) {
        if (access) {
            LO_JobSiteMode mode{};
            if (access->job_site_mode(site, &mode) != LO_OK) return review;
            review.read_only = mode == LO_JOB_SITE_READ_ONLY;
            if (mode == LO_JOB_SITE_TRACKED && (!sync_mission_land(site, &access->base.base.base, true) ||
                session.job_land->needs_job_inspection(site, id, &inspect) != LO_OK)) return review;
        } else if (session.job_land) {
            if (session.job_land->needs_job_inspection(site, id, &inspect) != LO_OK) return review;
        }
    }
    if (inspect) {
        const LO_JobRepairVisitor collect = [](const LO_JobRepair* repair, void* user) {
            static_cast<std::vector<LO_JobRepair>*>(user)->push_back(*repair);
        };
        const int loss = session.reputation_enabled ? session.reputation_penalties.violations : 0;
        auto rates = submission_penalty_rates(session.job_penalties, mission_cash_penalties(id));
        if (loss > 0 && confirmations) {
            review.result = confirmations->submit_confirmed_job(site, id, accepted_penalty, &review.penalty,
                                                                collect, &review.repairs, price_job_penalty,
                                                                &rates);
        } else if (loss > 0 && accepted_penalty < 0 && (priced || submissions) && !(priced && job_penalty_base(rates) > 0)) {
            // Older Land Ownership builds settle a zero-dollar violation immediately.
            // Preview first so the player can still confirm the reputation loss.
            review.result = session.job_land->inspect_job(site, id, collect, &review.repairs);
        } else if (priced) {
            review.result = priced->submit_priced_job(site, id, accepted_penalty, &review.penalty,
                                                     collect, &review.repairs, price_job_penalty, &rates);
        } else if (submissions)
            review.result = submissions->submit_job(site, id, accepted_penalty, &review.penalty, collect, &review.repairs);
        else if (accepted_penalty < 0)
            review.result = session.job_land->inspect_job(site, id, collect, &review.repairs);
        if (!review.repairs.empty()) review.reputation_penalty = loss;
        review.can_confirm_violations = review.penalty > 0 ||
            (review.reputation_penalty > 0 && (confirmations || priced || submissions));
    } else if (accepted_penalty < 0) {
        review.result = LO_OK;
    }
    if (review.result == LO_OK) {
        if (auto decision = session.saved_decisions.find(id);
            decision != session.saved_decisions.end() && decision->second.phase == Phase::accepted)
            decision->second.submission = Submission::submitted;
        session.inspection_jobs.erase(id);
        session.vehicle_tick.reset();
        review.reputation_lost = grant_completion_unlocks(site, ReputationLoss{id, review.reputation_penalty});
        sync_mission_land(site);
    }
    return review;
}

void announce_submission(const JobInspectionReview& review) {
    if (!api->Toast) return;
    if (review.read_only) {
        api->Toast("Job submitted in read-only preview. Parcel inspection is available in normal play.");
        return;
    }
    std::string text = "Job complete.";
    if (review.penalty > 0) text += " Site repair penalty paid ($" + std::to_string(review.penalty) + ").";
    if (review.reputation_lost > 0) text += " Reputation lost " + std::to_string(review.reputation_lost) + ".";
    api->Toast(text.c_str());
}

void draw_inspection_review(uintptr_t site, bool leaving_pause) {
    if (!inspection_review) return;
    const framework::gui::FrameScope frame(frame_gui);
    if (!frame) return;
    namespace gui = framework::gui;
    const auto type = gui::paper_typography(frame_gui);
    const gui::PaperDialog dialog("##dm_inspection_host", "##dm_inspection_dialog", "Job-site inspection",
                                  430.f * gui::paper_scale(type), type);
    if (!dialog) return;
    if (leaving_pause || inspection_review->site != site || dialog.close_requested() ||
        ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        dialog.close();
        inspection_review.reset();
        return;
    }
    const bool repair_needed = !inspection_review->repairs.empty();
    const auto penalty = inspection_review->penalty;
    if (repair_needed) {
        ImGui::TextWrapped("The last inspection marked repairs on the Parcels map. You can restore the ground and submit again.");
        if (penalty > 0) {
            ImGui::Text("Submission penalty  $%lld", static_cast<long long>(penalty));
            if (inspection_review->result != LO_CONFLICT)
                ImGui::TextWrapped("Payment is currently unavailable. The job is still open.");
        }
        if (inspection_review->reputation_penalty > 0) {
            ImGui::Text("Reputation penalty  %d points", inspection_review->reputation_penalty);
            ImGui::TextWrapped("Submitting now forfeits this job's reputation reward.");
        }
        const bool show = ImGui::BeginChild("##repair_patches", {0, 160.f * gui::paper_scale(type)},
                                            ImGuiChildFlags_None);
        if (show) {
            for (const auto& patch : inspection_review->repairs) {
                ImGui::Text("Parcel %d   X %.1f to %.1f   Z %.1f to %.1f", patch.parcel,
                            patch.min.x, patch.max.x, patch.min.z, patch.max.z);
                if (patch.remove_m3 > 0) ImGui::Text("Remove excess fill   %.2f m³", patch.remove_m3);
                if (patch.refill_m3 > 0) ImGui::Text("Replace missing ground   %.2f m³", patch.refill_m3);
            }
        }
        ImGui::EndChild();
    } else {
        ImGui::TextWrapped("The job-site inspection is unavailable. The job is still open. Try submitting it again.");
    }
    const bool cancel = gui::paper_button(repair_needed ? "Back to repairs" : "Close");
    if (inspection_review->can_confirm_violations && repair_needed) {
        ImGui::SameLine();
        if (gui::paper_button(penalty > 0 ? "Submit and pay" : "Submit with violations", {}, gui::PaperAction::primary)) {
            try {
                auto review = submit_job(site, inspection_review->mission, penalty);
                if (review.result == LO_OK) {
                    announce_submission(review);
                    dialog.close();
                    inspection_review.reset();
                } else inspection_review = std::move(review);
            } catch (const std::exception& error) {
                api->Log(mod_id, "Could not submit job with a repair penalty: %s", error.what());
            }
            return;
        }
    }
    if (cancel) {
        dialog.close();
        inspection_review.reset();
    }
}

void draw_abandon_review(uintptr_t site, bool leaving_pause) {
    if (!abandon_review) return;
    const framework::gui::FrameScope frame(frame_gui);
    if (!frame) return;
    namespace gui = framework::gui;
    const auto type = gui::paper_typography(frame_gui);
    const bool free_cancel = abandon_review->job.delivery_failed;
    const char* action = free_cancel ? "Cancel job" : "Abandon job";
    const gui::PaperDialog dialog("##dm_abandon_host", "##dm_abandon_job", action,
                                  390.f * gui::paper_scale(type), type);
    if (!dialog) return;
    if (leaving_pause || abandon_review->site != site || dialog.close_requested() ||
        ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        dialog.close();
        abandon_review.reset();
        return;
    }
    ImGui::TextWrapped("%s %s? This ends the contract for this save.", free_cancel ? "Cancel" : "Abandon",
                       abandon_review->job.title.c_str());
    if (free_cancel) {
        ImGui::TextWrapped("No cash or reputation penalty. Vehicle delivery will stop.");
    } else {
        const std::lock_guard lock(session_mutex);
        if (session.site == site) {
            const int fee = abandon_review->job.ready_to_submit ? 0 : mission_cash_penalties(abandon_review->job.id).abandon;
            if (fee > 0) ImGui::Text("Cash penalty  $%d", fee);
            if (session.reputation_enabled && session.reputation_penalties.abandon > 0)
                ImGui::Text("Reputation penalty  %d points", session.reputation_penalties.abandon);
        }
    }
    const bool cancel = gui::paper_button(free_cancel ? "Keep job" : "Cancel");
    ImGui::SameLine();
    const bool confirm = gui::paper_button(action, {}, gui::PaperAction::primary);
    if (!cancel && !confirm) return;
    if (confirm) {
        const auto result = end_contract(site, abandon_review->job.id, free_cancel);
        if (result != DM_RESULT_OK && api && api->Toast)
            api->Toast(free_cancel ? "Delivery status changed. The job was not canceled." :
                       result == DM_RESULT_ERROR ? "Could not abandon this job. Check your balance and try again." :
                                                 "This job is no longer available to abandon.");
    }
    dialog.close();
    abandon_review.reset();
}

std::vector<TaskProgressBytes> paused_level_progress(uintptr_t site) {
    uint32_t tick = 0;
    if (!read_game(site + gameplay_tick_offset, tick)) return {};
    std::vector<LevelPreview> accepted_levels;
    {
        const std::lock_guard lock(session_mutex);
        if (!solo_session(site) || session.preview_tick != tick) return {};
        for (const auto& level : session.objective_previews.levels) {
            const auto offer = session.offers.find(level.mission_id);
            if (offer != session.offers.end() && offer->second.phase == Phase::accepted)
                accepted_levels.push_back(level);
        }
    }
    if (accepted_levels.empty()) return {};

    const auto native = native_range(site + task_progress_offset, task_progress_stride);
    if (!native) return {};
    const size_t native_count = native->count;
    size_t count = native_count;
    for (const auto& level : accepted_levels) count = std::max(count, level.task_index + 1);
    std::vector<TaskProgressBytes> progress(count);
    if (native_count && !copy_from_game(native->first, progress.data(), native_count * task_progress_stride)) return {};
    for (const auto& level : accepted_levels) {
        auto& task = progress[level.task_index].bytes;
        std::memcpy(task.data() + task_level_fraction_offset, &level.fraction_bits, sizeof level.fraction_bits);
        std::memcpy(task.data() + task_level_red_cells_offset, &level.red_cells, sizeof level.red_cells);
    }
    return progress;
}

int draw_pause(uintptr_t site, unsigned a, uintptr_t b, bool c, unsigned d, unsigned e,
               uintptr_t f, uintptr_t g, uintptr_t h, uintptr_t i, uintptr_t j, bool k,
               uintptr_t l, uintptr_t m, unsigned n, uintptr_t o) {
    frame_gui = framework::gui::capture(*api);
    const auto draw = reinterpret_cast<PauseMenu>(original_pause);
    std::vector<uint8_t> hidden;
    PauseJobsView view;
    std::vector<TaskProgressBytes> progress;
    std::vector<ActiveJobRow> active;
    bool projected = false;
    if (enabled.load()) {
        try {
            {
                const std::lock_guard lock(session_mutex);
                if (session.site == site && (session.offers_ready || has_visibility_rules()))
                    hidden = hidden_missions(site, MissionView::pause);
            }
            active = active_job_rows(site);
            if (std::any_of(hidden.begin(), hidden.end(), [](uint8_t hide) { return hide; }) ||
                std::any_of(active.begin(), active.end(), [](const auto& job) { return job.ready_to_submit; })) {
                projected = view.prepare(site, h, hidden);
                refresh_offer_previews(site);
            }
            if (projected) {
                for (size_t index = 0; index < view.missions.size(); ++index) {
                    int id = -1;
                    std::memcpy(&id, view.missions[index].bytes.data() + mission_id_offset, sizeof id);
                    if (std::any_of(active.begin(), active.end(), [id](const auto& job) {
                        return job.ready_to_submit && job.id == id;
                    })) view.completed[index] = 0;
                }
            }
            progress = paused_level_progress(site);
        } catch (const std::exception& error) {
            api->Log(mod_id, "Unable to draw site jobs: %s", error.what());
        }
    }
    // The current tick's preview fills in the accepted row until gameplay
    // resumes and the native evaluator supplies progress for this job.
    std::optional<BorrowedRange> display_progress;
    if (!progress.empty()) display_progress.emplace(site + task_progress_offset, borrow_vector(progress));
    const auto draw_stock = [&](uintptr_t tracking) {
        const auto prior = std::exchange(pause_site, site);
        const auto* prior_jobs = std::exchange(pause_active_jobs, &active);
        const auto prior_height = std::exchange(offer_list_height, 0.0f);
        const auto result = draw(site, a, b, c, d, e, f, g, tracking, i, j, k, l, m, n, o);
        pause_site = prior;
        pause_active_jobs = prior_jobs;
        offer_list_height = prior_height;
        return result;
    };
    int result;
    if (projected) {
        const BorrowedRange missions(site + site_missions_offset, borrow_vector(view.missions));
        const BorrowedRange completed(site + completed_missions_offset, borrow_vector(view.completed));
        const BorrowedRange tasks(site + gameplay_tasks_offset, borrow_vector(view.tasks));
        const auto tracking = borrow_vector(view.tracking);
        result = draw_stock(reinterpret_cast<uintptr_t>(&tracking));
        view.update_tracking();
    } else result = draw_stock(h);
    display_progress.reset();
    if (std::exchange(refresh_job_access_after_pause, false)) {
        try {
            const std::lock_guard lock(session_mutex);
            sync_mission_land(site);
        } catch (const std::exception& error) {
            api->Log(mod_id, "Could not grant job-site access: %s", error.what());
        }
    }
    if (const auto submission = std::exchange(requested_submission, {}); submission && !result) {
        try {
            auto review = submit_job(site, *submission);
            if (review.result == LO_OK) announce_submission(review);
            else inspection_review = std::move(review);
        } catch (const std::exception& error) {
            api->Log(mod_id, "Could not submit job: %s", error.what());
        }
    }
    bool close_reviews = result != 0;
    {
        const std::lock_guard lock(session_mutex);
        close_reviews |= !solo_session(site);
    }
    draw_inspection_review(site, close_reviews);
    draw_abandon_review(site, close_reviews);
    return result;
}

std::string expected_payout(std::optional<double> payout) {
    if (!payout) return "Unavailable";
    std::array<char, 64> buffer{};
    const auto result = std::to_chars(buffer.data(), buffer.data() + buffer.size(), *payout, std::chars_format::fixed, 2);
    if (result.ec != std::errc{}) return "Unavailable";
    std::string amount(buffer.data(), result.ptr);
    const auto decimal = amount.size() - 3;
    if (amount.compare(decimal, 3, ".00") == 0) amount.resize(decimal);
    for (auto pos = decimal; pos > 3;) {
        pos -= 3;
        amount.insert(pos, 1, ',');
    }
    return "$" + amount;
}

std::vector<PendingOfferRow> pending_rows(uintptr_t site, std::optional<uint64_t>* reputation = nullptr,
                                          const LO_ApiV9* land = land_job_site_api()) {
    const std::lock_guard lock(session_mutex);
    std::vector<PendingOfferRow> rows;
    if (!solo_session(site)) return rows;
    if (reputation && session.reputation_enabled) *reputation = session.reputation_points;
    const int abandon_penalty = session.reputation_enabled ? session.reputation_penalties.abandon : 0;
    bool inspection_possible = false;
    const bool has_inspection_penalty = (session.reputation_enabled && session.reputation_penalties.violations > 0) ||
        job_penalty_base(session.job_penalties) > 0 ||
        std::any_of(session.cash_penalties.begin(), session.cash_penalties.end(), [](const auto& entry) {
            return job_penalty_base(submission_penalty_rates(session.job_penalties, entry.second)) > 0;
        });
    if (has_inspection_penalty && mission_land_enabled()) {
        LO_JobSiteMode mode{};
        inspection_possible = land
            ? land->job_site_mode(site, &mode) != LO_OK || mode == LO_JOB_SITE_TRACKED
            : land_priced_job_api() || land_job_submission_api();
    }
    const int violation_penalty = session.reputation_enabled && inspection_possible ? session.reputation_penalties.violations : 0;
    const bool exponential_pricing = inspection_possible && (land || land_priced_job_api());
    const auto* placed = session.has_paid_vehicles ? placed_vehicle_api() : nullptr;
    const char* dependency_block = !placed ? "This mission needs Paid Vehicles 0.3.1 or later." :
        !placed->available(site) ? "Enable Paid Vehicles ownership to use mission vehicles." : nullptr;
    for (const auto& [id, offer] : session.offers) {
        if (offer.phase != Phase::pending) continue;
        const auto preview = session.objective_previews.lines.find(id);
        const auto payout = session.objective_previews.expected_payouts.find(id);
        const auto cash = mission_cash_penalties(id);
        std::string fine;
        if (exponential_pricing) {
            const auto rates = submission_penalty_rates(session.job_penalties, cash);
            const auto base = job_penalty_base(rates);
            if (base > 0) {
                const auto amount = "$" + std::to_string(static_cast<int64_t>(base));
                fine = base < std::round(rates.maximum)
                    ? "Fine from " + amount + ", rising with volume"
                    : "Fine " + amount;
            }
        }
        const int points = session.reputation_enabled ? mission_reputation(id).reward : 0;
        const char* blocked = nullptr;
        if (session.has_paid_vehicles && !offer.can_accept) {
            if (offer.unresolved) blocked = "This job's equipment requirements need map author review.";
            else if (!offer.equipment.empty() && offer.equipment.front().match == EquipmentMatch::unverified)
                blocked = "Equipment ownership could not be checked. Verify that Paid Vehicles ownership is enabled.";
            else blocked = missing_equipment_note;
        }
        if (session.has_paid_vehicles && offer.vehicle) {
            if (dependency_block) blocked = dependency_block;
            else if (mission_vehicle_status(site, id, *offer.vehicle, placed) != PV_PLACED_VEHICLE_OK)
                blocked = "This mission's vehicle or spawn location is unavailable.";
        }
        rows.push_back({id, offer.title, offer.brief,
                        expected_payout(payout == session.objective_previews.expected_payouts.end()
                            ? std::nullopt : std::optional{payout->second}),
                        points, abandon_penalty, violation_penalty, cash.abandon, std::move(fine),
                        preview == session.objective_previews.lines.end() ? std::vector<ObjectiveLine>{} : preview->second,
                        blocked, session.has_paid_vehicles ? offer.equipment : std::vector<EquipmentRequirement>{},
                        session.has_paid_vehicles && offer.vehicle && offer.vehicle->grant_access
                            ? offer.vehicle->model : std::string{}, offer.site_resources});
    }
    return rows;
}

#include "jobs_panel.inl"

// Both call sites can point to the same native paper text renderer.
enum class JobsLine { empty, tracking_help };

void draw_jobs_line(JobsLine line, uintptr_t sheet, unsigned font, uint64_t xy, const char* label, float gap,
                    unsigned ink) {
    const bool tracking = line == JobsLine::tracking_help;
    const auto original = tracking ? original_tracking_help : original_empty_text;
    try {
        bool has_jobs = false;
        if (pause_active_jobs) offer_list_height = draw_offer_list(xy, pause_site, *pause_active_jobs, &has_jobs);
        if (offer_list_height > 0.f) {
            if (!tracking && has_jobs) return;
            ImVec2 shifted;
            std::memcpy(&shifted, &xy, sizeof xy);
            shifted.y += offer_list_height;
            std::memcpy(&xy, &shifted, sizeof xy);
            const auto native_height = tracking ? original_tracking_help_height : original_empty_jobs_height;
            const auto spacing = tracking ? tracking_help_line_spacing : empty_jobs_line_spacing;
            offer_list_height += reinterpret_cast<PaperFontHeight>(native_height)(font) * spacing;
        }
    } catch (const std::exception& error) {
        api->Log(mod_id, "Unable to draw site offer: %s", error.what());
    }
    reinterpret_cast<PaperText>(original)(sheet, font, xy, label, gap, ink);
}

void draw_empty_jobs(uintptr_t sheet, unsigned font, uint64_t xy, const char* label, float gap, unsigned ink) {
    draw_jobs_line(JobsLine::empty, sheet, font, xy, label, gap, ink);
}

void draw_tracking_help(uintptr_t sheet, unsigned font, uint64_t xy, const char* label, float gap, unsigned ink) {
    draw_jobs_line(JobsLine::tracking_help, sheet, font, xy, label, gap, ink);
}
bool native_tracker_visible(uintptr_t caller_stack) {
    uint8_t hide_hud = 1;
    uint8_t hud_visible = 0;
    uint8_t obscured = 1;
    uint8_t tracker_visible = 0;
    return read_game(reinterpret_cast<uintptr_t>(api->game) + hide_hud_rva, hide_hud) && !hide_hud &&
           read_game(reinterpret_cast<uintptr_t>(api->game) + hud_visible_rva, hud_visible) && hud_visible == 1 &&
           read_game(caller_stack + hud_obscured_slot, obscured) && !obscured &&
           read_game(caller_stack + job_tracker_visible_slot, tracker_visible) && tracker_visible == 1;
}

float reserve_offer_list_height(void* original, unsigned font, float spacing) {
    const auto height = reinterpret_cast<PaperFontHeight>(original)(font);
    return std::max(height, std::exchange(offer_list_height, 0.f) / spacing);
}

float empty_jobs_height(unsigned font) {
    return reserve_offer_list_height(original_empty_jobs_height, font, empty_jobs_line_spacing);
}

float tracking_help_height(unsigned font) {
    return reserve_offer_list_height(original_tracking_help_height, font, tracking_help_line_spacing);
}

size_t pending_on(uintptr_t site) {
    const std::lock_guard lock(session_mutex);
    return solo_session(site) ? pending_count() : 0;
}

void draw_pending_tracker(size_t count) {
    const framework::gui::FrameScope frame(frame_gui);
    auto* font = static_cast<ImFont*>(frame_gui.font_bold);
    if (frame && font) framework::gui::hud_label(*font, frame_gui.scale, pending_label(count));
}

void start_native_tracker_content(float wrap) {
    reinterpret_cast<void (*)(float)>(original_native_tracker_wrap)(wrap);
    if (!tracker_pending_text) return;
    const framework::gui::FrameScope frame(frame_gui);
    if (!frame.has_window()) return;
    // The native paper window is open, and its mission rows follow this call.
    ImGui::TextUnformatted(tracker_pending_text);
    tracker_header_drawn = true;
}

__m128 draw_native_tracker(uintptr_t basis, bool done, uintptr_t progress, uintptr_t state, uintptr_t c,
                           float scale, uintptr_t missions, uintptr_t completed, const NativeRange* tracking) {
    const auto draw = reinterpret_cast<NativeTracker>(original_native_tracker);
    std::vector<uint8_t> flags;
    std::string pending_text;
    NativeRange filtered{};
    const auto range = native_range(reinterpret_cast<uintptr_t>(tracking), 1);
    if (range) {
        try {
            flags.resize(range->count);
            if (!flags.empty() && copy_from_game(range->first, flags.data(), flags.size())) {
                size_t pending = 0;
                {
                    const std::lock_guard lock(session_mutex);
                    const auto site = basis - tracker_site_offset;
                    if (session.site == site && has_visibility_rules()) {
                        const auto hidden = hidden_missions(site);
                        for (size_t i = 0; i < std::min(flags.size(), hidden.size()); ++i)
                            if (hidden[i]) flags[i] = 0;
                        if (solo_session(site) && pending_tracker_installed.load()) pending = pending_count();
                    }
                }
                filtered = borrow_vector(flags);
                tracking = &filtered;
                if (pending) pending_text = pending_label(pending);
            }
        } catch (const std::exception& error) {
            api->Log(mod_id, "Unable to filter tracked jobs: %s", error.what());
        }
    }
    const auto previous = std::exchange(tracker_pending_text, pending_text.empty() ? nullptr : pending_text.c_str());
    const auto result = draw(basis, done, progress, state, c, scale, missions, completed, tracking);
    tracker_pending_text = previous;
    return result;
}

void draw_hud_detail(uintptr_t site, bool detail) {
    // HookCall reaches this wrapper by a jump. The return address and stack
    // slots therefore still belong to the native HUD draw's call site.
    const auto caller_stack = reinterpret_cast<uintptr_t>(_AddressOfReturnAddress()) + sizeof(uintptr_t);
    const auto return_address = reinterpret_cast<uintptr_t>(_ReturnAddress());
    const auto pending = enabled.load() && return_address == reinterpret_cast<uintptr_t>(api->game) + hud_detail_call + 5 &&
                         native_tracker_visible(caller_stack) ? pending_on(site) : 0;
    reinterpret_cast<HudDetail>(original_hud_detail)(site, detail);
    const bool header_drawn = std::exchange(tracker_header_drawn, false);
    if (pending && !header_drawn) {
        frame_gui = framework::gui::capture(*api);
        draw_pending_tracker(pending);
    }
}

void frame(uintptr_t site) {
    // Only the manager closes the session. A missing frame site can occur during loading.
    if (site && enabled.load()) {
        try {
            const std::lock_guard lock(session_mutex);
            const auto now = GetTickCount64();
            if (solo_session(site) && now >= session.next_equipment_check) {
                session.next_equipment_check = now + 500;
                const bool was_ready = session.offers_ready;
                update_offers();
                if (!was_ready && session.offers_ready && land_job_api()) sync_mission_land(site);
                grant_completion_unlocks(site);
                const auto needs_market = session.has_paid_vehicles &&
                    std::any_of(session.offers.begin(), session.offers.end(), [](const auto& entry) {
                    const auto& offer = entry.second;
                    return (offer.phase == Phase::pending || offer.phase == Phase::waiting_for_equipment ||
                            offer.phase == Phase::queued) &&
                           requires_equipment(offer);
                });
                if (needs_market) refresh_equipment_offers(site, paid_vehicles_api());
                uint32_t tick = 0;
                if (session.offers_ready && read_game(site + gameplay_tick_offset, tick)) {
                    if (session.has_paid_vehicles && (!session.vehicle_loans.empty() ||
                        std::any_of(session.offers.begin(), session.offers.end(), [](const auto& entry) {
                            return entry.second.phase == Phase::accepted && entry.second.vehicle;
                        })))
                        update_mission_vehicles(site, tick, placed_vehicle_api(), now);
                    advance_offer_pacing(site, tick, now);
                    sync_mission_land(site);
                }
            }
        } catch (const std::exception& error) {
            api->Log(mod_id, "Unable to check job equipment: %s", error.what());
        }
    }
    frame_gui = framework::gui::capture(*api);
}

}

bool initialize_player_offers(const MLApi& loader) {
    static_assert(IMGUI_VERSION_NUM == 19290);
    api = &loader;
    const bool installed =
        api->HookCall(mod_id, load_mission_call, mission_update, reinterpret_cast<void*>(&load_mission), &original_load) &&
        api->HookCall(mod_id, tick_mission_call, mission_update, reinterpret_cast<void*>(&tick_mission), &original_tick) &&
        api->HookCall(mod_id, level_markers_call, level_markers_rva, reinterpret_cast<void*>(&draw_level_markers),
                      &original_level_markers) &&
        api->HookCall(mod_id, pause_menu_call, pause_menu, reinterpret_cast<void*>(&draw_pause), &original_pause) &&
        api->HookCall(mod_id, empty_jobs_text_call, paper_text, reinterpret_cast<void*>(&draw_empty_jobs), &original_empty_text) &&
        api->HookCall(mod_id, tracking_help_text_call, paper_text, reinterpret_cast<void*>(&draw_tracking_help),
                      &original_tracking_help) &&
        api->HookCall(mod_id, empty_jobs_height_call, paper_font_height, reinterpret_cast<void*>(&empty_jobs_height),
                      &original_empty_jobs_height) &&
        api->HookCall(mod_id, tracking_help_height_call, paper_font_height, reinterpret_cast<void*>(&tracking_help_height),
                      &original_tracking_help_height) &&
        api->HookCall(mod_id, native_tracker_call, native_tracker, reinterpret_cast<void*>(&draw_native_tracker),
                      &original_native_tracker) &&
        framework::gui::subscribe_frame(*api, mod_id, frame);
    if (installed) {
        payout_tracking_installed =
            api->HookCall(mod_id, credit_loaded_task_call, credit_task_rva,
                          reinterpret_cast<void*>(&credit_loaded_task), &original_credit_loaded) &&
            api->HookCall(mod_id, credit_updated_task_call, credit_task_rva,
                          reinterpret_cast<void*>(&credit_updated_task), &original_credit_updated) &&
            api->HookCall(mod_id, credit_queued_task_call, credit_task_rva,
                          reinterpret_cast<void*>(&credit_queued_task), &original_credit_queued);
        if (!payout_tracking_installed.load()) api->Log(mod_id, "Actual mission payout tracking unavailable");
        const bool hud_visibility_verified =
            matches_native(api->game, 0x9745C0, {0xe8, 0x5b, 0xf2, 0x20, 0x00, 0x44, 0x0f, 0xb6, 0x78, 0x5f}) &&
            matches_native(api->game, 0xB8382F, {0x48, 0x8d, 0x05, 0x2a, 0x27, 0x51, 0x01}) &&
            matches_native(api->game, 0x97488A, {0x80, 0x3d, 0x1f, 0x4e, 0x3b, 0x01, 0x00}) &&
            matches_native(api->game, 0x974929,
                {0x80, 0xbc, 0x24, 0xad, 0x0a, 0x00, 0x00, 0x00, 0x0f, 0x85, 0x0a, 0x54, 0x00, 0x00,
                 0x80, 0xbc, 0x24, 0xb3, 0x0a, 0x00, 0x00, 0x00, 0x74, 0x13, 0x45, 0x84, 0xff, 0x74, 0x0e});
        pending_tracker_installed = hud_visibility_verified &&
                                    api->HookCall(mod_id, native_tracker_wrap_call, push_text_wrap,
                                                 reinterpret_cast<void*>(&start_native_tracker_content),
                                                 &original_native_tracker_wrap) &&
                                    api->HookCall(mod_id, hud_detail_call, hud_detail,
                                                 reinterpret_cast<void*>(&draw_hud_detail), &original_hud_detail) != 0;
        if (!pending_tracker_installed.load()) api->Log(mod_id, "Pending job tracker hook unavailable");
    }
    hooks_ready = installed && payout_tracking_installed.load();
    if (hooks_ready) api->Log(mod_id, "Mission hooks ready. Gameplay requires Save Manager 0.1.2.");
    return hooks_ready;
}
}

extern "C" __declspec(dllexport) const SMProvider* SMGetProvider(const SMApi* runtime) {
    if (!dynamic_missions::hooks_ready || !runtime || runtime->version != SM_API_VERSION ||
        runtime->size < sizeof(SMApi) || !runtime->read || !runtime->commit || !runtime->generate_id ||
        !runtime->context) return nullptr;
    dynamic_missions::save_manager = runtime;
    return &dynamic_missions::checkpoint_provider;
}

extern "C" __declspec(dllexport) void DTRegisterNewSaveSettings(const DTNewSaveRuntime* runtime) {
    if (dynamic_missions::hooks_ready && dynamic_missions::save_manager)
        framework::gui::new_save::register_section(runtime, dynamic_missions::mission_provider, 300);
}

extern "C" __declspec(dllexport) const DMMissionApi* DMGetMissionApi(uint32_t version) {
    if (version == DM_MISSION_API_V1) return &dynamic_missions::mission_api;
    if (version == DM_MISSION_API_V2) return &dynamic_missions::mission_api_v2.base;
    return nullptr;
}
