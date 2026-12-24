# Dynamic Missions API

Native code mods can use the Dynamic Missions API to read the active single-player site's contract-style missions, including locked, pending, accepted, rejected, completed, and abandoned offers. Each entry includes its native mission ID and authored title and briefing. The API also accepts, rejects, unlocks, and abandons contract jobs and can unlock regular missions with an API lock.

In 0.1.77, gameplay requires Save Manager 0.1.2. Expect `DM_RESULT_UNAVAILABLE` before a managed session is ready, during recovery and after close. Editor functions remain independent. The provider registers automatically with Save Manager. A consumer must leave checkpoint collection and task payments to the provider.

With Land Ownership 0.1.40, parcel requirements use the playthrough's purchase history even after resale or a rewind. The history merges with recorded checkpoint events when the site is ready. Starting titles and ownership grants do not satisfy the purchase requirement.

Unconfigured native missions enter the scheduled pool without equipment requirements unless the player cleared **Default to contract jobs** in Save Manager. With that choice, unconfigured missions stay out of the offer snapshot. Authored contracts and unlock rules still apply. A per-mission `contract = false` keeps a regular mission out of this API. The API returns `DM_RESULT_UNAVAILABLE` for online sessions, including connections established after terrain loading. Reopen in single-player before requesting further changes.

## Connect from a game callback

Include [dynamic_missions_api.h](dynamic_missions_api.h) and resolve `DMGetMissionApi` on the loaded Dynamic Missions DLL. Request version 1 and check the returned table size. Call the API from a main-thread `ML_TICK` or `ML_FRAME` callback using that callback's `site`. A missing DLL, export, or API version means the integration is unavailable.

```cpp
#include <windows.h>
#include "dynamic_missions_api.h"

const DMMissionApi* find_mission_api() {
    HMODULE module = GetModuleHandleW(L"dynamic_missions.dll");
    if (!module) module = GetModuleHandleW(L"dynamic_missions.1.dll");
    if (!module) return nullptr;

    const auto get_api = reinterpret_cast<DMGetMissionApiFn>(
        GetProcAddress(module, "DMGetMissionApi"));
    const auto* api = get_api ? get_api(DM_MISSION_API_V1) : nullptr;
    return api && api->version == DM_MISSION_API_V1 && api->size >= sizeof(DMMissionApi) &&
           api->offer_size >= sizeof(DMMissionOffer) ? api : nullptr;
}

int32_t count_completed_missions(uintptr_t site, uint32_t& completed) {
    completed = 0;
    const auto* api = find_mission_api();
    if (!api) return DM_RESULT_UNAVAILABLE;
    return api->visit_offers(site, [](const DMMissionOffer* offer, void* user) {
        if (offer->state == DM_OFFER_COMPLETED) ++*static_cast<uint32_t*>(user);
    }, &completed);
}
```

For abandonment, request `DM_MISSION_API_V2`, check for version 2 and a size of at least `sizeof(DMMissionApiV2)`, then cast the returned pointer to `const DMMissionApiV2*`. Its `base` table provides the original calls.

## Read and decide on offers

`visit_offers` calls your visitor once per contract-style mission in mission ID order. Copy any text you need to keep beyond the visitor call. The visitor runs synchronously and can decide an offer. That change appears on the next visit. Visitors should return normally.

Mission IDs belong to their authored map. Compare snapshots from the same save and site to detect new completions. The first snapshot after loading a save can include earlier completions. Completion comes from Dirt Town's native mission state and is reported for accepted offers.

The `actual_payout` field gives the cumulative amount Dirt Town credited for this mission's tasks in the current save. An accepted mission can accumulate payments as its tasks finish. A known zero means the game has credited nothing. `DM_PAYOUT_UNAVAILABLE` covers offers that haven't been accepted and older accepted missions whose payment history was never recorded. Payouts recorded by the mod persist through the normal save.

An accepted contract continues to report `DM_OFFER_ACCEPTED` while it awaits player submission, including when its native objectives are already done. The player submits from **Esc → Jobs**. For jobs using Land Ownership inspection, a clean inspection or a confirmed payment completes the submission. Without an inspection, submitting completes the contract directly. Completion unlocks follow-up missions.

`decide_offer(site, mission_id, DM_OFFER_ACCEPTED)` accepts a pending job. With Paid Vehicles installed, the player must cover every equipment requirement. Without it, offers use native vehicle access and skip the configured vehicle delivery or loan. Use `DM_OFFER_REJECTED` to reject. These calls use the same decisions as the pause menu. The Jobs panel and HUD reflect the result on their next draw, and Dirt Town records the decision on its next normal save.

With Paid Vehicles installed, missions waiting for the player to own or afford at least one matching vehicle appear as `DM_OFFER_WAITING_FOR_EQUIPMENT`. Eligible missions appear as `DM_OFFER_QUEUED` until the scheduled draw gives the player the offer.

| Result | Meaning |
| --- | --- |
| `DM_RESULT_OK` | The unlock or decision succeeded, or the visitor received a snapshot. A site can have an empty snapshot. |
| `DM_RESULT_UNAVAILABLE` | The supplied site has no active Dynamic Missions session. |
| `DM_RESULT_LOADING` | The site's offers are still loading. Retry from a later game callback. |
| `DM_RESULT_INVALID_ARGUMENT` | The visitor is null, the ID is negative, or the decision is unsupported. |
| `DM_RESULT_UNKNOWN_OFFER` | The ID does not identify a dynamic offer in the current site. |
| `DM_RESULT_ALREADY_DECIDED` | The offer has already been accepted or rejected. |
| `DM_RESULT_ERROR` | The API could not read the mission state or apply the decision. |
| `DM_RESULT_LOCKED` | The mission must be unlocked before an offer decision, or an authored mission completion, parcel purchase, or reputation requirement is still outstanding. |
| `DM_RESULT_EQUIPMENT_REQUIRED` | The offer is waiting for equipment, or acceptance requires additional owned vehicles. |
| `DM_RESULT_NOT_OFFERED` | The eligible job is still queued for the scheduled draw. |
| `DM_RESULT_VEHICLE_UNAVAILABLE` | Paid Vehicles is installed and the mission's vehicle setup cannot run. Check the API version, spawn position, or named vehicle on the site. |

## Unlock a locked mission

Map authors can select **Start locked (API)** for either a regular or a contract-style mission. Contract-style missions appear as `DM_OFFER_LOCKED` in the offer snapshot. Use the authored mission ID for a regular API-locked mission.

When your condition is met, call `unlock_offer` for the authored mission ID. Regular missions become available immediately. On an API-locked contract, **Offer when unlocked → Immediately** makes it pending in that callback. **Trickle in** queues it for the random draw, subject to equipment eligibility. The API reports `DM_OFFER_QUEUED` or `DM_OFFER_WAITING_FOR_EQUIPMENT` until it becomes pending. Repeating the call succeeds for the unlocked mission and preserves its current state. The next normal game save records the unlock, including an unlocked mission still waiting for an offer. Fresh saves start locked.

```cpp
int32_t unlock_site_mission(uintptr_t site, int32_t mission_id) {
    const auto* api = find_mission_api();
    return api ? api->unlock_offer(site, mission_id) : DM_RESULT_UNAVAILABLE;
}
```

**Sequential Mission - Prerequisites** and **Sequential Mission - Rewards** edit the same set of prerequisites. Sequential missions unlock automatically once every prerequisite is completed. With compatible Land Ownership installed, **Unlock on parcel purchase** adds a purchase requirement to the authored conditions. Maps can also enable **Reputation required**. `unlock_offer` returns `DM_RESULT_LOCKED` while any authored completion, active parcel purchase, or active reputation condition is outstanding. For custom conditions handled by your code, use the current site's loader callback value and retry on `DM_RESULT_LOADING`.

## Abandon an active job

`abandon_offer(site, mission_id)` ends an accepted contract before submission, including one waiting for a vehicle delivery. It returns `DM_RESULT_NOT_ACTIVE` for a completed and submitted, pending, rejected, or locked job. Repeating a successful abandonment returns `DM_RESULT_OK`. The decision is recorded with the normal save.

The v2 snapshot reports `DM_OFFER_ABANDONED` and any payments already credited. The v1 snapshot reports the terminal `DM_OFFER_REJECTED` state. Abandoned jobs skip completion rewards.

After a failed vehicle delivery, abandoning while the delivery is still pending cancels the job without charging cash or reputation. After the vehicle arrives, normal penalties apply again. A normal abandonment applies the configured mission cash penalty when objectives are unfinished and the map's reputation loss when reputation is enabled. If the cash charge fails, the call returns `DM_RESULT_ERROR` and leaves the contract active. Repeating a successful abandonment leaves both balances unchanged.
