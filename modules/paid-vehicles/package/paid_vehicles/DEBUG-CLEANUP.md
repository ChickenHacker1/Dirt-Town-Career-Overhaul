# Debug: Despawn all equipment

In single-player or as the multiplayer host, step out of your vehicle and open the Mod Loader’s **F10 Spawner**. Under the equipment list, select **Paid Vehicles: Debug despawn all equipment**. The button is available on the Machines, Attachments, and Trailers tabs. Guests cannot run cleanup.

The confirmation shows how many placed items the action will attempt to remove. Choose **Despawn equipment** to run cleanup on the next simulation update. Choose **Cancel** or **Esc** to close the confirmation. If the roster changes, open a fresh confirmation.

Cleanup covers all players' vehicles, trailers, loose and fitted attachments, and unowned equipment. The Forward Station, player characters and the site's ore load-out stay in place. This protects the assigned Track Feeder, each ore truck and its Tipper body. Personal copies of those models are included in cleanup.

The host can clear parked vehicles even when a guest's PC is still simulating them. Have all drivers and passengers step out first. Occupied vehicles and unsafe connections can prevent removal. If a vehicle remains, check the Paid Vehicles log under `mods/logs` for the reason, then run cleanup again when it is safe.

The result shows how many items were removed. Cleanup preserves terrain, ownership and balance. If cleanup removes a vehicle before the Forward Station processes its sale, the owner can dispatch it again and receives no payout. A later game save can keep the removals.
