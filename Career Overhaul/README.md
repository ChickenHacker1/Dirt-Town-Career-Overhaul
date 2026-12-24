# Dirt Town Career Overhaul

Browse the source for Cash Control, Paid Vehicles, Dynamic Missions, Save Manager, Land Ownership and Editor Vehicles in one place.
The [module index](modules/) lists the exact source commits on this branch.

| Branch | What it contains |
| --- | --- |
| [main](https://github.com/ChickenHacker1/Dirt-Town-Career-Overhaul/tree/main/modules) | Published source snapshots and the last verified Nexus download versions. |
| [development](../) | The latest commits on the individual repositories' `main` branches, alongside the [merge workspace](../merged/). |

## Module repositories

The sync tracks full GitHub releases on `main`. Editor Vehicles keeps its verified Nexus source there until its first full GitHub release. For Nexus uploads, follow the [release checklist](https://github.com/ChickenHacker1/Dirt-Town-Career-Overhaul/blob/main/.github/RELEASES.md).

| Source | Releases |
| --- | --- |
| [Cash Control](https://github.com/ChickenHacker1/Dirt-Town-Cash-Control) | [Cash Control releases](https://github.com/ChickenHacker1/Dirt-Town-Cash-Control/releases) |
| [Paid Vehicles](https://github.com/ChickenHacker1/Dirt-Town-Paid-Vehicles) | [Paid Vehicles releases](https://github.com/ChickenHacker1/Dirt-Town-Paid-Vehicles/releases) |
| [Dynamic Missions](https://github.com/ChickenHacker1/Dirt-Town-Dynamic-Missions) | [Dynamic Missions releases](https://github.com/ChickenHacker1/Dirt-Town-Dynamic-Missions/releases) |
| [Save Manager](https://github.com/ChickenHacker1/Dirt-Town-Save-Manager) | [Save Manager releases](https://github.com/ChickenHacker1/Dirt-Town-Save-Manager/releases) |
| [Land Ownership](https://github.com/ChickenHacker1/Dirt-Town-Land-Ownership) | [Land Ownership releases](https://github.com/ChickenHacker1/Dirt-Town-Land-Ownership/releases) |
| [Editor Vehicles](https://github.com/ChickenHacker1/Dirt-Town-Editor-Vehicles) | [Editor Vehicles releases](https://github.com/ChickenHacker1/Dirt-Town-Editor-Vehicles/releases) |

## How updates work

Make module changes in the individual repositories. The [sync workflow](https://github.com/ChickenHacker1/Dirt-Town-Career-Overhaul/actions/workflows/sync-modules.yml)
checks for updates hourly and replaces the contents of `modules/` with exact Git snapshots.
It never pushes back to the module repositories. Snapshots preserve any license files in the source repositories.
Avoid editing generated files or merging `development` into `main`.

To refresh both branches immediately, select **Run workflow** on `main`.
To add another public module, extend `MODULES` in [the sync script](https://github.com/ChickenHacker1/Dirt-Town-Career-Overhaul/blob/main/.github/scripts/sync.py) on `main`.
Changes to the script or workflow on `main` also trigger a refresh.
