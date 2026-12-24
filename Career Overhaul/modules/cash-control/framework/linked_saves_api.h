#ifndef DIRT_TOWN_LINKED_SAVES_API_H
#define DIRT_TOWN_LINKED_SAVES_API_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define LS_API_VERSION 1
#define LS_ID_CAPACITY 33
#define LS_NAME_CAPACITY 128

typedef enum LSResult {
    LS_OK, LS_END, LS_UNAVAILABLE, LS_INVALID_ARGUMENT, LS_NOT_FOUND, LS_BUSY,
    LS_MAP_UNAVAILABLE, LS_CHECKPOINT_MISSING, LS_CONFLICT, LS_IO_ERROR
} LSResult;

typedef enum LSState { LS_UNLINKED, LS_RESOLVING, LS_READY, LS_FAILED } LSState;
typedef enum LSLaunchKind { LS_NEW_RUN = 1, LS_FIRST_VISIT, LS_RESUME } LSLaunchKind;
typedef enum LSEvent {
    LS_CONTEXT_READY, LS_SITE_OPENED, LS_CHECKPOINT_COMMITTED, LS_LAUNCH_FAILED,
    LS_LAUNCH_CANCELED, LS_SITE_CLOSED
} LSEvent;
typedef enum LSEntryKind { LS_GROUP = 1, LS_RUN, LS_SLOT, LS_CHECKPOINT } LSEntryKind;
typedef enum LSSlotState { LS_UNVISITED, LS_INTERRUPTED, LS_HAS_CHECKPOINT, LS_MISSING_CHECKPOINT } LSSlotState;

typedef struct LSContext {
    uint32_t state, launch_kind;
    uint64_t request_id;
    char profile[LS_NAME_CAPACITY];
    char group[LS_ID_CAPACITY], run[LS_ID_CAPACITY], member[LS_ID_CAPACITY], checkpoint[LS_ID_CAPACITY];
} LSContext;

typedef struct LSEntry {
    uint32_t kind, slot_state, available, archived;
    uint64_t order;
    char group[LS_ID_CAPACITY], run[LS_ID_CAPACITY], member[LS_ID_CAPACITY], checkpoint[LS_ID_CAPACITY];
    char name[LS_NAME_CAPACITY];
} LSEntry;

typedef struct LSLaunch {
    uint32_t kind;
    char group[LS_ID_CAPACITY], run[LS_ID_CAPACITY], member[LS_ID_CAPACITY], checkpoint[LS_ID_CAPACITY];
} LSLaunch;

typedef void (*LSObserver)(uint32_t event, const LSContext* context, void* user);

typedef struct LSApi {
    uint32_t version, size;
    int32_t (*context)(LSContext* out);
    /* Null filter matches all entries. Otherwise nonempty IDs in the filter must match. */
    int32_t (*entry)(uint32_t kind, const LSLaunch* filter, uint32_t index, LSEntry* out);
    int32_t (*launch)(const LSLaunch* selection, uint64_t* request_id);
    int32_t (*rename_run)(const char* run, const char* name);
    int32_t (*archive_run)(const char* run, uint32_t archived);
    int32_t (*subscribe)(LSObserver observer, void* user, uint64_t* subscription);
    int32_t (*unsubscribe)(uint64_t subscription);
    /* Available when size includes this field. Look up a configured local site's group and member. */
    int32_t (*map_member)(const wchar_t* site_file, LSEntry* out);
    /* Nonzero when the current New Save Settings draft will enroll this save. */
    int32_t (*new_save_linked)(void);
} LSApi;

typedef const LSApi* (*LSGetApiFn)(uint32_t version);

#ifdef __cplusplus
}
#endif
#endif
