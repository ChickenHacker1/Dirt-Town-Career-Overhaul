# Save Manager implementation and migration plan

Career Overhaul iteration 0.2.156 · Save Manager 0.1.13 · Land Ownership 0.1.41 · Cash Control 0.3.6 · Paid Vehicles 0.4.18 · Dynamic Missions 0.1.77

This migration covers Land Ownership, Cash Control, Paid Vehicles and Dynamic Missions. The [migration guide](MIGRATION.md) lists installation, limits and rollback. Offline tests cover both checkpoint paths, role isolation, payment replay and ambiguous operations. Live gameplay, real profile persistence and two-client checks remain open.

## Goal

Use Save Manager for launch settings and checkpoint storage. Keep multi-site careers disabled in this release. Give each future gameplay provider stable identity, checkpoint serialization and durable transaction services. Leave authoring tools independently usable. Keep source changes for this milestone entirely within Save Manager.

## Standalone delivery

| Step | Implementation | Verification |
|---|---|---|
| 1 | Establish the save_manager package, build process, manifest and versioned public API. | Load the packaged DLL in an isolated mock loader. Require one registration per supported call site. |
| 2 | Combine the Site Register, New and Host New confirmation, rejected-save warning, settings draft and launch hooks. | Exercise both new commands, cancellation and superseded drafts. Existing Host and Continue bypass the new-save flow. |
| 3 | Exclude group controls, editor hooks and run APIs. | Refuse older multi-site checkpoints without changing their files or membership. |
| 4 | Resolve the selected native player directory, create opaque profile and playthrough IDs, and assign each save a unique checkpoint. | Verify separate profiles, independent saves, renamed checkpoints and a copied checkpoint. |
| 5 | Keep site snapshots in native records. Store current playthrough and personal records in per-profile SQLite. | Check binary round trips, missing providers, stale revisions and rollback to old terrain. |
| 6 | Stage provider snapshots on both save paths. Verify the replacement and commit the index before reporting success. | Reject changed, missing, duplicate, truncated and substituted data and a failed index update. Reopen the previous mission after each failure. Test interrupted recovery and a separate backup warning. |
| 7 | Coordinate multi-provider transactions with unique receipts, expected revisions and a native-effect verification callback. | Simulate purchases, sales, failure, restart and ambiguous outcomes. Require exactly one application. |
| 8 | Resolve host and guest roles after network setup. Restrict guest records to their profile. Protect experimental saves on Host and Continue. | Simulate host reload and guest entry. Verify no guest checkpoint contributions. |
| 9 | Provide Save Information, Recovery and rotating backup snapshots. | Verify three completed backup generations and restore manually in a disposable copy. |
| 10 | Publish the provider example, API, format and recovery documents. | Compile the independent example and register it through the public DLL export. |

See [API.md](API.md), [SAVE-FORMAT.md](SAVE-FORMAT.md) and [MIGRATION.md](MIGRATION.md) for the implementation contracts.

## Release gates

The standalone DLL is for isolated testing. Complete an in-game round trip on Steam build 27535554 with the installed 4.1.3 loader. Inspect New, Host New, Continue, cancellation, the editor, pause controls and recovery. Verify manual save, autosave, save and quit, reloading after restart and recovery from a copied backup. Run a second client against a hosted disposable save. Verify both profiles and both terrain files independently. Record each result separately from fixture results.

## Provider status

Move each remaining gameplay provider in a separate development iteration. Do not enable mixed legacy writers and Save Manager. Replace the temporary conflict checks for each migrated provider with a verified registration and API version check. Keep matching release packages together.

1. **Cash Control** is ported in this test build. It retains account selection and starting amounts. Import native wallet references, profile balances and recovery copies once. Use the local profile ledger after the first managed global payment. Enable isolated wallets, seed them once, and refuse missing managed balances. Verify guests never access host accounts.
2. **Paid Vehicles** is ported in this test build. Profile and playthrough records hold fleet quantities and trade receipts. Placements and launch settings stay in checkpoints. Deployed online sales require a verified return and polling. Global and guest payments commit with the local fleet transaction. Check two-client use and physical deployment after rewind in game.
3. **Land Ownership** is ported in this test build. It retains authored parcel geometry, inspection and access rules. Map existing land IDs to playthroughs. Keep the first-checkpoint safeguard and adopt legacy shared titles once. Commit money, title and resale permission together.
4. **Dynamic Missions** is ported in this test build. It retains job rules and offer generation. Restore active jobs, decisions, timing and unlocks from checkpoints. Record durable payment receipts at the actual native payment boundary. Verify that replaying a snapshot cannot repeat a paid outcome.
5. **Mission Builder and Editor Vehicles** remain independent. Test editor launch and preview with and without Save Manager. Equipment Transport and Gravel Inbound can adopt checkpoint identity and transaction services after their own compatibility passes.

For each migrated module, validate all record versions in memory, retain the legacy backup, migrate on successful save, then remove its duplicate hooks. Require Save Manager for persistent gameplay while keeping standalone editor functions available. Restore an entire compatible mod set and profile together for rollback.

## Combined acceptance

### Land Ownership regression tests

Run `tests\run-land.cmd` after the core tests and provider builds. The [land fixture](tests/land_port.inl) runs against Cash Control and Dynamic Missions alone, then repeats with the Paid Vehicles DLL and a simulated vehicle station. The harness uses the Save Manager implementation with a mock loader, disposable profiles and a mapped Steam build 27535554.

Iteration 0.2.146 passed all three configurations. A rejected first file write left trading locked until a successful retry. A stale title revision prevented the debit. The isolated account tests also rejected a stale wallet revision without transferring ownership.

| Operation | Expected wallet | Parcel 1 |
|---|---:|---|
| Save an accepted grading job with pending damage | $200.00 | Unowned |
| Credit the task once | $225.50 | Unowned |
| Quote $70 and reject a $69 confirmation | $225.50 | Unowned |
| Confirm the $70 damage charge | $155.50 | Unowned |
| Purchase the parcel | $55.50 | Owned |
| Reopen the first checkpoint and retry payment, inspection and purchase | $55.50 | Owned |
| Sell, save asynchronously and reopen | $155.50 | Unowned |

Dynamic Missions publishes the active job and handles the reward. The fixture calls the Land Ownership inspection API with a fixed price. In-game submission controls and live multiplayer still require separate verification.

### In-game checklist

Start with $10,000 and save A. Buy a $2,000 vehicle and a $3,000 parcel. Save B. Reload A and verify the terrain and mission snapshot from A, both purchases and $5,000 remaining. Repeat after sales, failure and restart. Test identical machines, borrowing, owner disconnect, reconnect and a single confirmed payout. Reject a linked host launch without modifying the save.

Run wallets remain disabled in this build. Shared fleets, reputation, physical transfers, region travel, hosted linked groups and host-authoritative guest purchases follow separately.
