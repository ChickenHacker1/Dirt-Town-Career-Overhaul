# Migration and recovery

Use a disposable profile with this beta. Keep a separate, complete pre-test copy outside the game and any synchronized folders. Never point a test process at your main profile.

## Upgrade to this release candidate

1. Close the game and copy the full profile, including saves, player, sites and linked-saves. Keep the original mod ZIPs with the backup.
2. Use a clean test installation with Save Manager 0.1.13, Land Ownership 0.1.41, Cash Control 0.3.6, Paid Vehicles 0.4.18, Dynamic Missions 0.1.77 and a compatible loader. Omit both prior runtimes and legacy gameplay modules. Restart after changing the mod set.
3. Leave experimental multi-site saves in their original profile. Use their original versions on an isolated copy if you need to revisit them. The release build does not convert them into independent saves.
4. Open a copied ordinary checkpoint. Save to a separate slot first. Quit and reload it. A new checkpoint identity becomes durable only after a verified file write.
5. Check the mission list, pending offers, acceptance and submission status, reputation and contract default before and after reload. Save to a new managed slot and continue from that slot to keep the latest terrain and mission state.

## Large checkpoints

Save Manager 0.1.12 reads existing checkpoints and writes compact records when the combined data or remaining native rows require them. Earlier builds cannot load compact checkpoints. Keep a complete pre-update profile backup if you need to roll back the mod.

When a save exceeds the remaining space, the message and log show the required capacity and each provider's data size. If pending land work accounts for most of the data, allow the current assessment window to settle under the site's normal rules before retrying. Keep the last successful save. Changing the destination slot alone cannot reduce the data.

## Reopening a legacy save

Starting with 0.1.11, Save Manager remembers the original file before opening the wallet. Selecting that file again restores its original terrain and mission progress while retaining the same playthrough's payment receipts and durable ownership. This also works for renamed or byte-identical copies in the same profile and after a failed first save.

Files with different contents are separate imports. Slots converted by older versions have no source fingerprint. Continue from the managed slot in those cases. Save Manager cannot safely match them from a map, task number or shared account, or reverse earlier duplicate credits.
6. Verify parcel titles and resale permissions before trading. Keep Land Ownership 0.1.37 and all earlier builds disabled.

## Land Ownership

Keep the site file, its .land-ownership.toml companion and player/owned.toml together. Land Ownership imports the checkpoint and reads previous save-specific titles and permissions. Older shared holdings are claimed once per site when an eligible playthrough has a confirmed checkpoint. Start New to use the authored defaults.

Save to a separate slot and continue from that managed copy. Buying or selling land updates the playthrough ledger. Reopening earlier terrain in that playthrough keeps the latest confirmed titles and permissions. Settled work and inspection penalties cannot be charged again for the same receipt. Trading is single-player only. The global debit or credit commits with the title change.

## Cash Control

Compare the loaded amount before spending. Save Manager reads the pre-port wallet reference and imports its matching balance from player/owned.toml or, when the table is absent, player/cash-control-balances.toml. Preserve both files. Local and Workshop accounts keep their map identity. Older isolated accounts keep their original account identity across copied checkpoints. As in earlier releases, an old isolated save with no registered balance can supply its starting amount on first import.

New isolated saves use a playthrough wallet. The starting amount applies once. Global and guest accounts share the local player's global balance. A managed wallet reference with no matching balance blocks play through the providers and blocks checkpoint writes. Restore the complete backup before continuing. Do not copy individual database or profile files between careers.

## Paid Vehicles

Save a newly created or imported site to a managed slot before trading. Keep using the managed copy. Check quantities, pricing, resale and starter placements. Keep a copy of player/owned.toml with the original profile. The first use of the ordinary fleet imports local legacy profile quantities, including explicit zeros. A guest uses only that player's local account. The host's isolated inventory, starter choices and prices stay with the host.

Continuing from an older managed slot restores the terrain and its recorded starter placements. The current profile or playthrough still owns the latest quantities. If an older terrain file contains more machines than you own, return the surplus before another sale. A temporary mission loan grants entry to a named machine in single-player and never adds an owned copy.

The first managed payment using global credits starts from the current game balance. From then on, Save Manager loads this profile's balance from its database, including when joining as a guest. A purchase or sale and its balance change commit together. This also applies to managed payments without Cash Control installed.

Dirt Town still saves a copy of global credits to `player/owned.toml`. If that write fails, retry it while using the global account. Other native profile changes may still be unsaved. Keep the database and native files together. Changes made without Save Manager or by editing native credits will not replace an established global balance. Use a separate profile if you switch mod sets. This update cannot reconstruct a payment lost before 0.1.10.

## Dynamic Missions

Save Manager separates old mission rows from stock purchases. Dynamic Missions reads the matching site's version 1 rows or the checkpoint's version 2 rows. A checkpoint header takes precedence over shared legacy rows. The first successful managed save writes the converted data. Newer or conflicting data blocks saving.

Positive contract task rewards create playthrough receipts. A previous checkpoint restores the mission state while the receipt prevents a repeat payment on that playthrough. Keep mission IDs and the order of tasks within each job stable during the test. Existing saves do not identify individual payments made before the port, so historical receipts cannot be reconstructed. A crash between issuing a payment and confirming it can leave an uncertain operation. If verification cannot resolve it, restore a complete matching backup.

The first managed replacement of an existing terrain file for an unindexed playthrough creates a snapshot under save-manager/migration. For a new filename there is no previous terrain to copy. Do not treat automatic backups as a replacement for the full pre-test copy.

## If saving fails

If Recovery names Land Ownership, leave the site. Check that the map, parcel definitions and profile belong to the same career. Reopen a known-good checkpoint with the matching files. Receipt verification cannot repair invalid parcel records. A wallet that failed to open may display zero for that session. The stored balance stays intact.

- Check **Esc → Save Manager → Recovery** and the loader log. A failed write does not declare a new successful checkpoint.
- If a write or index update fails, Save Manager attempts to keep or restore the previous file. After an interruption, keep the entire `save-manager/staging` directory and return to the register or restart. Save Manager checks pending files against the collected provider records before finishing the save. It can restore a retained previous file if verification fails.
- A rotating backup warning means the checkpoint and index were saved. Check free space and write access before relying on another automatic backup.
- Restore a missing provider before retrying an uncertain transaction. **Retry verification** asks the provider to check its durable receipt. It does not issue a new payment.
- Identity conflicts, missing databases, damaged records and unsupported formats require the matching backup or a compatible reader. Never edit profile.id to force a match.

## Unconfirmed payments

Open **Esc → Save Manager**. The message identifies the latest indexed save for the affected playthrough when available. A copied or earlier checkpoint still uses the same playthrough. The game cannot infer a missing receipt from a later balance.

Keep a separate copy of the full profile before continuing. The three automatic backup slots rotate as other careers save. When **Retry verification** is available it only checks the receipt. If the account failed to open, leave the site and reopen after recovery. If no reliable receipt exists, use a known-good matching backup on a separate profile copy. Never delete a pending transaction to force a retry.

Other careers can continue when they use independent records. A shared fleet can be affected even with separate balances. A payment against native profile credits also affects guests on that profile. For a fresh independent career, isolate both cash and fleet in New or Host New.

## Offline restoration

A complete profile backup is the preferred recovery source. Restoring a database can roll back every playthrough and managed account in that profile.

1. Close Dirt Town. Copy the entire affected profile to a new recovery folder before replacing anything.
2. Inspect save-manager/backups/0 through 2. Each completed generation has complete.txt listing profile ID, terrain filename and whether owned.toml was present. Ignore any generation without that marker. The slots rotate, so check timestamps and identity.
3. Restore into a **separate profile copy**. Keep the matching profile.id. With the game closed, replace the database and its matching terrain file as a pair. Use the original filename under saves. Restore player/owned.toml from the same generation when present. Do not mix an older database with leftover SQLite journal files.
4. Verify other sites and later checkpoints before returning the copy to use. A rotating backup includes one terrain file and the local database, while a full profile backup includes the other sites, legacy files and configuration.
5. To return to legacy mods, restore the entire original pre-migration profile and matching mod set.

Recovery is deliberately non-destructive in game. Backup creation follows native save completion and cannot make independent game, profile and SQLite writes physically simultaneous. There is no automatic cloud transfer.
