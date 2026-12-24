# Save Manager 0.1.13

Career Overhaul 0.2.154. Pair with Paid Vehicles 0.4.17, Cash Control 0.3.6, Dynamic Missions 0.1.77 and Land Ownership 0.1.41.

- Expose the selected wallet scope to providers through an extension to the V1 API.
- Reject paid equipment trades before reserving funds when a playthrough fleet or wallet has no confirmed checkpoint. Profile balances and guest trades stay available.
- Existing saves and provider records keep their current formats.

# Save Manager 0.1.12

Career Overhaul 0.2.152. Combined checkpoint capacity with Dynamic Missions 0.1.77, Cash Control 0.3.6, Paid Vehicles 0.4.15 and Land Ownership 0.1.41.

- Use compact version 2 records for large checkpoints and crowded native save lists. The combined encoded limit rises from 256 KiB to 768 KiB. Smaller saves continue to use version 1.
- Check the complete row count before changing the native list or staging a save. Capacity errors report the space needed and provider sizes.
- Keep pending land work and mission decisions in the checkpoint so an earlier save restores its own work state. Keep 0.1.12 or later installed to read compact saves.

# Save Manager 0.1.11

Career Overhaul 0.2.151. Repeat legacy imports with Dynamic Missions 0.1.77, Cash Control 0.3.6, Paid Vehicles 0.4.15 and Land Ownership 0.1.41.

- Reuse the playthrough and its task payment receipts when the same legacy file is opened again on this profile. Renaming or copying the file preserves its identity.
- Record the import before enabling gameplay. A failed first save cannot clear a payment already made.
- Keep new games and different legacy files independent even when they share a map and wallet.

# Save Manager 0.1.10

Career Overhaul 0.2.150. Global credit settlement with Land Ownership 0.1.41, Cash Control 0.3.6, Paid Vehicles 0.4.15 and Dynamic Missions 0.1.77.

- Commit the local global balance in the same transaction as parcel titles, vehicle ownership and mission receipts. A refused native profile write can no longer undo the payment on reload.
- Start from the native balance on the first managed payment. Use the stored balance for later global and guest sessions on that profile. Isolated wallets remain independent.
- Verify the entire transaction before releasing its reservations. An incomplete debit blocks the affected account for recovery.

# Save Manager 0.1.9

Career Overhaul 0.2.149. Use with Land Ownership 0.1.41, Cash Control 0.3.6, Paid Vehicles 0.4.15 and Dynamic Missions 0.1.77.

- Validate parcel records against the selected site before opening the wallet or enabling mission payments.
- A fatal provider error during play suspends trades, rewards and saving. Recovery names the provider and requires reopening the site. Other careers can still open.
- Require the updated Land Ownership provider when installed. Existing checkpoint and ledger formats are unchanged.

# Save Manager 0.1.8

Career Overhaul 0.2.148. Checkpoint verification with Cash Control 0.3.6, Paid Vehicles 0.4.15, Dynamic Missions 0.1.77 and Land Ownership 0.1.40.

- Check the complete provider snapshot against the collected data on manual and background saves. Reject damaged, missing, duplicate or substituted records even if the native writer reports success.
- Keep the prior file until the replacement passes verification and the checkpoint index commits. Restore it on a failed replacement or index update.
- Report a rotating backup failure separately after the checkpoint commits.

# Save Manager 0.1.7

Career Overhaul 0.2.146. Payment recovery with Cash Control 0.3.6, Paid Vehicles 0.4.15, Dynamic Missions 0.1.76 and Land Ownership 0.1.39.

- Keep an uncertain payment pending and protect its career, wallet and other reserved records. Independent careers can open, trade, save and reload in the same profile.
- Recognize outstanding 0.1.6 transactions from their reserved records. New transactions also retain the originating playthrough and whether they used native credits.
- Show the affected career in recovery when known. Offer receipt verification only when the session can perform it.

# Save Manager 0.1.6

Career Overhaul 0.2.142. Release candidate paired with Cash Control 0.3.6.

- Disable linked careers, their API, editor hooks, launch settings, Site Register and pause controls.
- Keep ordinary New, Host New, Continue, provider information and recovery available.
- Refuse existing multi-site saves on Continue, hosting and managed overwrite. Preserve previous memberships and pending work.

# Save Manager 0.1.5

Career Overhaul 0.2.141. Test build with Land Ownership 0.1.38, Cash Control 0.3.5, Paid Vehicles 0.4.14 and Dynamic Missions 0.1.76.

- Accept the Land Ownership provider after checking its exported API, scopes and callbacks. Keep the legacy writer excluded.
- Separate land checkpoints and job repairs from native purchases. Discard stale copies of profile titles from terrain.
- Cover parcel transactions, permissions, migration, work fines, inspection payments and multiplayer isolation in the combined tests.

# Save Manager 0.1.4

Career Overhaul 0.2.140. Test build with Cash Control 0.3.5, Paid Vehicles 0.4.14 and Dynamic Missions 0.1.76.

- Discover Cash Control's wallet provider, keep legacy writers excluded and restore the selected account after network role resolution.
- Import legacy account markers and filter them from native classes. Require the matching provider and balance for managed saves.
- Reserve the wallet revision before a native effect. Commit its confirmed balance with the trade or task receipt. Block unresolved effects without repeating them.

# Save Manager 0.1.3

Career Overhaul 0.2.139. Test build with Paid Vehicles 0.4.14 and Dynamic Missions 0.1.76.

- Accept the Paid Vehicles provider after checking its exported interfaces. Continue to reject the legacy writer.
- Expose the active site and resume status to providers after identity resolution. Support host and guest inventory selection without duplicate profile or save hooks.
- Filter legacy vehicle metadata on both save paths and import checkpoint data separately from native player classes.
- Test mission delivery through Paid Vehicles with simulated native placement and exercise host, guest and rewind cases against a disposable database.

# Save Manager 0.1.2

Career Overhaul coding iteration 0.2.137. Paired test build with Dynamic Missions 0.1.75.

- Discover checkpoint providers at startup and list them in Save Manager. Reject older mission writers and duplicate runtimes.
- Import legacy mission rows without passing them into native purchases. Preserve absent provider data and reject conflicting snapshots.
- Keep the launch checkbox and tooltip in the Save Manager panel for New and Host New.
- Resume providers after transaction recovery without restoring an older checkpoint over current gameplay.

# Save Manager 0.1.1

Career Overhaul coding iteration 0.2.132. Standalone staging release.

- Combined the New Save Settings 0.2.9 panel and Linked Saves 0.1.7 workflow behind one set of launch and checkpoint hooks.
- Added playthrough identity, hosted session handling, provider snapshots, SQLite records, linked membership, transaction receipts, recovery and three rotating backup slots.
- Added the Save Manager pause panel, linked run administration, independent provider example, legacy registry readers and isolated tests.
- Retained the settings and linked API entry points. The older gameplay modules remain outside this build.

The release DLL targets SDK 4.1.1. Static probes, C++ fixtures and mock-loader startup have passed. A real game session, live two-player play, platform sync and mixed gameplay modules remain unverified.
