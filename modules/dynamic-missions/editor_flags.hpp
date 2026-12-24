#pragma once

#include "mission_requirements.hpp"
#include "job_penalties.hpp"

#include <filesystem>
#include <cstdint>
#include <map>
#include <set>

namespace dynamic_missions {

using MissionIds = std::set<int>;
using MissionUnlockRewards = std::map<int, int>;
using MissionPrerequisites = std::map<int, MissionIds>;

inline constexpr int max_mission_reputation = 1'000'000;

struct MissionReputation {
    int required = 0;
    int reward = 1;
};

struct ReputationPenalties {
    int abandon = 0;
    int violations = 0;
};

struct MissionVehicle {
    std::string model;
    std::string existing_name;
    bool spawn = false;
    bool grant_access = false;
    float x = 0.f;
    float z = 0.f;
    float yaw = 0.f;
};

bool valid_mission_vehicle(const MissionVehicle& vehicle);

struct OfferFile {
    MissionIds dynamic_ids;
    std::map<int, RequirementOverrides> requirements;
    MissionIds api_unlock_ids;
    std::map<int, MissionVehicle> vehicles;
    MissionUnlockRewards unlock_rewards;
    MissionIds scheduled_unlock_ids;
    bool debug_fast_offers = false;
    MissionPrerequisites prerequisites;
    std::map<int, int> parcel_purchase_unlocks;
    JobPenaltyRates job_penalties;
    bool reputation_enabled = false;
    std::map<int, MissionReputation> reputation;
    ReputationPenalties reputation_penalties;
    std::map<int, MissionCashPenalties> cash_penalties;
    // Only an explicit contract = false opts out of the scheduled draw.
    MissionIds regular_ids;
};

MissionIds mission_prerequisites(const OfferFile& offers, int target);
bool can_add_prerequisite(const OfferFile& offers, int target, int source);
bool set_mission_prerequisite(OfferFile& offers, int target, int source, bool required);
bool can_set_unlock_reward(const OfferFile& offers, int source, int target);
bool prune_unlock_rewards(OfferFile& offers, const MissionIds& mission_ids);
bool is_local_site(const std::filesystem::path& site, const std::filesystem::path& sites_root);
std::filesystem::path offer_flags_path(const std::filesystem::path& site);
OfferFile load_offer_file(const std::filesystem::path& path);
MissionIds add_default_contracts(OfferFile& offers, const MissionIds& ids);
void save_offer_file(const std::filesystem::path& path, const OfferFile& offers);

}
