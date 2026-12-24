# Dirt Town Career Overhaul

[Browse the release source and Nexus downloads](modules/) for Cash Control, Paid Vehicles, New Save Settings and Editor Vehicles.

For installation, use **Main files** on [ChickenHacker’s Nexus Mods profile](https://www.nexusmods.com/profile/ChickenHacker/mods). The module index lists source and download versions separately because a Nexus upload can precede a matching GitHub source release.

The [development branch](https://github.com/ChickenHacker1/Dirt-Town-Career-Overhaul/tree/development) contains work in progress, including the Dirt Town Industrial merge. Its [module index](https://github.com/ChickenHacker1/Dirt-Town-Career-Overhaul/tree/development/Career%20Overhaul/modules) links to the individual repositories.

## Updating releases

The [hourly workflow](https://github.com/ChickenHacker1/Dirt-Town-Career-Overhaul/actions/workflows/sync-modules.yml) tracks the most recently published full GitHub releases by publication date. It skips drafts and prereleases, checks each tag against its manifest, and keeps development commits off this branch.

For each new public version, follow the [release checklist](.github/RELEASES.md). Nexus versions and ZIP hashes are recorded after verification. The workflow flags differences between these records and the source versions.
