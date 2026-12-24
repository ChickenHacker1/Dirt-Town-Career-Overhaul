# Save Manager 0.1.13

Release candidate for Dirt Town 0.2.0, Steam build 27535554, executable ID `8bc760ee0dcf`, Windows x64. Built with the Dirt Town Mod Loader 4.1.2 SDK. Minimum loader 4.1.1.

## Before starting

Use a separate test installation and a disposable copy of a complete profile. Back up the original outside the game. Read [migration and recovery](MIGRATION.md) first.

1. Close Dirt Town. In the isolated installation, use a clean mods directory. Keep the standalone New Save Settings and Linked Saves runtimes disabled.
2. Leave out older Land Ownership, Cash Control, Paid Vehicles or Dynamic Missions builds. Save Manager disables itself alongside legacy writers or duplicate runtimes.
3. Put **Save-Manager-0.1.13.zip**, **Cash-Control-0.3.6.zip**, **Paid-Vehicles-0.4.18.zip**, **Land-Ownership-0.1.41.zip** and **Dynamic-Missions-0.1.77.zip** in the test game's mods folder. Leave the ZIPs intact. Disable DLL hot reload and restart.
4. Verify the log reports Save Manager 0.1.13 ready. Check for conflicts before opening a site. Confirm **Cash Control 0.3.6**, **Paid Vehicles 0.4.18**, **Land Ownership 0.1.41** and **Dynamic Missions 0.1.77** appear under **Esc → Save Manager → Save providers**.

## Playing

- Choose **New** for a single-player save or **Host New** for a hosted game. Guests use their own profile records.
- Use **Continue** for a compatible save. Keep experimental multi-site careers with their original profile and mod versions. This build refuses those saves and leaves them in place.
- Open **Esc → Save Manager** during play for save identity, role, checkpoint, providers and recovery.
- If Land Ownership cannot validate a site, payments, trades and saving pause for that session. Leave the site and check the matching map and profile before reopening. Sites without authored parcels remain playable.
- Paid Vehicles 0.4.18 checks the selected inventory before opening the wallet. If a fleet revision changes during play, payments, trades and saves pause together. Reopen the site to read the current inventory. Restore a complete matching profile backup if the inventory is missing or damaged.
- Manual saves and autosaves verify the provider data and checkpoint index before reporting success. If a save fails, keep the game open and retry. A separate rotating backup warning means the checkpoint saved successfully.
- Large saves automatically use a compact format. Existing saves remain readable. Keep Save Manager 0.1.12 or later installed once a checkpoint uses this format. If a save still exceeds capacity, check the provider sizes in the message and log.
- An unconfirmed payment protects the affected career and any wallet or fleet involved. Other careers can continue. To start independently, select both **Isolate this save's cash account** and **Isolate this save's fleet**. See [recovery instructions](MIGRATION.md) before restoring any files.
- Loading an earlier checkpoint restores its provider snapshot. Durable provider transactions keep their committed state. Moving careers between profiles requires a full matching backup.
- **Dynamic Missions → Default to contract jobs** starts checked. Clear it for vanilla handling of unconfigured jobs. Authored rules remain active. Canceling leaves other saves unchanged.
- Save Manager restores mission snapshots and keeps separate playthrough receipts for paid contract tasks.
- Starting with 0.1.11, reopening the same legacy save or an identical copy on this profile reuses its payment receipts. For a conversion made with an earlier version, continue from the managed slot.
- Paid Vehicles stores personal fleets in the local profile and isolated fleets in the host or solo playthrough. Save once before paid equipment trades if either the fleet or wallet is isolated. This keeps the proceeds from selling a shared vehicle accessible after reload. Quantities and sales survive terrain rewind. Vehicle loans for missions remain single-player only.
- Cash Control keeps the host's chosen account. Guests use their own local profile balance. New isolated wallets belong to the playthrough. Rewinding a checkpoint keeps the current balance.
- After the first managed payment using global credits, Save Manager keeps the balance with the ownership and payment records. If the native profile write fails, retry it. A stale `owned.toml` cannot refund a purchase. Keep Save Manager active when using that profile.
- Land Ownership keeps parcel titles, permissions and settled fines with the single-player playthrough. Save a new managed checkpoint before trading.

## Development

From a Visual Studio 2022 x64 Developer Command Prompt, use the 4.1.2 SDK directory as the first argument. The second test argument is the supported executable. Paths with spaces require quotes.

```bat
build.cmd "<sdk directory>"
tests\run.cmd "<sdk directory>" "<path to dirttown.exe>"
rem Build all four gameplay mods first. This includes the mission and vehicle suites.
tests\run-land.cmd "<sdk directory>" "<path to dirttown.exe>"
python -B package.py
```

The test command rebuilds the DLL. It uses the workspace's ImGui source and shared GUI headers read-only. Fixture state is under build. The startup probe uses a mock loader and a non-executable game mapping. Keep its test DLLs out of the game.

See [API.md](API.md), [SAVE-FORMAT.md](SAVE-FORMAT.md), [MIGRATION.md](MIGRATION.md) and [CHANGELOG.md](CHANGELOG.md).
