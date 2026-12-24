# Dirt Town Career Overhaul

Browse the source for Cash Control, Paid Vehicles, Dynamic Missions, Save Manager and Land Ownership in one place.
The [module index](modules/) lists the exact source commits on this branch.

| Branch | What it contains |
| --- | --- |
| [main](https://github.com/ChickenHacker1/Dirt-Town-Career-Overhaul/tree/main/modules) | Source at each module's most recently published full GitHub release, by publication date. Drafts and prereleases are excluded. |
| [development](https://github.com/ChickenHacker1/Dirt-Town-Career-Overhaul/tree/development) | [Current module sources](https://github.com/ChickenHacker1/Dirt-Town-Career-Overhaul/tree/development/Career%20Overhaul/modules) and the workspace for merging with Dirt Town Industrial. |

## Module repositories

Each module joins `main` automatically after its first full release. Check the individual release pages for installable packages.

| Source | Releases |
| --- | --- |
| [Cash Control](https://github.com/ChickenHacker1/Dirt-Town-Cash-Control) | [Cash Control releases](https://github.com/ChickenHacker1/Dirt-Town-Cash-Control/releases) |
| [Paid Vehicles](https://github.com/ChickenHacker1/Dirt-Town-Paid-Vehicles) | [Paid Vehicles releases](https://github.com/ChickenHacker1/Dirt-Town-Paid-Vehicles/releases) |
| [Dynamic Missions](https://github.com/ChickenHacker1/Dirt-Town-Dynamic-Missions) | [Dynamic Missions releases](https://github.com/ChickenHacker1/Dirt-Town-Dynamic-Missions/releases) |
| [Save Manager](https://github.com/ChickenHacker1/Dirt-Town-Save-Manager) | [Save Manager releases](https://github.com/ChickenHacker1/Dirt-Town-Save-Manager/releases) |
| [Land Ownership](https://github.com/ChickenHacker1/Dirt-Town-Land-Ownership) | [Land Ownership releases](https://github.com/ChickenHacker1/Dirt-Town-Land-Ownership/releases) |

## How updates work

Make module changes in the individual repositories. The [sync workflow](https://github.com/ChickenHacker1/Dirt-Town-Career-Overhaul/actions/workflows/sync-modules.yml)
checks for updates hourly and replaces the contents of `modules/` with exact Git snapshots.
It never pushes back to the module repositories. Snapshots preserve any license files in the source repositories.
Avoid editing generated files or merging `development` into `main`.

To refresh both branches immediately, select **Run workflow** on `main`.
To add another public module, extend `MODULES` in [the sync script](.github/scripts/sync.py) on `main`.
Changes to the script or workflow on `main` also trigger a refresh.
