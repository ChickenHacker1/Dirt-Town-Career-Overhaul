#ifndef CAREER_SAVE_MANAGER_API_H
#define CAREER_SAVE_MANAGER_API_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#define SM_API_VERSION 1
#define SM_ID_CAPACITY 33
typedef enum SMResult {
    SM_OK, SM_MISSING, SM_INVALID, SM_UNAVAILABLE, SM_CONFLICT, SM_BUSY, SM_IO_ERROR, SM_RECOVERY, SM_ALREADY_COMMITTED
} SMResult;
typedef enum SMRole { SM_UNKNOWN, SM_SOLO, SM_HOST, SM_GUEST } SMRole;
typedef enum SMScope { SM_CHECKPOINT, SM_PLAYTHROUGH, SM_RUN, SM_PROFILE } SMScope;
typedef enum SMEvent {
    SM_LAUNCH_REQUESTED, SM_LAUNCH_CANCELED, SM_IDENTITY_RESOLVED, SM_SESSION_READY,
    SM_CHECKPOINT_PREPARING, SM_CHECKPOINT_COMMITTED, SM_CHECKPOINT_FAILED,
    SM_TRANSACTION_COMMITTED, SM_TRANSACTION_FAILED, SM_RECOVERY_REQUIRED, SM_SESSION_CLOSED
} SMEvent;
typedef struct SMContext {
    uint32_t size, role, ready;
    char session[33], profile[33], playthrough[33], checkpoint[33], group[33], run[33], member[33];
} SMContext;
typedef struct SMRecord {
    const char *module_id, *key;
    uint32_t scope, version;
    uint64_t revision;
    const void* bytes;
    uint32_t length;
} SMRecord;
typedef int32_t (*SMVisitor)(const SMRecord*, void*);
typedef void (*SMObserver)(uint32_t event, const SMContext*, const char* operation_id, void*);
typedef struct SMProvider {
    uint32_t size, api_version;
    const char *module_id, *module_version;
    uint32_t data_version, scope_mask; /* 1u << SMScope */
    void* user;
    SMVisitor validate;
    SMVisitor restore;
    int32_t (*collect)(const SMContext*, SMVisitor emit, void* sink, void* user);
    int32_t (*migrate)(const SMRecord*, SMVisitor emit, void* sink, void* user);
    SMObserver observe;
    /* Native effect providers must remember the operation ID in their durable result.
       For check_only, return SM_OK for applied, SM_MISSING for definitely absent,
       SM_RECOVERY when ambiguous. Never repeat an effect while checking. */
    int32_t (*effect)(const char* operation_id, int32_t check_only, void* user);
} SMProvider;
typedef struct SMTransaction {
    uint32_t size;
    const char *session, *id, *effect_provider;
    const SMRecord* changes;
    uint32_t count;
} SMTransaction;
typedef struct SMApi {
    uint32_t version, size;
    int32_t (*register_provider)(const SMProvider*);
    int32_t (*context)(SMContext*);
    int32_t (*read)(const char* module_id, uint32_t scope, const char* key, SMVisitor, void*);
    int32_t (*commit)(const SMTransaction*);
    int32_t (*recover)(void);
    int32_t (*generate_id)(char out[33]);
} SMApi;
/* Keep the original V1 prefix size stable for providers built against 0.1.2.
   Check base.size before accessing this extension. */
typedef struct SMApiWithLaunch {
    SMApi base;
    /* Optional tail since 0.1.3. Game thread only, after identity resolution.
       The borrowed site is valid only for this session. Never persist it. */
    int32_t (*launch_info)(uintptr_t* site, uint32_t* resumed);
} SMApiWithLaunch;
/* Optional site validation since 0.1.9. Both V1 prefixes remain unchanged.
   prepare_site runs after all restores, before opening the wallet. Read only.
   Return SM_OK for an inactive site. Any failure requires a fresh launch. */
typedef struct SMProviderWithSite {
    SMProvider base;
    int32_t (*prepare_site)(const SMContext*, void* user);
} SMProviderWithSite;
typedef struct SMApiWithSite {
    SMApiWithLaunch launch;
    /* For fatal errors discovered during play. Game thread, current session only. */
    int32_t (*fail_site)(const char* session, const char* module_id, const char* detail);
} SMApiWithSite;
/* Optional V1 extension since 0.1.13. The scope is the effective account
   selected at launch, including SM_PROFILE for global and guest credits.
   Query on the game thread with the current ready session ID. */
typedef struct SMApiWithWallet {
    SMApiWithSite site;
    int32_t (*wallet_scope)(const char* session, uint32_t* scope);
} SMApiWithWallet;
/* Optional Cash Control companion since 0.1.4. Called on the game thread.
   open selects credits after identity resolution, before the game's store.
   snapshot borrows a validated durable row before and after native effects.
   Return SM_MISSING only for a native account (including a guest). */
typedef struct SMWallet {
    uint32_t size;
    int32_t (*open)(const SMContext*, const wchar_t* profile_root, double* credits);
    int32_t (*flush)(void);
    int32_t (*snapshot)(const char* operation, SMRecord* row);
} SMWallet;
typedef const SMWallet* (*SMGetWalletFn)(uint32_t version);
/* Optional DLL export SMGetProvider. Save Manager discovers this after DLL startup,
   before site launch. Return NULL for unsupported versions. Do not also call
   register_provider with the same ID. */
typedef const SMProvider* (*SMGetProviderFn)(const SMApi* runtime);
typedef const SMApi* (*SMGetApiFn)(uint32_t version);
#ifdef __cplusplus
}
#endif
#endif
