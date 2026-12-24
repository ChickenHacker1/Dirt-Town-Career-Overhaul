# Dirt Town Career Overhaul

Browse the source for Cash Control, Paid Vehicles and Dynamic Missions in one place.
The [module index](modules/) lists the exact source commits on this branch.

| Branch | What it contains |
| --- | --- |
| [main](https://github.com/ChickenHacker1/Dirt-Town-Career-Overhaul/tree/main/modules) | Source at each module's most recently published full GitHub release, by publication date. Drafts and prereleases are excluded. |
| [development](https://github.com/ChickenHacker1/Dirt-Town-Career-Overhaul/tree/development/modules) | The latest commits on the individual repositories' `main` branches, including changes awaiting release. |

For installable packages, see the releases for [Cash Control](https://github.com/ChickenHacker1/Dirt-Town-Cash-Control/releases), [Paid Vehicles](https://github.com/ChickenHacker1/Dirt-Town-Paid-Vehicles/releases) and [Dynamic Missions](https://github.com/ChickenHacker1/Dirt-Town-Dynamic-Missions/releases).
A module joins `main` automatically once it has a full release.

## How updates work

Make module changes in the individual repositories. The [sync workflow](https://github.com/ChickenHacker1/Dirt-Town-Career-Overhaul/actions/workflows/sync-modules.yml)
checks for updates hourly and replaces the contents of `modules/` with exact Git snapshots.
It never pushes back to the module repositories. Each snapshot includes its original license.
Avoid editing generated files or merging `development` into `main`.

To refresh both branches immediately, select **Run workflow** on `main`.
To add another public module, extend `MODULES` in [the sync script](.github/scripts/sync.py) on `main`.
Changes to the script or workflow on `main` also trigger a refresh.
