# Save Manager API v1

The public C headers live next to save_manager.dll in the package. See examples/provider.cpp in the source workspace for an independent checkpoint provider.

## Startup and lifetime

Resolve the exported SMGetApi function, call it with 1 and check for a non-null table with the expected version, size and function pointers. A null result means the runtime is unavailable. Use the stable loader ID save_manager when declaring a dependency on a supported loader. Check again after initialization and on site open.

For automatic discovery in 0.1.2, export `extern "C" __declspec(dllexport) const SMProvider* SMGetProvider(const SMApi* runtime)`. Check the API version, size and required callbacks. Return a process-lifetime provider table. Save Manager invokes this export during module discovery before the first menu or site, outside DLL initialization. It registers the result. An invalid result or duplicate disables the test configuration. An exported provider needs to be ready when queried.

Alternatively register once after startup and before the first site through SMApi. Choose one registration route. Set SMProvider.size, api_version, module_id, module_version, data_version, scope_mask and callbacks. The manager copies the table. Strings, callback code and user data must remain valid for the lifetime of the process. Never unload a registered provider. Exported APIs use the native x64 C calling convention.

Module and key names use 1–64 ASCII letters, digits, underscores, dots or hyphens. The mask uses one bit per scope, for example `1u << SM_PLAYTHROUGH`. A duplicate module ID returns SM_CONFLICT. A wrong table version or size returns SM_INVALID.

Call the API from the gameplay thread. Initialize SMContext.size before querying. Require ready before any transaction. Check session identity again after confirmation dialogs. IDs are opaque and fit in 33 bytes including the terminator. All buffers passed to a callback are borrowed for that call. Copy data you need later. Callbacks must not throw, start nested operations, retain native pointers or change registration.

Since 0.1.3 the optional SMApiWithLaunch extension adds `launch_info(&site, &resumed)`. Require `runtime->size >= sizeof(SMApiWithLaunch)` before casting the base pointer to the extended table. Call on the gameplay thread after identity resolution. A nonzero resumed flag means the native apply path ran. Use the role to exclude guest terrain data. The site address expires at close and must never be persisted. The launch draft remains available during the ready event. Consume it once, then defer trades until the manager exits its callback.

## Wallet scope

Since 0.1.13 the optional `SMApiWithWallet` extension preserves the V1, launch and site prefixes. Check `runtime->size >= sizeof(SMApiWithWallet)` and the function pointer before calling `wallet_scope(ctx.session, &scope)` with a `uint32_t` output on the game thread. Require a ready context and `SM_OK`. A stale session returns `SM_UNAVAILABLE`.

The result is `SM_PROFILE` for native global credits, guests and imported profile accounts, or `SM_PLAYTHROUGH` for a new isolated wallet. A playthrough ID alone does not guarantee the player can reopen that wallet. Paid Vehicles waits for a nonempty `ctx.checkpoint` before paid trades when either account belongs to the playthrough. Save Manager enforces this again before preparing a Paid Vehicles payment. Free grants and zero-value inventory changes need no payment effect.

## Site validation

Since 0.1.9, providers with site-dependent data can return the V1 prefix of an `SMProviderWithSite` and set its size to the full structure size. Check for `runtime->size >= sizeof(SMApiWithSite)` and the required functions before enabling this feature. Older V1 providers can keep their original tables. Land Ownership 0.1.41 requires both extensions.

Save Manager calls `prepare_site` after all checkpoint records have been restored and before opening the wallet or notifying ready observers. Use `launch_info` and read records during this callback. Transactions are disabled. Return SM_OK for a validated or inactive site. Any other result blocks this launch.

Call `fail_site(session, module_id, detail)` on the gameplay thread to explain a validation failure or report a fatal error later in play. Use the current session ID and a registered module ID. During gameplay this clears readiness and sends SM_RECOVERY_REQUIRED. Reopening the site is required. Reserve this for failures that make continued play unsafe. Ordinary declined trades and retryable file writes keep their existing behavior.

## Checkpoints

Each provider has a checkpoint budget of 128 KiB including one byte per emitted record. The manager handles encoding and checks the combined size, including module names, keys, versions and padding. Version 2 can hold all four current gameplay providers at their individual limits with one record each. Additional providers and the game's own rows still share the native list. No provider API change is required.

1. Reset transient state on SM_LAUNCH_REQUESTED and clear it on SM_SESSION_CLOSED. SM_LAUNCH_CANCELED can occur before a session exists.
2. When identity resolves, the manager selects the active profile, role and playthrough. Each provider can validate and restore its checkpoint records. Treat restoration as idempotent. The ready event follows successful restoration. It may recur after transaction recovery in the same session. Resume the live provider in that case without rebuilding it from an earlier snapshot.
3. Use collect to emit the complete set of checkpoint records for your module. The manager copies the bytes immediately. Return SM_OK only after every emit succeeds. A registered collector returning no records clears that module's checkpoint section. An absent provider's records survive unchanged.
4. Older checkpoint formats go through migrate. Emit at least one current-format replacement for each old record. Conflicting keys and unsupported newer formats prevent managed saves. An external record with a different version returns SM_CONFLICT and requires a deliberate provider upgrade.
5. Wait for SM_CHECKPOINT_COMMITTED before displaying success. Both native save paths use the same collection contract. Disk completion is delivered on the gameplay thread when the matching session is still active.

## Durable records

Use read with module ID, scope, key and visitor. The visitor receives the payload and current revision. SM_MISSING means an absent key. SM_UNAVAILABLE means the requested identity is inaccessible. Never use a broader account as a fallback for an unavailable one.

| Scope | Identity | Access |
|---|---|---|
| SM_CHECKPOINT | Native checkpoint | Single-player and host, through collect |
| SM_PLAYTHROUGH | Site playthrough | Single-player and host |
| SM_RUN | Reserved | Unavailable in this release |
| SM_PROFILE | Local profile | All resolved roles, including guest |

Use integer cents for financial values. Domain providers define their payload formats. The manager stores opaque bytes. It neither interprets a debit nor grants a vehicle.

## Transactions

Generate an operation ID once with generate_id. Preserve it across retries. Submit an SMTransaction with the active session ID, operation ID and 1–64 unique durable changes. Each change specifies the expected revision, zero for an absent record. The complete request is limited to 1 MiB encoded. A stale revision or a different request under the same ID returns SM_CONFLICT.

One SQLite commit records all changes and the receipt. SM_ALREADY_COMMITTED means the identical request has succeeded before. Avoid a second gameplay effect. A caller retrying in another session must pass the current session ID and resolve the same scopes.

For an operation with a native side effect, specify the participant's module ID in effect_provider. Save Manager durably prepares the intended changes first. The provider performs its effect once and must make its own receipt verifiable by operation ID. The callback returns SM_OK for confirmed application, SM_MISSING for confirmed absence or SM_RECOVERY for uncertainty. A rejected effect is rolled back and requires a new operation ID for a new attempt.

After a crash or ambiguous outcome, recover invokes the affected provider with check_only set. Inspect the durable receipt without issuing the effect again. An unresolved operation protects the originating playthrough, each reserved record and any native credits involved. For profile records the manager matches owner, module and key. A blocked read returns SM_RECOVERY without calling the visitor. Do not seed or import on a recovery result. Unrelated sessions can commit normally. The global account is shared only within the local profile, including its guest sessions.

## Cash Control companion

Since 0.1.4 the Cash Control DLL exports SMGetWallet(1) alongside SMGetProvider and CCGetCashApi. The provider and companion must be in the same DLL. This leaves the base API and earlier provider layouts unchanged.

During open, read the selected managed balance through SMApi before seeding or using it. A successful open without a durable Cash Control read selects the global account. Save Manager sends SM_SESSION_READY after the wallet passes the recovery checks. Providers that load a shared inventory later must handle SM_RECOVERY on first access.

On the game thread, open receives the resolved role, profile root and native credits after restore and before the game stores the balance. Flush checks for ordinary native balance changes on frames and before checkpoint collection. A native effect reserves a revision through snapshot before calling the provider. A second snapshot supplies the confirmed balance. The manager writes it in the same SQLite transaction as the receipt. For a global account, SM_MISSING selects the Save Manager global balance reservation. A missing snapshot for a scoped wallet refuses the payment. A missing confirmation requires recovery.

## Existing entry points

DTGetNewSaveRuntime(1) provides registration and current draft lookup through new_save_api.h. A compatible plugin exports DTRegisterNewSaveSettings and registers each section once. Destroy canceled drafts without persisting them. Consume the confirmed launch draft once.

LSGetApi returns null in this build. The run, group and member fields remain empty for ABI compatibility.
