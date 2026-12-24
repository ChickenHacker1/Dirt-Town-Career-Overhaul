# Dynamic Missions

**Dynamic Missions 0.1.77 requires Save Manager 0.1.2 or later for gameplay.** This migration test build targets Steam 27535554 (`8bc760ee0dcf`), Mod Loader 4.1.1 or later, built with the 4.1.2 SDK. Editor tools remain available independently.

Use an isolated installation with a disposable profile copy. Put `Dynamic-Missions-0.1.77.zip` and `Save-Manager-0.1.13.zip` in its clean `mods` folder. Add `Land-Ownership-0.1.41.zip` for purchase history. Leave out New Save Settings, Linked Saves and older versions of these modules. Restart and confirm that **Esc → Save Manager → Save providers** lists Dynamic Missions. Read the [migration and rollback instructions](../save-manager/MIGRATION.md) before importing old saves.

Mission Builder 0.1.8 is the optional guided editor for this build. Jobs and the editor use the same local and Workshop measurements. Map authors can set one or both limits from a measured model without requiring that exact model.

This test set also supports Paid Vehicles 0.4.17 and Cash Control 0.3.6. Map rules apply where their providers are available.

Native code mods can inspect dynamic offers, read mission completion, accept or reject pending offers, and abandon active jobs through the [Dynamic Missions API](package/dynamic_missions/MISSION-API.md).

## Player offer preview

### Changes in 0.1.77

Parcel purchase requirements now use Land Ownership 0.1.40 purchase history alongside saved mission events. A rewind keeps the purchase credited even if resale is disabled.

### Changes in 0.1.76

- **Esc → Jobs** shows **Waiting for vehicle delivery** on an accepted job until its vehicle is ready. After a failed delivery you can retry immediately on resuming play or cancel without losing money or reputation. The combined test now runs the Paid Vehicles provider with simulated native machine placement. Keep the older Paid Vehicles mod out of this test installation.
- Authored **Site resources** appear on the second offer page or after the other details on longer offers. These notes describe materials, facilities and disposal locations. They do not restrict acceptance or require Paid Vehicles.

#### Large saves with Save Manager 0.1.2

The paired test in `save-manager/tests/run-missions.cmd` restored 1,024 of 1,024 decisions after legacy import and managed reload at 4,096, 4,097 and 65,536 shared native records. The 4,096-record cutoff no longer applies. The 65,536 total includes the rows Save Manager adds.

The mission payload must still be smaller than 128 KiB. With four fields per job, 1,024 jobs used 73,394 bytes in the managed format and restored at both 4,096 and 4,097 shared records. The legacy version exceeded 151,000 bytes and blocked import and both save paths at either count. Keep the original save and profile backup if migration fails.

### Changes in 0.1.75

- Save Manager now owns launch settings, checkpoint loading, both native save collectors and file confirmation. A mission provider restores the selected snapshot after identity and role resolution. Only the host or a solo player contributes terrain records.
- The provider imports old mission records, including the contract default, pacing, unlocks, decisions, submission status, payout totals, reputation and inspection state. Save to a new managed slot before taking paid work.
- Positive contract task credits create a playthrough receipt. Reloading an earlier managed checkpoint restores the job without repeating a paid task. Keep mission IDs and the task order within each mission stable. Earlier builds have no individual task receipts.
- A corrupt snapshot or unconfirmed payment blocks managed saving. Check **Esc → Save Manager → Recovery**. If a payment cannot be verified after a crash, restore a complete profile backup.

### Contract defaults introduced in 0.1.74

In **Save Manager → Dynamic Missions**, choose **Default to contract jobs** when starting a new save or using **Host New**.

- **Checked** by default. Jobs without rules arrive gradually as contracts with no equipment, reputation, land purchase or prerequisite requirements.
- **Unchecked** leaves unconfigured jobs in the native Jobs list. On a vanilla map you can play ordinary jobs while keeping the mod installed.
- **Either way**, authored contracts, regular jobs and unlock rules stay in effect. On older maps, jobs with their own requirements keep those rules. An unconfigured job can still unlock a follow-up when completed. Map-wide reputation rules still apply.

The choice belongs to the terrain save. Canceling setup leaves other saves alone. The host retains the choice in each checkpoint. Saves without a recorded choice keep the checked behavior. A missing or invalid companion file uses the chosen default. Correct an invalid file to restore its rules.

**Multiplayer.** Contract decisions and progression remain paused online. Host New chooses how fallback jobs will behave when the host returns to solo play. No new client synchronization is provided. See the [4.1.2 loader review](LOADER-REVIEW.md) for test coverage and limitations.

### Changes in 0.1.73

- **Contracts by default.** Built-in maps, maps without a companion file and unlisted missions on older maps use the usual randomized schedule. An unconfigured contract has no vehicle, reputation, parcel purchase or prerequisite requirements. Native objectives still apply. Existing rules remain in effect when present.
- **Map upgrades.** An older file listed only contracts. Previously unlisted regular jobs now become contracts. To keep a job regular, clear **Contract-style mission** in the editor and save the map. A missing or unreadable rules file leaves the map untouched. Invalid files trigger a warning and the game uses unrestricted contracts until a corrected map is loaded. Existing decisions still apply.
- **Save protection.** A mission record write failure stops the save and reports the error. Retry the save before exiting. The 0.1.73 save format is read during migration.
- **Online sessions.** Contract draws, mission decisions, contract payments and progression pause for hosts and guests. Hosts retain mission records in their checkpoints. Regular missions that can advance career progress also pause. Reopen the site in single-player to resume. There is no multiplayer mission synchronization in this build.

In **Esc → Jobs**, use the arrows beside **Offer** to review one pending contract at a time. Each offer shows its briefing, objectives, expected reward, applicable penalties and equipment status. Level objectives preview the current level percentage and red-cell count. Long offers have **Page** arrows for additional details. **Accept** and **Reject** stay at the bottom of the offer.

**Accept** moves the job into the native Jobs list. **Reject** removes the offer while the menu stays open. Finished jobs disappear from the panel. Jobs awaiting submission stay visible until submitted or abandoned. When several jobs have actions available, use the **Active** arrows to select the job to submit or abandon. The top-right tracker shows the number of undecided offers above any tracked jobs and follows the game's HUD and tracker visibility controls.

The cash amount under **Expected reward** is the sum of the contract's Dirt Town task completion payments. A contract with no paying tasks shows `$0`.

Once the game's objectives are done, an accepted contract stays open until you choose **Submit job** in **Esc → Jobs**. This includes terrain that already meets an objective when play resumes and contracts with no paying tasks. Native task payments still credit as each objective finishes. Follow-up missions and job access use the submitted state. This flow requires an active Save Manager session.

To leave an accepted job once any required vehicle is ready, choose **Abandon** beside its title in **Esc → Jobs** and confirm. This closes the job for that save, keeps any payments already received and terrain work already done, and ends the job's pending vehicle delivery, vehicle loan, and parcel access.

Decisions, unlocks, pending offers, and the release countdown are written to the current native save. With Paid Vehicles installed, a job with vehicle requirements enters the draw once the player owns or can afford at least one matching vehicle. The **Accept** button enables when each requirement is covered by an owned or mission-provided vehicle. Equipment checks use Paid Vehicles 0.1.17 or later with vehicle ownership enabled. Locked jobs can be unlocked by a completion reward or a code mod. Multiplayer support is future work.

One eligible job is drawn at a time, with a randomized delay and choice. With a full pool and no active job, expect about three offers in the first five minutes of play. The countdown runs faster while there is no active job and slower while three or more offers are pending. The slowdown takes precedence. Time spent paused or waiting for eligible jobs does not advance the countdown. Run `tests\run-player-views.cmd` after building the mod to check pacing, equipment eligibility, mission visibility, API unlocks, offer details, and save isolation.

Dirt Town defines missions in site data. On public build `5c25db8fe242`, Valley groups tasks through `mission_set` and `task_add` recipe rows. Flower Hill's recipe shows a paid `fill` task with a material, rectangle, and target tonnage. The test yard's TOML parses and uses fields found in those recipes. In-game results are pending. [Game file reference](https://github.com/veilednet/DirtTownModLoader/blob/main/docs/GAME_FILES.md#what-is-where)

The installed Mod Loader SDK has no documented mission activation or registration method. Its Luau API exposes native task progress and completion through `world.jobs()`. `world.complete_job(name)` forces completion without issuing a reward. The test yard exercises normal game evaluation and payment. [Mod Loader Luau API](https://github.com/veilednet/DirtTownModLoader/blob/main/docs/LUAU.md#the-world-table)

## Map editor preview

The code mod in [package/dynamic_missions](package/dynamic_missions) targets public build `8bc760ee0dcf` (Steam build 27535554) with Mod Loader 4.0.6-community.1. Select a mission on an editable local map and expand **Dynamic Missions**, the last section of the native Mission panel. It contains **Contract-style mission**, **Sequential Mission - Prerequisites**, and **Sequential Mission - Rewards**.

With **Dynamic Missions** expanded, enable **10x offer pace (map debug)** at the bottom right of the Mission panel to speed up scheduled offers across the whole map. The checkbox defaults to off, saves with the map, and takes effect when you enter or reload the site. The timer still pauses with the game and follows the usual eligibility and mission unlock rules.

The editor saves equipment requirements and vehicle setups with the map. Players who install Paid Vehicles need a compatible build with its ownership system enabled for those options. Players without the module use native vehicle access. To verify the native bindings against an installed executable before staging a release, run `python tests/native_preflight.py` from this module's directory.

### Create a mission sequence

Leave **Contract-style mission** clear for Mission A so it is available at the start. On Mission B, open **Sequential Mission - Prerequisites** and choose **Add prerequisite → Mission A**. You can make the same link from Mission A through **Sequential Mission - Rewards → Add follow-up → Mission B**. Both controls are available on regular and contract-style missions.

Mission B starts locked. Once the player completes Mission A, Mission B appears directly in **Jobs** if it is regular. If **Contract-style mission** is enabled, Mission B joins the random offer pool and follows the usual equipment and acceptance rules. Add both Mission A and Mission B to Mission C's prerequisites to require both completions. Unlocks and mission completion are saved with the current playthrough. The editor filters out choices that would create a circular sequence.

To have Mission A unlock both Mission B and Mission C, use **Sequential Mission - Rewards → Add follow-up** twice on Mission A. Each follow-up unlocks when all of its own prerequisites are complete.

Select **Goto Mission** on a prerequisite or reward row to open that mission in the Mission Editor.

Existing completion rewards keep their original timing and any-of behavior. Editing a legacy follow-up's prerequisite list switches it to the all-required rules. Use **Start locked (API)** for conditions handled by a separate code mod through the [mission API](package/dynamic_missions/MISSION-API.md#unlock-a-locked-mission).

### Unlock missions with reputation

With **Dynamic Missions** expanded, select **Enable reputation (map)** at the bottom left of the Mission panel. Expand **Mission reputation** to set **Reputation required** and **Reputation earned** for the selected mission. A zero requirement leaves the mission available under its other unlock rules. A mission awards one point by default, with zero available for missions that should give no reputation. Leave at least one mission accessible at zero reputation so a new save can get started.

An ordinary mission awards its reputation on completion. A contract awards it after submission. Each mission awards its points once per save, and the current total appears in **Esc → Jobs**. Reputation, mission prerequisites, and parcel purchase requirements can apply together. A regular mission appears in Jobs after its requirements are met, and a contract joins the random offer pool. Turning reputation off for a map bypasses reputation requirements while preserving any points already recorded in the save.

With reputation enabled, open **Map-Wide Settings** from the bottom of the Mission panel and expand **Reputation penalties** to set separate losses for **Abandoning a job** and **Submitting with violations**. Both start at zero. Pending contract offers show the reward and possible losses, and confirmation dialogs show the applicable loss. A submission with a positive reputation penalty forfeits that mission's reputation reward, even when the financial charge is zero. The score stops at zero and already unlocked missions remain available. Reputation changes are saved with the playthrough.

### Unlock missions by buying a parcel

With Land Ownership installed, select a mission in the editor and open **Dynamic Missions → Parcel purchase unlock** to pick a parcel. Select **None** to remove the requirement. You can select the same parcel on several missions.

A successful purchase, including a zero-price buy, satisfies the parcel requirement for that playthrough. The mission still requires any configured prerequisites and reputation. A regular mission appears in **Jobs**, and a contract-style mission joins the random offer pool. Selling the parcel preserves purchase progress. Starter parcels and ownership grants do not count. For older careers, open a managed checkpoint that recorded the purchase once before returning to earlier terrain.

Without Land Ownership, the editor displays the saved selection in a disabled field with the tooltip `requires optional addon mod: Land Ownership`. Players skip the parcel purchase requirement and still follow the map's other mission unlock rules.

### Automatic parcel access

With Land Ownership 0.1.25 or a compatible build that exposes API v5, create parcels and jobs with the stock editor workflow. Dynamic Missions automatically grants access to parcels that intersect the work area of any active job. Regular jobs count while available and incomplete. Dynamic jobs count from acceptance until completion or abandonment.

Jobs use the union of their spatial objectives, including rotated rectangles, circles, and authored machine locations for Find tasks. A task with no fixed work location adds no parcel access by itself. The same parcel can stay accessible for another active job after the first one completes.

The **Parcels** pause map shows **Access granted** or **Access denied**. Buying a parcel gives access through permanent ownership. Job grants are reconstructed on reload. The existing player setting `enable mission land ownership` controls this integration and defaults to on. Players can play the same jobs without Land Ownership. Legacy manual parcel assignments are ignored.

With Land Ownership 0.1.30 or a compatible build exposing API v6, jobs that grant access to unowned parcels add **Submit job** in **Esc → Jobs** after the native objectives finish. The submission checks settled ground outside the terrain objectives of active jobs. It allows up to 5 cm of change at each cell, plus 1 m³ of remaining cut and 1 m³ of remaining fill per parcel. A patch around 1 m² or larger with changes deeper than 25 cm also needs repair. The last inspection marks repair areas in orange in **Esc → Parcels**. Native tasks still pay as they finish.

With Land Ownership 0.1.31 or later, **Back to repairs** leaves the job open and **Submit and pay** accepts the quoted one-time penalty and completes the job. The penalty is only collected after confirmation and uses the job's inspection allowances. Job-site damage never starts the five-minute fine timer.

With Land Ownership 0.1.33 or later, map authors can open **Map-Wide Settings → Job submission penalty** at the bottom of the Mission panel to set the default base fine, growth rate, and cap. Press Enter or click away to save a field. By default a small violation costs $25, then each additional 4 m³ beyond the first cubic metre over the allowance multiplies the fine by ten, up to $100,000. A zero map cap waives cash fines for missions that use it. These values travel with the map's Dynamic Missions sidecar. An existing map minimum becomes the base fine, and earlier linear rates use the default growth setting.

Expand **Mission cash penalties** to set a mission-specific **Base violation fine ($)**, **Volume for 10× fine (m³)**, and **Maximum penalty ($)**. Leave any of these fields blank to use its map default. A zero base or cap waives that mission's cash fine. Existing mission violation charges become base fines. In **Violation fine preview**, enter a volume over the inspection allowance to see the total fine, average cost per cubic metre, and cost of one more cubic metre. These fields require Land Ownership 0.1.33 or later and the fine applies only when a player submits with job-site violations. **Abandon unfinished job ($)** applies to contract-style missions until their objectives are complete. It starts at zero and works in standalone Dynamic Missions. The Jobs menu discloses the starting fine before acceptance and shows the calculated amount during confirmation.

Land Ownership 0.1.34 distinguishes normal play, sites without parcels, and read-only previews. A normal save with an active parcel inspection keeps the job open if land data is temporarily unavailable. A read-only Test Drive can exercise **Submit job**. Test terrain inspections and payments in a normal local save.

To verify with a fresh save of **Test Level Pad**, try the already-level contract with both $0 and $1,000 authored payments. Accept, resume, then reopen **Jobs** and check that **Submit job** appears. On the parcel outside the pad, settle a visible pile beyond tolerance and submit. Verify the repair warning and orange Parcels marker, then check **Back to repairs** and **Submit and pay** in separate attempts. Save and reload before submitting to check that the button remains and the task payment is credited once.

### Provide a vehicle on acceptance

With **Contract-style mission** enabled, open **Vehicle on acceptance** and turn on **Spawn vehicle** or **Grant entry for this mission** to reveal the vehicle picker. Both start unchecked on missions without a saved setup. Choose a **Vehicle type** or use **All types**, then search by vehicle name or mod item ID. This feature requires Paid Vehicles 0.3.1 or later with vehicle ownership enabled.

- For a delivery, turn on **Spawn vehicle**, choose **Pick location on map**, and click the terrain. The editor shows the chosen ground coordinates as X and Z. Set **Yaw** for the vehicle's heading. Spawned vehicles use the reserved name `dm_<mission ID>`.
- To lend a vehicle that already exists, turn on **Grant entry for this mission** with **Spawn vehicle** unchecked. Enter the placed machine's instance name from the map's TOML, such as `dozer_2`.
- With Paid Vehicles 0.3.3 or later, enable **Restrict access to unowned vehicles** in the map's **Pricing** panel to keep an unowned vehicle locked before and after its mission loan.
- To let the player enter a mission-spawned vehicle without purchasing the model, also turn on **Grant entry for this mission**. The loan can cover matching equipment requirements and applies only to that vehicle. It resumes on reload while the job is active and ends at completion or abandonment. Spawn alone follows the usual Paid Vehicles entry rules.

Choose **Save mission vehicle** to store the setup. With Paid Vehicles installed, the job waits for the configured vehicle action after acceptance and runs it when gameplay resumes. The save records a delivery once. Completed deliveries stay on the map under normal vehicle save rules. If a delivery fails, the job retries automatically on the first gameplay check after five seconds. Choose **Retry** in **Esc → Jobs** to try again when play resumes. Choose **Cancel job** and confirm to end the failed delivery and close the job for this save without a cash or reputation penalty. Once delivery succeeds, normal abandonment rules apply.

Without Paid Vehicles, the job starts with native vehicle access and the save records the delivery or loan as skipped, including jobs that were already waiting for delivery.

With Paid Vehicles 0.3.2 or later, new deliveries include the stock loader and excavator buckets and compatible Workshop vehicles' declared starting attachments. Haulers arrive with their built-in cargo beds.

For an in-game check, use a fresh local save with an unowned model. Accept the offer, resume play, and verify the vehicle and heading at the authored position. Enter it, then save and reload while the mission is active to check that access returns and exactly one vehicle is present. Complete the job and verify that entry follows the player's ownership again.

With **Contract-style mission** enabled, expand **Equipment requirements** to edit vehicle categories and site resources. New contracts start with an empty checklist. Choose **Restore automatic suggestions** to use task-based categories, such as **Dozer** for leveling. Each checked category calls for one matching vehicle. The editor suggests minimum and maximum blade widths from the narrower side of a grading area. For material-handling tasks with a measurable target it suggests hauler bed volume and loader or excavator bucket volume in cubic meters. A range stays automatic until you edit it. Leave either limit blank to keep that end open. Limits must be positive and the minimum must be at most the maximum. The editor keeps the last valid range while you correct an invalid entry.

Automatic limits run from the smallest to the largest measured vehicle inside the task's proposed range. The editor uses known stock measurements and the definitions of vehicles listed at the Forward Station, including loaded Workshop models. Bucket and bed volumes use geometry estimates where available. If no measured vehicle fits, the limits stay blank and the editor flags them for review. Author-entered ranges are saved as entered.

The editor saves author selections and limits, including a deliberately empty checklist. Previously saved ranges retain their original limits, including blanks. Existing exact-model requirements remain under **Review previously selected models** until an author chooses **Replace with suggested categories**. Existing free-text equipment notes are preserved for review. **Restore automatic suggestions** resets category selection, limits, and the editable **Site resources** field.

Open a local map in the native editor, choose the **Mission** tool and select a mission with at least one task. New missions start as contracts. The old global preference no longer changes this default. Only an explicit per-mission opt-out makes a regular job. The following example keeps mission 12 regular in a local map’s `.dynamic-missions.toml` file. The reader also accepts quoted `"yes"` and `"no"` values.

```toml
format = 1

[missions.12]
contract = false
```

The existing `dynamic_mission_ids` list remains supported. Older files can still use automatic equipment suggestions on explicitly configured contracts. Unlisted missions inherit any authored rules for that ID. The per-save checkbox only controls the fallback for unconfigured jobs. It does not change editor defaults.

Each map's offer settings save beside its native site TOML as `<site>.dynamic-missions.toml`. The companion file records native mission IDs and any edited requirement fields. It travels with the map when copied manually. Save the map itself through the normal editor controls to keep the native mission and its tasks. Automatic Workshop inclusion of the companion file still needs verification.

From an x64 Visual Studio developer prompt, run `build.cmd` to build the DLL and `tests\run-editor-roundtrip.cmd` to exercise persistence and default behavior through a simulated editor callback. Pass the directory containing `modloader.h` as the first argument to either script to use a different SDK path. The DLL build and simulated editor test have passed. In-game smoke testing remains open.

1. Open a local test map and select an existing mission. Expand **Dynamic Missions** below the stock sections, then toggle **Contract-style mission**. Check that the stock tracking checkbox remains usable in the **Mission** section.
2. Create two missions. Check that both start as contracts with empty equipment lists. Clear the contract checkbox on only one and reopen the map to verify the choice.
3. Save and reopen the map. Verify the flags after renaming a mission, reordering tasks, and deleting a tagged mission.
4. Restore automatic suggestions and confirm that a level task checks **Dozer** and fills in blade limits. Change the pad size to verify that the suggested limits update. Edit the limits and change the pad size again to verify that the edits hold. Save and reopen the map to verify the selection and limits, then restore the automatic suggestions. Open a mission with existing exact models and verify that it keeps them until the author replaces them.
5. Try an automatic range that falls between two available vehicle sizes. Confirm the editor asks for review and leaves the limits blank.

## Two-job test yard

Install the `mission_test` folder under `<Dirt Town>/mods` with the game closed, then launch and open **Dynamic Missions Test Yard** as a fresh single-player site. The site has a wheel loader and a flat sand field. The two pads have different payments so the balance change and bill entry identify the job that paid. [Mod Loader site installation](https://github.com/veilednet/DirtTownModLoader/blob/main/docs/MAKING_MODS.md#8-sites-maps)

| Job | Centre (X, Z) | Target | Pay | Default tracking |
| --- | --- | --- | --- | --- |
| West pad | (48, 88) | 1 tonne of sand on an 8 × 8 m pad | 100 | On |
| East pad | (80, 88) | 1 tonne of sand on an 8 × 8 m pad | 200 | Off |

With Dynamic Missions enabled, verify that both unconfigured jobs arrive separately and can be accepted without buying equipment. Save and reopen after accepting one and rejecting the other. For the following stock tracking experiment, disable Dynamic Missions first and use a fresh test save.

1. Record the starting balance and which jobs the native sheet lists or tracks. Confirm both start incomplete. Keep East untracked.
2. Scoop sand outside both pads and dump it onto West. Check the native progress, completion entry, and 100 payment to establish that the test works.
3. Put enough sand on East to reach its target while keeping it untracked. Before tracking East, record the balance and any completion entry. If the sheet already lists East, also record its displayed progress.
4. Save and reload before tracking East. Record whether the sand, completion entry, balance, and tracked selection persist.
5. Track East in the job sheet if the UI allows it. Check its progress, completion and payment before moving any more sand. If it needs fresh work, add sand and record when the 200 payment appears. Save and reload again and check for a second payment.

Payment while East is untracked rules out using `tracked` as the gate for paid career contracts. Immediate payment on tracking means existing terrain counts and the offer design needs a policy for prior work. Even if East needs fresh work, check whether players can track an unoffered job from the stock sheet.

## Top-right job tracker

On public build `5c25db8fe242`, the game binds tracker visibility to `player.jobs` and overall HUD visibility to `player.hud`. Static inspection places references to the tracker window label `##job` and the job sheet's tracking hint inside the same UI routine. The integration test should target the native tracked-mission data or isolate the tracker draw within that routine so the job sheet stays available.

The loader exposes native task progress through `world.jobs()` and can draw through the game's ImGui frame. The installed SDK has no dedicated job-tracker override, and the tracker draw and replacement path still need in-game verification. [Mod Loader Luau API](https://github.com/veilednet/DirtTownModLoader/blob/main/docs/LUAU.md#the-world-table) · [Mod Loader code mod UI](https://github.com/veilednet/DirtTownModLoader/blob/main/docs/CODE_MODS.md#on-screen-cards-notes-your-own-windows)

1. With the test yard open, establish how tracking West and East changes the stock HUD.
2. Use the candidate integration to display one Dynamic Missions contract in that tracker. Confirm one panel shows the contract's title, tasks, progress and reward, then switch to another tracked contract and confirm the panel updates.
3. Verify both visibility controls, restore the tracked contract on reload, and check stock tracking with Dynamic Missions disabled.
4. With two undecided offers, including an equipment-locked offer, confirm the tracker reads **2 pending jobs available** even if no job is tracked. After deciding on one offer in the Esc menu, confirm **1 pending job available**. After deciding on the last offer, confirm the line disappears. Verify the tracker count agrees with the pause menu after reload.

## Esc pause menu Jobs section

On public build `5c25db8fe242`, static inspection found the **Jobs** heading and open-job count in the same UI routine as the top-right tracker. Verify where to extend the pause menu's Jobs section so the map, pause controls, and tracker still work. The installed SDK exposes frame drawing. A dedicated integration point for the Jobs section has yet to be verified.

1. Press Esc in the test yard with two pending Dynamic Missions offers and confirm both appear in the Jobs section with objectives, rewards, and equipment requirements.
2. Reject an equipment-locked offer and confirm it leaves the list and reduces the pending count. Accept an eligible offer and confirm it moves to the active job list. Use the tracking control and resume play. Confirm the top-right tracker shows the selected contract and follows native task progress.
3. Reopen the menu and reload the save to check that both decisions persist. Check a regular mission on a mixed map and verify the neighboring map and pause controls with Dynamic Missions enabled.

## Integration target

Keep native terrain objectives and completion logic. Dynamic Missions should use a versioned Paid Vehicles query for usable owned equipment, current prices, compatibility, and balance. A job can enter the offer pool when the player owns or can afford at least one qualifying item. Acceptance requires ownership of a usable, compatible set of equipment that covers every job requirement. Let players accept or reject offers from the Esc pause menu's **Jobs** section. Draw from the pool faster when there is no active job and slower when at least three offers await a decision, with the slowdown taking priority. Persist offers, decisions, and release timing by save and site. See the [player offer rules](../plan.md#offer-visibility-and-acceptance).

If `tracked` only controls display, the next integration test should gate both native job visibility and evaluation. If the only available gate is at site load, select contracts when entering the site and restore existing offers from the save. Live activation during a visit remains unverified.
