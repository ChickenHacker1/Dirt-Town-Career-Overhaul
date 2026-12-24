# Dynamic Missions 0.1.74 and Dirt Town Mod Loader 4.1.2

Reviewed 22 December 2026 for the public Steam build 27535554, game ID `8bc760ee0dcf`. The installed runtime log identified 4.0.6-community.1. The installed SDK header declares API 4.

## Recommendation

Build with the [4.1.2 SDK](https://github.com/veilednet/DirtTownModLoader/releases/tag/v4.1.2). Keep the current site-specific host and guest checks for mission saves and the existing online pause for contracts. A future co-op implementation needs a way to send authoritative offers, decisions, rewards and late-join state from the host to clients.

- The [release history](https://github.com/veilednet/DirtTownModLoader/blob/v4.1.2/CHANGELOG.md) covers the new public build's machine, owner, simulator and job lists in 4.1.0, the F10 default in 4.1.1 and staging4 support in 4.1.2. Online deliveries keep the game's placement. 4.1.2 also raises the callback limit from 16 to 32 per event and may re-enable F10 once. Check the spawner setting after upgrading.
- The [API 5 header](https://github.com/veilednet/DirtTownModLoader/blob/v4.1.2/sdk/modloader.h#L149-L161) exposes session and machine simulation queries. The upstream SDK tree is unchanged between tags v4.0.6 and v4.1.2. It exposes no contract replication or client request channel.
- [Tick dispatch](https://github.com/veilednet/DirtTownModLoader/blob/v4.1.2/src/ml_api.cpp#L460-L464) updates the loader's cached site. Frame dispatch does not. [Session detection](https://github.com/veilednet/DirtTownModLoader/blob/v4.1.2/src/luau_bridge.cpp#L278-L301) reads the same online byte as Dynamic Missions on this build. An unresolved read can look like single-player or player zero. The mission hooks already receive the specific site, including during load. Keeping the native checks also preserves the latched online role through disconnect until the site reopens.
- A machine's simulator can change when someone borrows it. Keep Paid Vehicles ownership and Cash Control wallet checks separate from simulation. Consider `Simulator` for future per-machine physics work.

## Evidence and limits

The [Nexus mod](https://www.nexusmods.com/dirttown/mods/87) was checked against the author's [4.1.1](https://github.com/veilednet/DirtTownModLoader/releases/tag/v4.1.1) and [4.1.2](https://github.com/veilednet/DirtTownModLoader/releases/tag/v4.1.2) releases. Player and SDK ZIPs were downloaded to `build/loader-review` and matched the published SHA-256 digests. The build used the 4.1.2 SDK header, identical to the tagged source at `7527acffd9e87d4884522d23b0599870d9c35bd6`.

The offline editor and mission fixtures passed with both headers. The packaged DLL passed API 4 and API 5 loader fixtures on the mapped game executable, including 20 hook registrations, New Save Settings discovery and rejection of staging4. The executable preflight checked 101 binary probes. The Mission Builder bridge read, wrote and reopened a test sidecar. Cash Control wallet and Paid Vehicles ownership, sale and cleanup fixtures also passed with the new header.

The loader was not installed or launched. For a live test, use identical mods and disposable accounts on both machines. Start the same map with each checkbox value. Compare the guest's native job list to the host's after joining and reconnecting. Verify that neither can accept a paused contract. Check that the host retains the choice and exactly one copy of each mission record after both manual and automatic saves, then reopen solo. The fixtures do not establish that the game sends the host's per-save preference to a joining client. Dynamic Missions still excludes staging4 (`c0b48cb517ec`).
