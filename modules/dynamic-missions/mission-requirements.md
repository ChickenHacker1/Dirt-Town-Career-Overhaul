# Dynamic mission requirements

Give map authors an **Automatic** default with an **Edit requirements** option in the native Mission panel. The editor previews its suggestions alongside the tasks, then lets the author add, change, or remove requirements. Use **Review needed** for tasks whose equipment depends on the map or on how the author intends the player to do the work. The author can specify a loadout or explicitly confirm that the site provides everything needed.

Keep the game's task conditions intact. A named machine, target material, or track belongs to the native objective. The mod's requirements describe the equipment the player needs to bring. For example, a rescue can target a specific excavator placed in the swamp while the player supplies a winch or a machine capable of reaching and driving it out. The target excavator serves as a site prerequisite.

## What the game measures

These are native task types in public build `5c25db8fe242`, read from the installed editor help and checked against the shipped Flower Hill and Valley site data where examples exist. The right column describes the proposed Dynamic Missions policy. The shipped maps illustrate several alternatives, including quarry work, the excavator rescue, and a beach that combines a clearing task with a cover task. [Dirt Town mission examples](https://wikily.gg/dirt-town/missions/) · [Developer notes on Sand Beach and Up The Hill](https://store.steampowered.com/news/app/5275590/view/715672383014306396)

| Native task | What counts in Dirt Town | Proposed equipment requirement |
| --- | --- | --- |
| `level` | A target share of an area meets the height and tolerance. A task may also check for a particular material and thickness. | Suggest grading capability. Review material supply and handling when the task names a material. |
| `reach` | The specified machine stops within the goal radius. | Use the native machine constraint. Check if the map supplies the machine or the player needs to bring it. |
| `fill` | A specified mass of material is present in the target area. | Suggest collecting or loading and placing the material. Ask about the source and haul route before requiring a hauler. |
| `jump` | The specified machine jumps from dry ground over water and lands on dry ground. | Use the native machine constraint. The author can indicate whether the map supplies it or a ramp is part of the work. |
| `find` | A player gets into the specified machine's seat. | Check that the target exists on the site. No player-owned vehicle requirement by default. |
| `rock` | The required number of rocks placed by the map, of at least the specified size, rest inside the target area at the same time. | Review needed. The author can allow suitable lifting, dragging, or hauling equipment and account for rock size and route. |
| `clear` | Remove trees and felled wood, apart from protected objects. The task can also require removing stones or stripping specified soil. | Suggest the capabilities implied by the chosen options. The author confirms how trees, wood, rocks and soil should be handled. |
| `stones` | No rocks of the qualifying size remain in the area. | Review needed. The same objective can be achievable with different equipment depending on the stones and where they can go. |
| `strip` | A target share of the area retains at most the allowed thickness of the specified material. Material buried under fill still counts. | Suggest shallow excavation or scraping. Add spoil hauling when the site calls for it. |
| `island` | Water of sufficient depth surrounds the dry ground at a specified centre and radius. | Review needed. The map determines whether earthmoving, rerouting water, or site facilities are necessary. |
| `sold` | Sell the target tonnage of a particular material at a selling point. | Review needed. A stockpile may only need loading and transport. A deposit may also require extraction or processing. |
| `crush` | Process the target tonnage through a crusher's jaw. The task can filter the material. | Require access to a crusher and a way to feed it. The author can designate a site-supplied crusher. |
| `blast` | Count detonations that break the specified material. | Treat the game's blasting tools as prerequisites. The author can add equipment the site work specifically calls for. |
| `track` | Build a closed circuit of track flags of at least the target length. Tracks reserved by a laps task do not count. | Track flags are a tool prerequisite. No player-owned machine requirement by default. |
| `laps` | Finish the target number of laps on the requested track or on an eligible unassigned track. | Check course availability and length. Let the author specify any required vehicle or class. |
| `drop` | A machine falls the target distance in one flight. The task can name a machine or allow any. | Use the native machine constraint if set. Leave any specific vehicle choice with the author when the task permits any machine. |
| `todo` | Placeholder that remains incomplete. | Keep out of dynamic offers until the author replaces it with a playable objective. |
| `pile` | Build a pile above the original ground in height stages, with progress weighted by material purity. | Suggest loading and placing. Review where the material comes from and whether hauling is necessary. |
| `blown` | A target share of a material that originally stood above the specified elevation is gone. | Suggest access to the game's blasting tools if blasting is the intended route. The author can also require extraction or cleanup equipment. |
| `gap` | The specified machine flies across the marked strip and lands on its wheels. | Use the native machine constraint. The author can add ramp-building equipment if the site calls for it. |
| `drain` | Dry out the target share of cells that originally held water above the specified depth. | Review needed. Site layout determines whether the job calls for excavation, a drainage route, or site-supplied drainage infrastructure. |
| `rescue` | Get the specified machine outside the marked rectangle. | Check that the target exists on the site. Let the author specify compatible recovery options, such as a suitable tow or winch, if needed. |
| `cover` | Cover a target share of the area with the specified material at the required depth and purity. | Suggest material placement and spreading. Review supply, haul distance and the total volume. |
| `scrub` | A target share of the area becomes free of vegetation. | Review needed. The site and vegetation determine which clearing equipment is sufficient. |

## Editor and player checks

- Estimate blade widths from the shortest side of the narrowest level, strip, or cover footprint. The minimum targets roughly five passes and caps at four meters. The maximum uses 60% of the short side to leave room to maneuver. These are editable planning estimates. A fuller cut-and-fill estimate would also need the starting terrain and target elevation.
- Estimate material-handling volumes from the coverage area, target thickness and share, or from the declared tonnage for fill, sales and crushing using a planning density of 1.6 tonnes per cubic meter. Use the largest measurable target so overlapping objectives do not double-count material. Size haulers for roughly two to eight loads, loaders for six to thirty scoops, and excavators for eight to forty scoops. Leave limits open when the task lacks the necessary measurements.
- Constrain automatic bounds to the measured vehicles inside the proposed task range. Use the Forward Station catalog to confirm that a stock or Workshop model is loaded. If there is no confirmed match, leave the limits blank and ask the author to review. Preserve manually entered limits.
- Combine suggested vehicle categories across the job's tasks. Authors can select categories and set optional size ranges. Start with hauler bed volume, blade width for dozers, and bucket volume for loaders when the fitted bucket can be identified. Exact-model requirements already saved by an author stay in effect until they choose to switch to category requirements.
- Record site-provided resources and required player-owned equipment in the editor. Keep jobs that need review out of the offer pool until the author resolves them. Jobs with an explicitly empty player-owned equipment list can enter the pool once their site prerequisites are available.
- Once a job qualifies for the pool, apply the planned release pace. A job with vehicle requirements can qualify through one owned or affordable matching vehicle. For acceptance, require one owned vehicle that matches the category and size limits of each checked row. Apply an existing exact-model requirement by catalog ID.

## First implementation

Start with `a_site`'s **Level House Foundation**. Its `level` task has an approximately 60 m² footprint, a 0.15 m tolerance, a 95% target share, and no material requirement in its authored task. The editor suggests **Dozer** and estimates blade widths from the pad. An author can change the category, specify limits for the site, or clear the checklist when the site supplies everything. Compare a fill job with nearby borrow material and a fill job whose source needs a separate haul leg. Both can get suggested capacities from the fill target. The author decides whether the site needs a hauler.

The current Paid Vehicles API can answer ownership for a known item ID. Capability-based matching and affordability also need a catalog query for available vehicles and attachments, current prices, and compatibility. The editor can preview and save requirements before those player checks are connected. [Paid Vehicles ownership API](../paid-vehicles/package/paid_vehicles/OWNERSHIP-API.md)
