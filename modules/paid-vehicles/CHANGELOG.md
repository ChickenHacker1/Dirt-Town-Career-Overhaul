# Paid Vehicles changelog

## Paid Vehicles 0.4.18

Career Overhaul 0.2.156. Requires Save Manager 0.1.13 or later.

- Check the selected inventory before the wallet opens. Refuse a damaged inventory or a missing inventory required by the checkpoint.
- Report fatal fleet errors and revision conflicts to Save Manager immediately. This pauses mission payments, parcel purchases, equipment trades and saving together. Reopen the site with a valid matching profile to resume.
- Normal shop refusals remain retryable. No inventory or checkpoint format changes are required.

## Paid Vehicles 0.4.17

Career Overhaul 0.2.154. Requires Save Manager 0.1.13 or later.

- Keep shared vehicles in the player's fleet until an isolated wallet has a confirmed save. Check both accounts before paid purchases, sale returns, removals and settlement.
- Explain the first-save requirement in the Shop and Forward Station. Free equipment remains available, and guests can trade with their profile funds.

## Paid Vehicles 0.4.16

Career Overhaul 0.2.153. First save protection for isolated fleets.

- New and imported isolated fleets require a confirmed checkpoint before spending money or receiving sale proceeds. The Shop explains when to save. A failed first save keeps the restriction in place.
- Free equipment, starter grants, ordinary profile fleets and guest inventories remain available. The existing checkpoint and inventory formats are unchanged.
- Offline tests covered failed manual saves and autosaves, a successful retry, purchases retained across reload, and private guest trades with Save Manager 0.1.12. Live save-and-quit and two-client checks remain open.

## Paid Vehicles 0.4.15

Career Overhaul 0.2.145. Excavator categories in the Forward Station shop.

- Recognize seated excavators by their quick coupler or paired boom and stick, including French part names on fixed grapples. These machines now use excavator pricing when priced automatically.
- When multiple packs supply the same item ID, keep the category and price they agree on. If only prices disagree, keep the category and use the existing fallback price. Map prices still take priority.
- In a simulated station using 102 local Workshop quotes, all ten distinct excavators appeared under Excavators alongside the stock machine. The shared ID fix also restored quotes for `road_grader770`, `drm_140h_wing`, `drm_140h_blade` and `dump_t370`.
- Shop, pricing, ownership, shipping DLL and four-module Save Manager checks passed against build 27535554. Live gameplay and two-client verification remain open.

## Paid Vehicles 0.4.14

Career Overhaul 0.2.139. Isolated migration build for Save Manager 0.1.3 and Dynamic Missions 0.1.76.

- Save Manager owns launch, role selection and checkpoint hooks. Paid Vehicles imports legacy quantities, keeps explicit zeros after sales and preserves starter placements and pricing settings.
- Ordinary and guest purchases use the local profile. Isolated purchases use the host or solo playthrough. Each trade journals the signed amount and inventory change. Native profile credits still depend on Dirt Town's own file write.
- Deployed multiplayer sales require an active polling callback and a matching return receipt. A different player's deployed trailer no longer blocks sale of a local spare.
- The paired fixture covers refused mission delivery, automatic retry, loan access, reload and revocation. It substitutes native machine and station calls. Two-client and live terrain tests remain open.

## Paid Vehicles 0.4.13

- Multiplayer sales of deployed vehicles now require a successful Forward Station return for the seller's selected vehicle. Host F10 cleanup during a pending sale leaves the owner's inventory and balance unchanged.
- Both save paths preserve recorded starter placements when the Vehicles Shop or ownership is disabled or the profile is still loading. This prevents a deployed starter from also showing up as a spare after reloading.

Two-player Steam check pending. Have the host clear a parked guest vehicle while its sale is waiting for a return. If cleanup removes it first, verify that the guest retains the purchase without receiving a payout. Redeploy it and verify that a normal sale pays once.

## Paid Vehicles 0.4.12

- Fixed a case where host F10 cleanup left a parked vehicle behind because a client's PC was still simulating it. Cleanup checks for riders and connected equipment before removing it.
- The host can clear parked client equipment without selling it. Ordinary Forward Station returns and sales still require the owner.

Two-player Steam check pending. Deploy identical loaders from both accounts, fit a bucket to the guest's loader and have the guest drive it. Run host cleanup while the guest is seated, then again after they step out. Check that both screens agree, the guest can dispatch the loader again, and the ore load-out still works.

## Paid Vehicles 0.4.11

- Multiplayer hosts can run **Debug despawn all equipment** in the F10 Spawner. Cleanup covers all players' vehicles, trailers and loose or fitted attachments. Guests cannot run it.
- Cleanup preserves the Forward Station and the site's assigned Track Feeder, ore trucks and Tipper bodies. A change in which machines are protected cancels a stale confirmation.
- The Forward Station also treats the assigned Track Feeder as site equipment. Personal copies remain independent.

Two-player Steam check pending. On a test save, park personal copies beside an active load-out. Have both players step out, run cleanup as host and check both screens. Verify the trucks still load, personal equipment returns to the depot and balances stay unchanged.

## Paid Vehicles 0.4.10

- Fixed the "Multiple profiles" error that could leave the Shop and price previews empty. Local maps use their own profile. On other sites and at the main menu, Paid Vehicles checks the current Steam account.
- Added support for the profile's `workshop-mods` folder. If several profiles are present and the account is unavailable, stock prices and the Steam Workshop library remain available.
- Included default prices in the DLL for Mod Loader's hot reload mode. Personal price overrides still apply.

## Paid Vehicles 0.4.9

- The site's ore load-out trucks and tippers are excluded from starter grants, personal deployments, sales and player returns. A purchased hooklift remains independent, even when the site runs several of the same model.
- Blocked Forward Station sales show the reason while you hover over Sell and record it in the Paid Vehicles log.
- Existing profile quantities are preserved. A depot entry represents the profile or save inventory.

## Paid Vehicles 0.4.8

- Selling your only deployed vehicle from the Shop or Vehicles tab now despawns it automatically in multiplayer. Payment follows the confirmed return.
- Sales still use a spare first. If all your copies are deployed, choose the one to sell in On Site. Another player's vehicles never count towards your copies.

## Paid Vehicles 0.4.7

- Each player buys and dispatches equipment from a personal fleet. Hosted saves retain their settings, placements and vehicle quantities.
- Driving or riding in a vehicle no longer grants ownership in either game mode.
- On Site keeps the native owner names. Only the owner can despawn or sell a vehicle. The host checks direct and delayed returns.
- Online sales pay after the vehicle returns. The seller keeps purchased attachments. Cash Control users should update to 0.3.4.

### Two-player Steam test still pending

Use a copy of a save and back up both profiles. Host alone and compare the Vehicles tab with single-player. Deploy your only copy and sell it from the Shop, then repeat from Vehicles. Check that it disappears and pays once without a manual despawn. Join with a different profile and buy one stock and one modded model. Check each balance and dispatch menu. Swap seats, then buy and deploy identical models. Verify the owner names, disabled actions for borrowed machines and one payout for an owner's sale. Disconnect while a vehicle is on site and check that the remaining player cannot send it back. Rejoin and check the inventory. Save, reopen offline and compare the host's quantities, placements, settings and wallet. Repeat with an isolated fleet.

## Paid Vehicles 0.4.1–0.4.6

~~~text
0.4.1: Updated the Forward Station and vehicle ownership system for Dirt Town 0.2.0, Steam build 27535554.
0.4.1: Restored map editor and New Save Settings support on the new game build.
0.4.2: Fixed Workshop vehicle categories and prices when running a separate copy of Dirt Town.
0.4.2: Combined identical Workshop definitions into one quote. Conflicting definitions use the category default.
0.4.3: Added support for buying, saving and selling up to 20 copies of each vehicle model.
0.4.3: Prevented players from spawning more copies than they own.
0.4.3: Counted starter and discovered vehicles as deployed while leaving undiscovered vehicles unclaimed.
0.4.4: Allowed players to sell parked or fitted attachments without returning them to the Forward Station.
0.4.4: Included fitted, owned attachments in the resale value when selling a deployed vehicle.
0.4.5: Added Sell vehicle beside Spawn in the Vehicles tab. Sales use a depot copy first.
0.4.5: Added an Owned count to each vehicle thumbnail and kept the deployed count beside the vehicle name.
0.4.6: Fixed pricing and price overrides for pin-mounted attachments and towed equipment.
0.4.6: Set starting prices of $95,000 for towed jaw crushers and $28,000 for mounted claws.
0.4.6: Prevented the Shop from applying a price quote for the wrong equipment type.
~~~

## Earlier releases

| Version | Changes |
| --- | --- |
| **0.3.13** | The **Starting equipment** picker reads bundled map recipes and preselects the vehicles marked **Owned** in the editor, including the starters on Valley and Flower Hill. |
| **0.3.12** | Vanilla vehicles appear at the top of the **Starting equipment** picker. Players can choose available attachments and trailers as starting equipment too. |
| **0.3.11** | Choose which available stock and mod vehicle models start owned for free. The picker starts from the map's starting fleet, and grants follow the new save's fleet isolation setting. |
| **0.3.10** | Preview Shop prices for available equipment while editing detailed price weights for a new save. The overall multiplier appears above the other weights and stays synchronized with the main settings panel. The two-pane layout uses Dirt Town Shared GUI 0.1.3. |
| **0.3.9** | Sell owned attachments and trailers from the Shop or their Forward Station panels. Sales use the same resale percentage as vehicles. Return all deployed copies of an attachment or trailer to the depot before selling it. |
| **0.3.8** | Set vehicle resale to 0–100% in the map editor and override it in **New Save Settings**. The default remains 75%. All equipment sold by Paid Vehicles, including attachments and trailers, must be available in Dirt Town's dispatch list. |
| **0.3.7** | Vehicle purchases require the game to list the model for dispatch. Previously purchased vehicles excluded from dispatch are marked **Unavailable** and remain eligible for resale. |
| **0.3.6** | Clarified that the entry option applies to unowned vehicles already spawned when the map starts. Set the overall multiplier to **0** to make calculated Shop prices free. A detailed weight of **0** disables that spec's influence. |
| **0.3.5** | **Dirt Town Shared GUI** now hosts New Save Settings. A **Detailed price weights** button opens a separate window for individual weights. |
| **0.3.4** | Choose fleet isolation, entry to unowned map vehicles, and calculated price weights in the shared **New Save Settings** dialog. The overall multiplier is shown first, with individual weights available on demand. New saves start from map defaults and remember the player's choices. |
| **0.3.3** | Placed vehicles allow entry by default. Taking the driver's seat claims the vehicle for the active fleet. Map authors can enable **Restrict access to unowned vehicles** in the Pricing panel. Mission access grants remain temporary. |
| **0.3.2** | Mission deliveries fit the stock wheel loader and excavator buckets. Compatible Workshop vehicles can use their declared starting attachment. Haulers retain their built-in cargo beds. Fixed the placement API's heading conversion. |
| **0.3.1** | Added a named-vehicle API for coordinate-based spawning and temporary access to a single vehicle. Dynamic Missions uses it to deliver and lend equipment for accepted missions. |
| **0.2.26** | Fixed a bug that gave every site a separate fleet. Regular sites now share vehicle, attachment, and trailer ownership through the player profile. Sites with **Map-only ownership** enabled keep a separate fleet in each terrain save. |
| **0.2.25** | This beta focuses on single-map pricing, starting equipment, and map-only ownership. Cross-map fleets and linked saves are deferred. |
| **0.2.20** | An editor-owned starter vehicle grants the attachment fitted by the map author. |
| **0.2.19** | Owned vehicles dispatch with an empty mount when the selected optional attachment is unowned. |
| **0.2.17** | The Pricing editor keeps **Save** at the bottom left and **Cancel** at the bottom right while the settings and price preview scroll above them. |
| **0.2.16** | The map editor shows the pricing-weight directions directly above the weights table. |
| **0.2.15** | The map editor’s equipment price preview grows and shrinks with the Pricing window in both stacked and side-by-side layouts. |
| **0.2.14** | Sell an owned vehicle directly from its Forward Station panel. Confirm the displayed payout to automatically despawn deployed copies and receive 75% of the current Shop price without a return fee. |
| **0.2.7** | Shop purchases and vehicle sales use the active Cash Control wallet on opted-in maps. |
| **0.2.5** | Map authors can set an exact **Map price** for an item and choose whether to **Honor external price overrides**. Exact map prices apply in all three pricing modes. |
| **0.2.4** | The editor gained a searchable **Price preview** for loaded stock and modded vehicles, attachments, and trailers. Quotes update as map price weights are edited. |
| **0.2.3** | Map authors can mark a placed vehicle **Owned** in its info panel. A new single-player run starts with that model available for entry and dispatch. |
| **0.2.2** | **Map-only ownership** gives an opted-in map its own terrain-save fleet. The setting takes effect the next time the site loads. |
| **0.2.1** | Owned vehicles can be sold through the Forward Station Shop for 75% of the current Shop price. A deployed vehicle must be returned before it can be sold. |

For purchases made in an older regular-site save, open that save once and save or leave the site normally to carry its purchases into the shared fleet. Any sales already recorded in the shared fleet still take precedence.

## Three-site ownership check

Use the same single-player profile on three disposable saves. In the map editor’s **Pricing** panel, leave **Map-only ownership** off on sites A and B and turn it on for site C. Give all three sites a Forward Station and pick a vehicle that starts unowned on all three. Make sure you can afford it twice.

- [ ] **Site A.** Buy the vehicle, then save and leave the site normally.
- [ ] **Site B.** Confirm the vehicle shows **Owned** in the Shop and can be dispatched without paying again.
- [ ] **Site C.** Confirm the same model is still for sale. Buy it for C’s fleet, then save and leave.
- [ ] **Site B.** Sell the vehicle and save. Reopen A’s earlier save and confirm the vehicle is for sale. Reopen C and confirm its copy is still owned.

## Additional beta checks

Use a disposable single-player save and two saved local maps so you can test purchases, sales, and map editing with separate fleets.

- [ ] **Check mod prices.** On a default map with no overrides, check a towed jaw crusher for $95,000 in New Save Settings and the Shop. Compare a pin-mounted bucket and a tipping trailer with the pricing tool. Set personal prices for all three and check the new quotes.
- [ ] **Sell from Vehicles.** Buy two loaders, deploy one with a bucket and check for **Owned 2** and a deployed count of **1**. Use **Sell vehicle** beside **Spawn**. Verify the quoted payout excludes the bucket. Confirm once and check that the loader and bucket stay on site, the badge drops to **Owned 1** and the balance increases once. Reload and check the counts again.
- [ ] **Check vehicle thumbnails.** Compare a stock model with a Workshop model. Verify badge placement after scrolling, including a two-digit total. Check that the card still responds when clicking the badge. Attachments and trailers should have no vehicle badge.
- [ ] **Sell a bucket.** Sell an owned Large loader bucket while fitted. Check that the loader stays, the bucket disappears, and only one payment arrives. Repeat with a parked bucket.
- [ ] **Sell a loader with a bucket.** Choose the loader in **On Site**. Check that the quote includes the fitted bucket. Confirm, reload, and check that neither item can be sold a second time. Repeat after swapping buckets and verify the parked tool remains.
- [ ] **Buy and dispatch.** In **Forward Station → Shop**, buy an unowned vehicle. The displayed price leaves your balance once and its model becomes available for entry and dispatch. Return to the Shop and verify that it shows as owned.
- [ ] **Buy another.** Deploy one copy and check that the next spawn is blocked. Buy a second, deploy it, save and reload. Check for two owned and two deployed. Sell a specific copy in **On Site** and check that only that machine disappears and only one payment arrives.
- [ ] **Discover a placement.** Place two identical vehicles without marking either as owned. Drive just one on an unrestricted map and reload. Check that the Vehicles badge reads 1, only that vehicle shows as yours, and the other has no sale action.
- [ ] **Check a starter loader.** Mark a Large wheel loader **Owned** and fit a rock bucket. Start a fresh save on that map and check that the loader already counts as deployed and the rock bucket is owned. Repeat with **None** in a fresh save and check that the editor grants just the loader.
- [ ] **Choose starting equipment.** Create an isolated save, uncheck a map starter, and select another vehicle, an attachment, and a trailer. Check that the selected equipment is available at the Forward Station at no cost. Sell an item, save, and confirm that it remains sold when you continue.
- [ ] **Sell a deployed vehicle.** Dispatch the purchased vehicle. Select it at the Forward Station, choose **Sell vehicle** beside **Despawn**, and confirm the displayed payout. Check that the vehicle despawns, the model leaves the fleet, and your balance increases by exactly 75% of the current Shop price. Reopen the map and check that the sale persisted.
- [ ] **Set prices in the editor.** Open **Pricing**, adjust a weight, and check that **Price preview** updates. Resize the window vertically and check that the preview shows more rows as the window grows. Set an exact **Map price** for one item, save, and check the Shop quote. If an item already has an external price override, toggle **Honor external price overrides** and compare its quote.
- [ ] **Start with an owned model.** Place a vehicle, select it, check **Owned**, and save the map. Start a new run and check that the model is available without a purchase.
- [ ] **Isolate fleets.** Enable **Map-only ownership** on two maps. Buy a model on one and verify that the other has its own fleet. Open a second save on the first map and check that it uses its own saved fleet.
- [ ] **Use a Cash Control wallet.** Enable Cash Control on a test map with enough starting cash. Buy and sell a vehicle there and check the debits and proceeds in that wallet. Open a map in a different cash scope and check its separate balance.
