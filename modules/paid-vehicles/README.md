# Paid Vehicles

**Paid Vehicles 0.4.18 requires Save Manager 0.1.13 for gameplay.** This isolated test build adds equipment purchases and ownership to the Forward Station. Players can buy stock and compatible modded vehicles, attachments, and trailers. Equipment authors can set prices, map creators can tune purchase prices for a site, and code mods can build progression around ownership and vehicle access.

## Save Manager test build

The local profile holds ordinary and guest fleets. An isolated fleet belongs to the selected playthrough, including when the player hosts it. Returning to an older managed checkpoint restores terrain, starter placements and price settings. It keeps the latest purchases and sales. Physical machines can therefore differ from current quantities.

**Save once if either your fleet or your wallet is isolated.** Paid purchases and sales for cash unlock after the first successful manual save or autosave. This includes selling a shared vehicle into a new isolated wallet. If saving fails, the vehicle stays yours. Keep the site open and retry. You can still use starters and acquire free equipment. Players using a profile fleet and a profile balance, including guests, can trade immediately.

Keep using the managed copy so you can return to your fleet. Back up the entire profile, including the database, before changing builds.

**If Save Manager reports a fleet failure**, stop playing that site. Payments, purchases and saving are paused. After a revision conflict, close and reopen the site to load the current inventory. If the inventory is missing or damaged, keep a copy of the affected profile and restore a complete matching backup. An ordinary refused purchase or a busy station can be retried without reopening.

## Multiplayer

Host **F10** debug cleanup clears parked client vehicles even when the client's PC is still simulating them. Have everyone step out before running cleanup. If cleanup removes a vehicle while its owner is trying to sell it, the owner keeps the purchase and receives no sale proceeds.

Saving with the Vehicles Shop or ownership turned off now preserves existing starter placement records. When you turn the settings back on, a starter still on site counts as deployed. This update cannot restore records already erased by an earlier save.

If an earlier version reported "Multiple profiles", update the ZIP and restart Dirt Town. Keep all profile folders and saves in place. Open **Forward Station → Shop** to check compatible Workshop equipment. **Vehicles** lists equipment you own.

Each player has a personal **Forward Station > Vehicles** menu. Buy a vehicle in the Shop to put it in your inventory. Entering a vehicle lets you drive it without acquiring it, including in single-player.

- **Hosting** keeps your existing fleet and account choices. An isolated save keeps its own fleet. Map starters belong to the host.
- **Joining** uses your own Dirt Town profile and credits, like an attachment purchase. Your purchases stay with your profile when you reconnect. The host's starter equipment and save inventory stay with the host.
- **On Site** shows the native owner for each machine. You can borrow a vehicle. Only the owner may despawn or sell it, even if two players own the same model or the owner disconnects.
- **Ore load-out equipment** belongs to the site. The assigned Track Feeder, Hooklift trucks and Tipper bodies stay out of your personal deployment count. You can buy and sell personal copies independently.
- **Selling online** from the Shop or Vehicles tab sells a spare first. If your only copy is on site, confirming the sale requests its return. If you have several copies and all are deployed, choose the exact vehicle in **On Site** and sell it there. The Forward Station must confirm the return of that vehicle before you receive payment. You keep your attachment purchases. If the sale times out, check your depot before retrying. Return deployed attachments and trailers before selling them.

Use the same game build, compatible loader, Paid Vehicles version and equipment mods on every PC. Leave vehicle ownership and the Shop enabled. Each copy enforces its own purchases. The host checks who can send a machine back. Back up your save and profile before testing. Two-player Steam testing is still pending.

[Changelog and play-test checklist](CHANGELOG.md)

## Install and play

Use Windows x64, Dirt Town 0.2.0 Steam build 27535554 (8bc760ee0dcf) and Mod Loader 4.1.1 or later. This test build uses the 4.1.2 SDK.

1. Close Dirt Town. In a separate test installation with a disposable profile, place **Paid-Vehicles-0.4.18.zip** and **Save-Manager-0.1.13.zip** in the clean mods folder. Add **Dynamic-Missions-0.1.77.zip** for single-player vehicle deliveries. Cash Control 0.3.6 and Land Ownership 0.1.41 are also supported. Leave out New Save Settings, Linked Saves and older versions. Restart with hot reload off.
2. Check **Esc → Save Manager → Save providers** for Paid Vehicles. See the [migration and recovery guide](../save-manager/MIGRATION.md) before loading an old save.
3. Continue a site, host a save or join a game. Open **Forward Station → Shop**, choose a vehicle, attachment, or trailer, and confirm the purchase.

## Start a new save

Choose **New** or **Host New** in the Site Register. The Paid Vehicles section in **Save Manager** starts from the map's Paid Vehicles settings and fills in missing price weights using your configured pricing mode. You can adjust a map that ships without a Paid Vehicles configuration too. **Host New Save** applies the choices to the host. Guests keep their own inventories and do not receive host price overrides.

[Save Manager source and build instructions](../save-manager/README.md)

- **Isolate this save's fleet** gives this save its own vehicles, attachments, and trailers. Leave it off to use the profile fleet.
- **Allow entry to vehicles that start on the map** allows driving placed vehicles in single-player. Turn it off to require ownership or temporary access. Multiplayer uses Dirt Town's shared driving rules.
- **Starting equipment** lets you choose vehicles, attachments, and trailers to own for free. Vanilla vehicles appear first, followed by modded vehicles, attachments, and trailers. A map starter's fitted attachment follows the vehicle's selection by default, and you can choose it separately. Use the Forward Station to dispatch added equipment. Equipment you already own in the shared fleet carries over.
- **Overall price multiplier** scales calculated Shop prices. **0** makes them free. Use **Detailed price weights** to adjust individual equipment specs and see current Shop prices as you edit. Exact item prices bypass the weights.
- **Resale percentage** sets how much of the current Shop price you receive when you sell equipment. Enter a whole percentage from **0 to 100**. The starting value comes from the map and defaults to **75%**.

Choose **Start New Save** to confirm. Continuing the save restores its choices. Saves made before 0.3.4 use the map's settings.

## Buy and deploy vehicles

In **Forward Station > Vehicles**, the badge at the top left of each thumbnail counts every copy you own, including copies already on site. For example, **Owned 3** with **1** beside the vehicle name means you have two copies at the depot. An empty box means none of yours are deployed.

Choose **Buy another** on an owned vehicle's Shop quote to add a copy. You can own up to 20 copies per vehicle model. The site limit still applies. The quote shows how many you own and how many are on this site. When all copies are deployed, return one or buy another before spawning again. Respawning an existing machine uses its current slot. Attachments and trailers keep their existing ownership rules.

On a shared profile, a recorded zero quantity prevents the next map from granting the same starter again. The machine can still appear on the map as site owned.

Each model owned in an earlier version starts with one copy. If you already deployed extra copies, return the surplus or buy enough copies to cover it before selling or spawning more. The update leaves the machines in place. Previously recorded placements are preserved. Driving another copy does not add it to your fleet.

Purchases use the in-game balance. Ordinary sites share equipment ownership through the player profile. Sites with **Map-only ownership** enabled use a separate fleet for that playthrough. If the Forward Station selects an unowned attachment, it dispatches the owned vehicle without it. Buy the attachment separately to have it fitted. A purchased copy and a borrowed copy of the same model have separate owners. Temporary mission access remains separate. The game continues to handle Materials purchases.

To carry forward purchases from an older regular-site save, open that save once and save or leave the site normally. Sales already recorded in the shared fleet still take precedence.

Purchases and sales use the active Cash Control wallet or the native balance. Save Manager journals the inventory revision and trade amount together. Restore a matching backup if a trade cannot be verified after a crash.

### Single-player sales

Select an owned vehicle, attachment, or trailer at the Forward Station or in the Shop and choose its **Sell** action. Sales pay the configured share of the current Shop price. Existing saves without their own resale percentage use the map's rate, with **75%** as the fallback. The **Vehicles** tab and the Shop both sell a depot copy first. Selling a depot copy leaves deployed vehicles and their fitted attachments in place. If all copies are deployed and there are several, select the exact vehicle in **On Site**. Selling a deployed vehicle removes that copy and its fitted, owned attachments without a return fee. The confirmation shows the combined payout. Detach a tool first if you want to keep it.

You can sell an attachment directly without returning it to the Forward Station. The sale removes your parked and fitted copies of that attachment model and leaves the vehicles in place. Each model has one attachment purchase, so it pays out once. When you sell a vehicle, matching tools on other vehicles stay fitted but have no further resale value until you buy the model again. Trailers still require a return before sale.

Dirt Town loads Workshop equipment directly. The Shop prices the compatible equipment the game exposes in its station catalog. Generated prices are provisional. A fresh save with little or no money may need a starting equipment grant, mission payouts, or custom pricing to get going.

To temporarily restore standard dispatch and entry rules, set `vehicle ownership = off` in `mod_configs/paid_vehicles.ini` and restart. Set `vehicles shop = off` to disable the added Shop catalogs.

## For equipment mod authors

Use the `id` from the item's `[[item]]` entry in your format 2 `mod.toml`. Choose a distinct item ID so Paid Vehicles can match it to the game's station catalog. Exact author prices and calculated quotes require the item to be loaded by Dirt Town before it can appear in the Shop.

- **Steam Workshop.** Add a comment such as `# paid-vehicles: heavy_rock_bucket = 12500` to your manifest. The comment travels with the manifest through Dirt Town's Workshop publisher.
- **Complete folder download.** Include `paid-vehicles.toml` beside the manifest and put your item prices under `[prices]`.
- **Calculated prices.** Supply the equipment's usual Dirt Town specs, such as engine power, gearing, cargo space, blade size, or bucket geometry. Paid Vehicles fills in a quote using the available measurements and the appropriate reference prices.

Use positive whole amounts in game currency. The Shop shows the final quote after applying any local player overrides. Press **Alt+V** to open or refresh the read-only price preview and **Alt+N** to cycle through scanned definitions. The preview can include files from disabled packs. Check the Shop to confirm the game has loaded the item. [Equipment author guide and examples](MOD-AUTHOR-GUIDE.md)

## For map creators

To grant a starting vehicle, select it in the site editor, choose its attachment, check **Owned**, and save the map. A new single-player save starts with that vehicle model and its fitted attachment at no cost. Choosing **None** grants only the vehicle. The placement grants ownership when **Map-only ownership** is enabled as well.

For a mission loan, leave the placed vehicle's **Owned** checkbox clear and enable **Restrict access to unowned vehicles** in the map's **Pricing** panel. Dynamic Missions can grant entry to a named vehicle while the mission is active. This toggle is off by default and applies independently of **Map-only ownership**.

1. Open a saved local map in the site editor and click **Pricing** in the bottom toolbar.
2. Turn on **Map-only ownership** to give this map its own fleet. Check **Set** next to the price weights you want the map to supply.
3. Search **Price preview** to see live quotes for installed vehicles, attachments, and trailers. Select an item to enter its exact **Map price**. Turn off **Honor external price overrides** to use calculated prices for items without a map price.
4. Click **Save** at the bottom of the Pricing panel. When sharing the map, include the generated `<map>.paid-vehicles.toml` alongside the map's `<map>.toml` in the local site folder, `%APPDATA%/Dirt Town/<profile>/sites/<map>/`. Keep both files together and give them the same map name. Include the compatible equipment pack when the map relies on modded items.

Map prices apply in all three player pricing modes and bypass price weights. The player's tuning mode controls how calculated prices use those weights. [Map packaging and tuning guide](package/paid_vehicles/PRICING.md)

## For code mod developers

Include [`paid_vehicles_api.h`](package/paid_vehicles/paid_vehicles_api.h) and resolve the versioned exports from the loaded Paid Vehicles DLL. Make calls from a main-thread `ML_FRAME` or `ML_TICK` callback with its current `site` value. Check the API version and table size before reading optional entries. If Paid Vehicles is an optional integration, handle a missing DLL or export and an unavailable result when the local profile is unavailable. The access and placed-vehicle APIs remain single-player only.

| Export | What you can do |
| --- | --- |
| `PVGetOwnershipApi` | Check, grant, or revoke ownership for loaded equipment. Use `visit_vehicles` to read current vehicle offers, prices, ownership, and affordability for the active site. |
| `PVGetVehicleAccessApi` | Read or temporarily override entry permission for all placed copies of a vehicle model during the active site session. |
| `PVGetPlacedVehicleApi` | Spawn a named vehicle at map coordinates or temporarily override entry to that individual vehicle. |

For example, a mission mod can check whether the player owns a dozer, grant one as a reward, or lend a placed dozer for a job. Ownership grants are saved on the game's next normal save. For a loan, use `PV_VEHICLE_ACCESS_FORCE_ALLOW` during the job and restore `PV_VEHICLE_ACCESS_FOLLOW_OWNERSHIP` when it ends. Temporary entry overrides expire when the site closes or a save is loaded. [API reference and C++ examples](package/paid_vehicles/OWNERSHIP-API.md)

## Player price overrides

Create `mod_configs/paid_vehicles/prices.toml` in the Dirt Town installation folder to set exact item prices. Use `[vanilla]` with the native item ID for stock equipment, and `[overrides.<mod_id>]` with the manifest item ID for modded equipment.

```toml
[vanilla]
dozer = 65000

[overrides.my_tool_pack]
heavy_rock_bucket = 10000
```

For modded items, Paid Vehicles uses the first valid exact price from the personal override, packaged override, author sidecar, and author manifest comment, in that order. Items without a valid exact price receive a calculated quote. Personal stock prices take priority over packaged stock prices.

To adjust calculated prices across equipment, edit `mod_configs/paid_vehicles/tuning.toml`, which Paid Vehicles creates on launch if missing. The three modes are **map first with global fallback**, **global only**, and **map first with built-in defaults fallback**. Tuning applies per field. [Configuration keys and ranges](package/paid_vehicles/PRICING.md)

## Debugging and support

- **Clear a test site.** On foot in single-player or as the multiplayer host, press **F10** and choose **Paid Vehicles: Debug despawn all equipment**. This clears equipment belonging to all players. The Forward Station and the site's ore load-out equipment stay in place. A later save can persist the removals. This requires a loader with Spawner support. If disabled, set `spawner = true` in `mod_configs/mod_loader.ini`. The local compatibility loader lacks F10 support. [Debug cleanup details](package/paid_vehicles/DEBUG-CLEANUP.md)
- **Report a problem.** Include your game build, Mod Loader version, Paid Vehicles version, and steps to reproduce it. Attach the relevant session log from `mods/logs/paid_vehicles/`. Paid Vehicles also writes to `mods/modloader.log`.

## Build from source

Use an x64 Visual Studio Developer Command Prompt and the Mod Loader 4.0.6 SDK. Run `build.cmd` with the path to the SDK folder that contains `modloader.h`. The [shared GUI headers](framework/gui) and [Dear ImGui sources](vendor/imgui) are part of this checkout and compile into the DLL. The build writes the DLL to `package/paid_vehicles/` and the pricing CLI to `build/`. [Mod Loader SDK](https://github.com/veilednet/DirtTownModLoader/blob/v4.0.6/docs/CODE_MODS.md)

```bat
build.cmd "C:\path\to\mod-loader\sdk"
```

To preview quotes for a set of equipment definitions, run:

```powershell
.\build\price-preview.exe .\package\paid_vehicles\prices.toml 'C:\path\to\mods'
```

The CLI uses the same pricing scanner as the Paid Vehicles DLL, including the stock references, equipment geometry estimates, and drivetrain adjustments. See the [pricing guide](package/paid_vehicles/PRICING.md) for CLI arguments that reproduce a map's tuning and player overrides.

After building, run `tests\run-shop-navigation.cmd "C:\path\to\mod-loader\sdk"` to check price resolution, Shop input, dispatch, cleanup, and ownership. Run `tests\run-shipping.cmd "C:\path\to\Dirt Town\dirttown.exe" "C:\path\to\mod-loader\sdk"` for the native build checks and loader fixture. The shipping test uses Python. [Project license](LICENSE) · [Third-party notices](package/paid_vehicles/THIRD-PARTY-LICENSES.txt)
