# Career Overhaul integration review

**Recommendation — hold the public release.** The most urgent problems affect recovery, the ability to save and the ability to finish a career. Keep the current set available for isolated testing.

Reviewed on Dirt Town Steam build 27535554 (`8bc760ee0dcf`) with Save Manager 0.1.6, Cash Control 0.3.6, Paid Vehicles 0.4.14, Dynamic Missions 0.1.76 and Land Ownership 0.1.39. The release configuration disables linked saves.

## Release blockers

### 1. A failed payment can block every career in the profile

I simulated a contract credit that returned without the expected change in balance. Save Manager stopped the current session. A separate previously working managed career and a fresh New launch then both failed with an unconfirmed transaction and neither opened its wallet.

[Journal reconciliation and commit](manager.hpp#L142) check outstanding operations across the database. [The mission callback](../dynamic-missions/task_receipts.inl#L14) cannot verify an ambiguous payment after losing its in-memory evidence. [Launch failure handling](mod.cpp#L1046) disables in-session verification when a wallet could not be opened.

**Fix** — quarantine every affected account, inventory and playthrough together. Allow unrelated isolated careers to open. Include shared profile records in the quarantine where appropriate. Present the affected save and recovery options before gameplay. Never retry an uncertain debit or credit automatically.

**Retest** — interrupt an isolated payment, restart, open another career and start a new isolated career. Both should save normally. A second career using an affected shared wallet should remain protected.

### 2. A parcel purchase can permanently lock its mission after a rewind

I set mission 10 to require buying parcel 1, saved before purchase, bought the parcel and disabled resale. The mission unlocked and stayed unlocked in a newer save. Opening the earlier checkpoint kept the land and the $100 debit. The mission returned to locked. The API returned `DM_RESULT_LOCKED`, `LO_ALREADY_OWNED` on purchase and `LO_RESALE_DISABLED` on sale.

[Land Ownership](../land-ownership/managed_land.inl#L281) overlays the durable title ledger. [Dynamic Missions](../dynamic-missions/player_offers.cpp#L661) observes purchases and [saves the observed IDs in a checkpoint](../dynamic-missions/mission_checkpoint.inl#L109). [The unlock check](../dynamic-missions/player_offers.cpp#L1335) requires the purchase event again.

**Fix** — atomically record an ever-purchased flag alongside the title and payment. Query that history on mission restore and merge it with known legacy purchases. Preserve the distinction between a purchase, a starter parcel and a free grant.

**Retest** — also cover a subsequent sale, a zero-price purchase and a second New on the same site.

### 3. A checkpoint can be confirmed even though it cannot reload

I changed one byte in a managed data row in the simulated writer, leaving the header intact. Save Manager advanced the checkpoint ID and treated the operation as successful. Reopening that file failed validation.

[Confirmation](checkpoints.hpp#L41) checks the identity returned by [the header reader](records.hpp#L192). [Full validation](records.hpp#L164) runs on load. The [write hook](checkpoint_hooks.inl#L89) can also return the native success flag after a confirmation exception.

**Fix** — retain the previous valid file until the replacement has been verified. Compare the persisted data with the staged payload, validate the complete row set and check the index commit before reporting success or rotating backups. Treat a backup error after a confirmed commit separately.

**Retest** — inject a lost row, changed data, short write and index failure on both save paths. Reopen the last good checkpoint after each interruption.

### 4. One provider can reject a save while other providers keep changing money

With a malformed legacy land identity, the manager still reported ready. Dynamic Missions credited $25.50 to a managed wallet, increasing it from $251 to $276.50. Collection then failed. A user can accumulate durable changes against terrain that cannot be saved.

[Land validation](../land-ownership/managed_land.inl#L29) accepts a recognized prefix. [Site preparation](../land-ownership/managed_land.inl#L224) detects deeper errors later and blocks only the parcel session. [Collection](manager.hpp#L328) discovers the failure after gameplay has begun.

**Fix** — validate site-dependent state before enabling transactions. Provide a way for a provider to report a fatal readiness failure to Save Manager, identify the provider to the player and suspend dependent trades and rewards. A site with no authored parcels should still work.

## High-priority economy and capacity issues

### 5. Global credits can diverge from durable ownership

I bought a $100 parcel with $500 in native credits, then refused the native profile write. The managed session stayed ready. Reopening with the last persisted native balance left the player with the land and all $500. This is a simulated failure of the native persistence path. The same mechanism affects global and guest credits, although only the global parcel case was fault-tested here.

[Cash Control](../cash-control/managed_wallet.inl#L119) excludes native balances from the wallet transaction. [Profile saving](../cash-control/mod.cpp#L98) happens separately. The [migration guide](MIGRATION.md) documents the dependency.

**Fix** — keep a durable outstanding operation until the native account has a verifiable matching save, or move global account settlement into the same transactional store with a defined native synchronization policy. Block further conflicting trades while unresolved.

### 6. Reopening the same legacy save can pay the same task twice

I opened the same pre-manager rows twice, saving each import to a managed slot before paying. The same imported account went from $200 to $225.50, then to $251. Each import received a different playthrough ID. Ordinary rewind within a single managed playthrough correctly suppressed duplicate payment.

[Save Manager](manager.hpp#L275) generates a new playthrough when there is no ID. [Cash Control](../cash-control/managed_wallet.inl#L183) reuses the old account, but [task receipts](../dynamic-missions/task_receipts.inl#L56) belong to the new playthrough.

**Fix** — persist an import mapping for a recognizable legacy career. Direct subsequent imports to the converted save or offer an explicit independent copy with independent balances and ownership. Do not merge unrelated saves solely because they share a map or wallet.

### 7. Valid individual records can exceed the shared save limit

I used 1,024 rejected missions and a pending unauthorized-work window with 0.1 volume per cell. Both manual and asynchronous collection succeeded at 4,250 cells and failed at 4,400. At failure, land emitted 118,282 bytes and missions emitted 13,236. Cash and fleet emitted six bytes each. The manager still reported ready. This is a synthetic size test. The threshold depends on the serialized values.

[Snapshot encoding](records.hpp#L65) hex-encodes all provider data under one 256 KiB ceiling. Each provider can independently approach 128 KiB before encoding. The existing 65,536-row test exercises a separate limit.

**Fix** — account for the combined encoded size before accepting more work. Move large, checkpoint-specific work data into versioned storage or use a more compact format. Keep reader and writer limits aligned and provide an actionable error with the provider sizes. Preserve rollback to the exact older work state.

## Fleet and wallet policy

These cases used the production shop logic with a simulated station.

| Scenario | Observed result | Recommendation |
|---|---|---|
| Isolated cash with an ordinary profile fleet | A $100 vehicle bought from a $1,000 isolated wallet could be sold for $75 in a new global career. Global credits rose from $500 to $575. | Decide whether cash transfers through fleet sales are intentional. Default to matching isolation and warn about mixed settings, or track the purchasing account for resale. |
| Global cash with a new isolated fleet | The station accepted a $100 purchase before any checkpoint. Carrying the reduced $400 native balance forward and discarding the unsaved world left the next New with zero units. | Require the first confirmed checkpoint for paid isolated-fleet trades, as Land Ownership already does. Verify the native save-and-quit sequence in game. |

[Fleet account selection](../paid-vehicles/profile_fleet.inl#L60) and [wallet selection](../cash-control/managed_wallet.inl#L145) are independent. The first case may be desirable for players who intentionally share vehicles. The second risks losing access to paid equipment if credits persist first.

## Release checks and limitations

- All five ZIPs passed the package inspector. Their runtime DLLs matched the workspace packages. The [Dynamic Missions](../dynamic-missions/README.md#L5) and [Paid Vehicles](../paid-vehicles/README.md#L35) instructions still describe an older test set that excludes Cash Control and Land Ownership. [Save Manager](README.md#L11) and [Cash Control](../cash-control/README.md#L10) still list Land Ownership 0.1.38. Publish one tested compatibility list before distribution.
- The [combined suite](tests/run-land.cmd) passed on rerun, including managed receipt replay, host/guest separation, delivery retries, mission loan revocation, stale revisions, parcel trades and damage settlement. One earlier run failed the [first isolated-wallet assertion](tests/land_port.inl#L45) without Paid Vehicles. Six direct repeats passed. Fourteen further batches of 80 launches each created all expected wallet rows. The original failure is unresolved. Log the selected launch draft, role, readiness and balance separately on failure.
- Additional probes ran in disposable profiles against the Save Manager test harness and gameplay DLLs. Native payments, profile writes, world state and failure conditions were simulated. The harness used a mapped game image and a mock loader reporting 4.1.3. These findings establish code paths and failure behavior, not their frequency in live play.
- Before release, verify real manual save, autosave, quit, restart and full backup restoration. Run two clients with distinct profiles through purchases, guest reconnect, deployed equipment returns and a host reopening offline. Keep land trading and contract progression single-player under the current design.
