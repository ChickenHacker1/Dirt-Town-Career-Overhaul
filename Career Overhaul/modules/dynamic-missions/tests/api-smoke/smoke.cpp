#include "modloader.h"
#include "../../package/dynamic_missions/dynamic_missions_api.h"

#include <array>
#include <cstring>

namespace {

constexpr char mod_id[] = "dt_mission_api_smoke";
constexpr std::array titles{
    "API Smoke - Flat Pad", "API Smoke - Reject", "API Smoke - Unlock", "API Smoke - Keep Locked"
};
constexpr std::array briefs{
    "A flat pad that meets the native objective.", "A pending offer for the rejection test.",
    "This offer becomes pending after the API unlock.", "This mission stays locked throughout the test."
};
constexpr char paid_title[] = "API Smoke - Paid Dozer";
constexpr char paid_brief[] = "Sit in the dozer after accepting to earn the test payout.";
constexpr double test_payout = 100.0;
using States = std::array<int32_t, titles.size()>;
constexpr States fresh{DM_OFFER_PENDING, DM_OFFER_PENDING, DM_OFFER_LOCKED, DM_OFFER_LOCKED};
constexpr States unlocked{DM_OFFER_PENDING, DM_OFFER_PENDING, DM_OFFER_PENDING, DM_OFFER_LOCKED};
constexpr States decided{DM_OFFER_ACCEPTED, DM_OFFER_REJECTED, DM_OFFER_PENDING, DM_OFFER_LOCKED};
constexpr States completed{DM_OFFER_COMPLETED, DM_OFFER_REJECTED, DM_OFFER_PENDING, DM_OFFER_LOCKED};

const MLApi* loader;
const DMMissionApi* missions;
uintptr_t last_site;
bool announced;
bool ran_here;
ULONGLONG completion_deadline;
ULONGLONG next_setting_read;

struct Snapshot {
    States states{-1, -1, -1, -1};
    size_t seen = 0;
    bool matches = true;
    bool check_payout = false;
    double actual_payout = DM_PAYOUT_UNAVAILABLE;
};

void collect(const DMMissionOffer* offer, void* user) {
    auto& snapshot = *static_cast<Snapshot*>(user);
    const auto index = snapshot.seen++;
    if (index == 0) {
        snapshot.check_payout = std::strcmp(offer->title, paid_title) == 0 &&
                               std::strcmp(offer->brief, paid_brief) == 0;
        snapshot.actual_payout = offer->actual_payout;
    }
    if (index >= titles.size() || offer->mission_id != static_cast<int32_t>(index) ||
        (!(index == 0 && snapshot.check_payout) &&
         (std::strcmp(offer->title, titles[index]) != 0 || std::strcmp(offer->brief, briefs[index]) != 0))) {
        snapshot.matches = false;
        return;
    }
    snapshot.states[index] = offer->state;
}

bool snapshot_at(uintptr_t site, Snapshot& snapshot) {
    const auto result = missions->visit_offers(site, &collect, &snapshot);
    return result == DM_RESULT_OK && snapshot.matches && snapshot.seen == titles.size();
}

bool expect(int32_t result, int32_t expected, const char* step) {
    if (result == expected) {
        loader->Log(mod_id, "PASS %s", step);
        return true;
    }
    loader->Log(mod_id, "FAIL %s (result %d, expected %d)", step, result, expected);
    loader->Toast("Mission API smoke test failed. See the mod loader log.");
    return false;
}

bool expect_states(uintptr_t site, const States& expected, const char* step) {
    Snapshot snapshot;
    if (snapshot_at(site, snapshot) && snapshot.states == expected) return expect(0, 0, step);
    const auto& s = snapshot.states;
    loader->Log(mod_id, "FAIL %s (states %d, %d, %d, %d)", step, s[0], s[1], s[2], s[3]);
    loader->Toast("Mission API smoke test failed. See the mod loader log.");
    return false;
}

bool verify_payout(const Snapshot& snapshot, double expected, const char* stage) {
    if (!snapshot.check_payout) return true;
    if (snapshot.actual_payout == expected) {
        loader->Log(mod_id, "PASS actual payout %.2f %s", expected, stage);
        return true;
    }
    loader->Log(mod_id, "FAIL actual payout %.2f %s, expected %.2f", snapshot.actual_payout, stage, expected);
    loader->Toast("Mission payout smoke test failed. See the mod loader log.");
    return false;
}

void run(uintptr_t site, bool check_payout) {
    if (expect(missions->decide_offer(site, 2, DM_OFFER_ACCEPTED), DM_RESULT_LOCKED, "locked offer cannot be accepted") &&
        expect(missions->unlock_offer(site, 99), DM_RESULT_UNKNOWN_OFFER, "unknown mission ID rejected") &&
        expect(missions->unlock_offer(site, 2), DM_RESULT_OK, "API-only mission unlocked") &&
        expect(missions->unlock_offer(site, 2), DM_RESULT_OK, "repeat unlock succeeded") &&
        expect_states(site, unlocked, "unlock exposed one pending offer and left the other locked") &&
        expect(missions->decide_offer(site, 0, DM_OFFER_ACCEPTED), DM_RESULT_OK, "pending mission accepted") &&
        expect(missions->decide_offer(site, 1, DM_OFFER_REJECTED), DM_RESULT_OK, "pending mission rejected") &&
        expect(missions->decide_offer(site, 1, DM_OFFER_ACCEPTED), DM_RESULT_ALREADY_DECIDED,
               "rejected mission cannot be accepted") &&
        expect_states(site, decided, "accept and reject visible in the same callback")) {
        completion_deadline = GetTickCount64() + (check_payout ? 180000 : 30000);
        if (check_payout) {
            Snapshot snapshot;
            if (snapshot_at(site, snapshot)) verify_payout(snapshot, 0.0, "before doing the job");
            loader->Toast("Payout test armed. Get into the dozer.");
        }
    }
}

void frame(uintptr_t site) {
    if (last_site != site) {
        last_site = site;
        announced = false;
        ran_here = false;
        completion_deadline = 0;
        next_setting_read = 0;
    }
    if (!site) return;
    if (!missions) {
        const auto module = GetModuleHandleW(L"dynamic_missions.dll");
        const auto get = module ? reinterpret_cast<DMGetMissionApiFn>(
            GetProcAddress(module, "DMGetMissionApi")) : nullptr;
        const auto* candidate = get ? get(DM_MISSION_API_V1) : nullptr;
        if (!candidate || candidate->version != DM_MISSION_API_V1 || candidate->size < sizeof(DMMissionApi) ||
            candidate->offer_size < sizeof(DMMissionOffer)) return;
        missions = candidate;
        loader->Log(mod_id, "PASS resolved the public Dynamic Missions API export");
    }

    Snapshot snapshot;
    if (!snapshot_at(site, snapshot)) return;
    const auto queued_or_pending = [](int32_t state) { return state == DM_OFFER_QUEUED || state == DM_OFFER_PENDING; };
    const bool awaiting_release = snapshot.states != fresh && queued_or_pending(snapshot.states[0]) &&
        queued_or_pending(snapshot.states[1]) && snapshot.states[2] == DM_OFFER_LOCKED && snapshot.states[3] == DM_OFFER_LOCKED;
    if (!announced && awaiting_release) return;
    if (!announced) {
        announced = true;
        if (snapshot.states == fresh) {
            loader->Log(mod_id, "PASS fresh snapshot has two pending and two locked missions");
        } else if (snapshot.states == completed) {
            loader->Log(mod_id, "PASS reload restored completed, rejected, unlocked pending, and locked states");
            if (verify_payout(snapshot, test_payout, "after reload"))
                loader->Toast("Mission API smoke test passed after reload");
        } else {
            const auto& s = snapshot.states;
            loader->Log(mod_id, "Unexpected initial snapshot: %d, %d, %d, %d", s[0], s[1], s[2], s[3]);
        }
    }
    const auto now = GetTickCount64();
    if (!ran_here && snapshot.states == fresh && now >= next_setting_read) {
        next_setting_read = now + 250;
        char run_test[16]{};
        loader->Setting(mod_id, "run API smoke test", run_test, sizeof run_test);
        if (std::strcmp(run_test, "on") == 0) {
            ran_here = true;
            loader->SetSetting(mod_id, "run API smoke test", "off");
            run(site, snapshot.check_payout);
        }
    }
    if (completion_deadline && snapshot.states == completed) {
        completion_deadline = 0;
        loader->Log(mod_id, "PASS native completion reported by visit_offers");
        if (verify_payout(snapshot, test_payout, "on native completion"))
            loader->Toast("Mission API smoke test passed. Save and reload to verify persistence.");
    } else if (completion_deadline && now >= completion_deadline) {
        completion_deadline = 0;
        expect_states(site, completed, "native completion after accepting the test mission");
    }
}

}

BOOL WINAPI DllMain(HINSTANCE, DWORD reason, LPVOID) {
    if (reason != DLL_PROCESS_ATTACH) return TRUE;
    loader = MLBind();
    if (loader && loader->Subscribe(mod_id, ML_FRAME, reinterpret_cast<void*>(&frame)))
        loader->Log(mod_id, "Smoke-test mod ready. Use its run API smoke test setting to start.");
    return TRUE;
}
