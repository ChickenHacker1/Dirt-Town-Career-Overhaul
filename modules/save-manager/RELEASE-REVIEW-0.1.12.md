# Career Overhaul release review

**Recommendation — hold public release.** Fix the first two issues before expanding testing. Resolve the final balance write and large land records before release. Decide how regular jobs and shared fleets should interact with persistent money.

| Module | Tested version |
|---|---|
| Save Manager | 0.1.12 |
| Dynamic Missions | 0.1.77 |
| Cash Control | 0.3.6 |
| Paid Vehicles | 0.4.16 |
| Land Ownership | 0.1.41 |

## 1. High — a failed first save can strand the proceeds from a shared vehicle

I bought a $100 vehicle with $500 global cash and saved a career with a profile fleet. I started another career with the same fleet and a new $1,000 isolated wallet. Selling the vehicle removed it from the profile immediately and raised the new wallet to $1,075. I forced the first save to fail and closed the site. The original career reopened with **$400 and zero vehicles**. The $75 was recorded against a playthrough with no checkpoint to open. I reproduced this in solo with a failed manual save and in Host New with a failed autosave.

[Paid Vehicles checks only fleet scope](../paid-vehicles/ownership.cpp#L866). [Cash Control selects the wallet independently](../cash-control/managed_wallet.inl#L143). The first-save guard works when the fleet itself is isolated. The reverse combination leaves one side of the trade unreachable.

**Recommended fix.** Have Save Manager expose whether the effective wallet requires a playthrough checkpoint. Check both the fleet and wallet before any paid trade, including before a deployed vehicle is returned. Enforce the same rule when committing the transaction. Keep free grants and ordinary guest trades available. Test the four fleet and cash combinations before a first save, after failure and after a confirmed retry.

## 2. High — a failed fleet can leave other providers spending and paying in an unsavable session

I tested a stale isolated inventory revision during a purchase and, separately, an unreadable inventory on load. Both caused Paid Vehicles to refuse manual and autosave collection. Save Manager still reported ready with an empty failure reason. A previously accepted contract paid $25.50 and Land Ownership sold the player a $100 parcel.

| Simulated fault | Starting wallet | After payment | After land purchase |
|---|---:|---:|---:|
| Stale fleet revision | $900.00 | $925.50 | $825.50 |
| Corrupt isolated inventory | $1,000.00 | $1,025.50 | $925.50 |

After reopening the first checkpoint, the parcel and $825.50 balance persisted. Terrain and job progress since that checkpoint could not be saved. Both faults were injected in disposable databases. Their frequency in play is unknown.

[Failed commits](../paid-vehicles/profile_fleet.inl#L88) and [failed restores](../paid-vehicles/profile_fleet.inl#L144) set a private failure flag. [Checkpoint collection](../paid-vehicles/fleet_checkpoint.inl#L138) then refuses the fleet. [Land Ownership already reports fatal errors to the manager](../land-ownership/managed_land.inl#L90).

**Recommended fix.** Validate mandatory inventory records before gameplay starts. Report unrecoverable fleet failures through [Save Manager's session failure API](manager.hpp#L62) so the other providers pause together. Preserve retryable shop refusals. Test that rewards, trades, profile writes and both save paths stop after the fault and resume on a clean reopen.

## 3. High if reproduced during normal exit — the last global balance change can roll back

After establishing the managed global balance, I changed credits outside a provider transaction, let the simulated native profile writer succeed and closed the session. I passed the written value back as the next native starting balance. These are independent exit and reconnect tests.

| Scenario | Before | Native profile wrote | Reopened |
|---|---:|---:|---:|
| Solo debit, no later frame | $451.00 | $431.00 | $451.00 |
| Solo debit, one later frame | $451.00 | $431.00 | $431.00 |
| Guest credit, no later frame | $400.00 | $415.75 | $400.00 |
| Guest credit, one later frame | $400.00 | $415.75 | $415.75 |

[Save Manager loads the established global balance from its database](manager.hpp#L189). [Frame processing](mod.cpp#L1210) and checkpoint collection flush changes. [Cash Control's profile write](../cash-control/mod.cpp#L98) can complete without flushing the managed global balance, and [session close](manager.hpp#L86) clears the reference. Managed parcel and equipment transactions have separate protection.

**Recommended fix.** Flush the active global balance in the native profile save path while the site and role are valid. Handle configurations without Cash Control. Keep the database authoritative after a refused native write. Trace the actual order on save-and-quit, guest disconnect and host shutdown before assigning a live failure rate.

## 4. High impact on large sites — Land Ownership alone can exceed its provider limit

I imported a synthetic pending work window using 0.1 volume per cell. At 4,800 cells the land record occupied 129,085 bytes and both save paths passed. At 4,900 cells, **manual save and autosave each failed on a fresh load**. Save Manager paused the session and returned `SM_UNAVAILABLE` for recovery. The exact threshold depends on cell IDs, values and other parcel data.

[The work window](../land-ownership/violations.cpp#L32) accumulates changes and serializes volumes with full decimal precision. [Land Ownership](../land-ownership/managed_land.inl#L449) blocks the site at 131,072 bytes before the combined checkpoint encoder runs. The previous combined capacity fix still passes its 4,400-cell regression.

**Recommended fix.** Use a compact, lossless versioned representation for work and repair data. Budget size before the limit is reached and provide a safe way to settle or reduce outstanding work without losing fines. Test high-precision volumes, long cell IDs, repair records, both save paths and rewind. The stress test establishes an accepted input that cannot be saved. Live accumulation at that size remains unmeasured.

## 5. Economy decision — regular jobs can pay twice on checkpoint rewind

I saved before a regular job, triggered its $25.50 native task payment, flushed the balance, reopened the same checkpoint and triggered the same task again. With **Default to contract jobs** off, the balance went from $500 to $525.50 to $551. I repeated this with explicit `contract = false` and observed two payments again. The harness calls the credit hook directly and simulates native task completion. Contract receipt replay tests passed.

[The credit hook](../dynamic-missions/player_offers.cpp#L1854) routes accepted contracts through [playthrough receipts](../dynamic-missions/task_receipts.inl#L33). Regular jobs follow the native payment path. This matters when money survives a terrain rewind. If regular jobs should also pay once, extend receipt coverage to eligible single-player tasks while preserving regular job visibility and acceptance. Confirm task identity and multiplayer behavior separately.

## 6. Economy decision — mixed settings transfer money between careers

With an ordinary fleet and $1,000 isolated cash I bought a $100 vehicle. Selling it in a different global career raised that balance from $451 to $526. In a separate test, two newly saved isolated fleets each received a free vehicle grant through the ownership API. Each sale added $33 to the same global balance. These transfers can be intentional when players choose shared progression. Requiring a first save alone leaves the transfer policy unchanged.

Decide whether to allow these transfers. If allowed, explain them at launch. If isolated starting cash must stay isolated, match the scopes by default or track the funding account and resale eligibility per unit.

## Verification and release packaging

- [Save Manager runtime and persistence tests](tests/run.cmd) and [combined integration tests](tests/run-land.cmd) passed. They include checkpoint corruption, failed writes, legacy replay, vehicle delivery, wallet isolation, parcel purchase history and host and guest scenarios.
- I extended the [existing test fixture](tests/mission_port.inl) in a disposable build directory. The probes used Save Manager source, production gameplay DLLs and production Paid Vehicles accounting bound to a simulated station. The game image was mapped without execution. The mock loader reported 4.1.3. Target Steam build 27535554, game ID `8bc760ee0dcf`, compile SDK 4.1.2. No live profiles were used.
- All five ZIPs passed integrity checks and the package inspector. Their DLLs match the workspace packages. The Save Manager ZIP still recommends Paid Vehicles 0.4.15. [Cash Control](../cash-control/README.md#L10) lists an older five-module set and [Dynamic Missions](../dynamic-missions/README.md#L5) points to earlier Save Manager and Land Ownership builds. Align the packaged instructions before distribution.
- The next live checks should cover manual save, autosave, quit before another frame, restoration from a full profile backup, and two clients with distinct profiles through a deployed vehicle return, disconnection, rejoin and host reopening offline. Contract progression and parcel trading remain single-player features.
