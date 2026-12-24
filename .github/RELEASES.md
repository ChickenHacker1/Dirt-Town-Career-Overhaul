# Updating public releases

1. Check the actual **Main files** on Nexus. The page header can lag behind. Match the uploaded ZIP's SHA-256 to the local release ZIP and check the version in its `mod.toml`.
2. Update the mod ID, version and SHA-256 in [nexus.json](nexus.json) on `main`. A new Nexus upload alone does not trigger GitHub Actions.
3. For modules with GitHub releases, publish the matching source from the verified release commit when authorized. The sync uses the latest full release and warns when the versions differ. Keep the previous released source until the matching source is available.
4. For modules without a full GitHub release, stage verified Nexus source under `modules/<folder>/`. Keep binaries and ZIPs out of Git. Run `git write-tree`, then `git rev-parse <tree>:modules/<folder>` and record that directory ID in the entry's `tree` field. Editor Vehicles follows this rule until its [first full GitHub release](https://github.com/ChickenHacker1/Dirt-Town-Editor-Vehicles/releases). Its repository's `main` branch feeds Career Overhaul `development` independently.
5. Check the [sync run](https://github.com/ChickenHacker1/Dirt-Town-Career-Overhaul/actions/workflows/sync-modules.yml) and [module index](../modules/) after pushing. Keep work in progress and merge changes on `development`.
