#ifndef DYNAMIC_MISSIONS_API_H
#define DYNAMIC_MISSIONS_API_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DM_MISSION_API_V1 1u
#define DM_MISSION_API_V2 2u
#define DM_PAYOUT_UNAVAILABLE (-1.0)

enum DMMissionResult {
    DM_RESULT_OK = 0,
    DM_RESULT_UNAVAILABLE = -1,
    DM_RESULT_LOADING = -2,
    DM_RESULT_INVALID_ARGUMENT = -3,
    DM_RESULT_UNKNOWN_OFFER = -4,
    DM_RESULT_ALREADY_DECIDED = -5,
    DM_RESULT_ERROR = -6,
    DM_RESULT_LOCKED = -7, /* Unlock before accepting or rejecting. */
    DM_RESULT_EQUIPMENT_REQUIRED = -8,
    DM_RESULT_NOT_OFFERED = -9,
    DM_RESULT_VEHICLE_UNAVAILABLE = -10,
    DM_RESULT_NOT_ACTIVE = -11
};

enum DMMissionOfferState {
    DM_OFFER_PENDING = 0,
    DM_OFFER_ACCEPTED = 1,
    DM_OFFER_REJECTED = 2,
    DM_OFFER_COMPLETED = 3,
    DM_OFFER_LOCKED = 4, /* Hidden until a completion reward or API call unlocks it. */
    DM_OFFER_WAITING_FOR_EQUIPMENT = 5, /* Hidden until equipment makes it eligible. */
    DM_OFFER_QUEUED = 6, /* Eligible for the scheduled draw. */
    DM_OFFER_ABANDONED = 7 /* Returned by the v2 API. */
};

typedef struct DMMissionOffer {
    int32_t mission_id; /* Native mission ID, scoped to the map. */
    int32_t state;      /* DMMissionOfferState */
    const char* title;  /* UTF-8, valid for this visitor call only. */
    const char* brief;  /* UTF-8, valid for this visitor call only. */
    double actual_payout; /* Total credited to date, or DM_PAYOUT_UNAVAILABLE. */
} DMMissionOffer;

typedef void (*DMMissionOfferVisitor)(const DMMissionOffer* offer, void* user);

typedef struct DMMissionApi {
    uint32_t version;
    uint32_t size;
    /* Use the current site from a main-thread ML_TICK or ML_FRAME callback. */
    /* Visits a snapshot of the site's dynamic offers, including locked offers, in mission ID order. */
    int32_t (*visit_offers)(uintptr_t site, DMMissionOfferVisitor visitor, void* user);
    /* Decide a pending offer with DM_OFFER_ACCEPTED or DM_OFFER_REJECTED. */
    int32_t (*decide_offer)(uintptr_t site, int32_t mission_id, int32_t decision);
    /* Unlock a mission immediately or for the scheduled draw, as set by the map author.
       Repeated calls leave an unlocked mission's current state alone. */
    int32_t (*unlock_offer)(uintptr_t site, int32_t mission_id);
    uint32_t offer_size; /* Size of DMMissionOffer passed to the visitor. */
} DMMissionApi;

typedef struct DMMissionApiV2 {
    DMMissionApi base; /* Reports version 2 and size sizeof(DMMissionApiV2). */
    /* Ends an accepted job before submission. Charges the configured fee if objectives are unfinished.
       The job remains active if the fee cannot be charged. Repeating an abandonment succeeds. */
    int32_t (*abandon_offer)(uintptr_t site, int32_t mission_id);
} DMMissionApiV2;

/* Resolve DMGetMissionApi on the loaded Dynamic Missions DLL. */
typedef const DMMissionApi* (*DMGetMissionApiFn)(uint32_t version);

#ifdef __cplusplus
}
#endif

#endif
