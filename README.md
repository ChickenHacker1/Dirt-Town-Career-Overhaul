# Career Overhaul and Dirt Town Industrial

The two projects stay separate while we combine selected features in [merged](merged/).

| Folder | What belongs here |
| --- | --- |
| [Career Overhaul](Career%20Overhaul/) | The [five module snapshots](Career%20Overhaul/modules/) from their individual repositories. |
| [Dirt Town Industrial](Dirt%20Town%20Industrial/) | Space for the original Industrial source. The import is pending. |
| [merged](merged/) | Shared implementation and integration tests as the projects come together. |

Make changes to the original Career Overhaul modules in their individual repositories.
The [hourly sync](https://github.com/ChickenHacker1/Dirt-Town-Career-Overhaul/actions/workflows/sync-modules.yml)
replaces only `Career Overhaul/modules/` on this branch. It leaves the Industrial and merged folders alone.

The [main branch](https://github.com/ChickenHacker1/Dirt-Town-Career-Overhaul/tree/main) continues to track published Career Overhaul releases.
