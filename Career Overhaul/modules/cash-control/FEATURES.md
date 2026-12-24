# Cash Control 0.3.6 features and test checklist

| Feature | How to test |
| --- | --- |
| **New save on an unconfigured map** | Choose **New** in the Site Register. Confirm isolation starts off and the amount shows zero. Enable isolation, enter 1,500, and start. Check the new balance. |
| **Map defaults and player overrides** | Use the map editor to enable Cash Control and set starting cash to 1,500. Choose **New** and confirm both settings are prefilled. Enter a different amount and check the starting balance. Start another save with isolation off and check the global balance. |
| **Cancel and validation** | Open the cash settings, enter a negative amount, and check that **Start New Save** is disabled. Use **Cancel**, the close button, or Esc to return to the register. Reopen the settings and confirm the authored values appear again. |
| **Shared settings panel** | Install Cash Control and Save Manager. Check that **New** shows the cash controls. Add another participating mod and check that both sections share the dialog and that each section must pass validation before the shared Start button becomes available. |
| **Independent saves and persistence** | Create two isolated saves on the same site with different starting cash. Earn or spend cash in the first save and leave normally. Continue both saves from the register and check their respective balances. Update the map's defaults and check that both saves still use their chosen accounts. |
| **Older saves** | Continue a save from 0.1.27 on an opted-in map and check its existing map wallet. Continue an older save on an unconfigured map and check the global profile balance. |
| **Multiplayer accounts** | Host a copy of an isolated save, join with a different profile and purchase a vehicle from each account. Verify separate balances, then reopen the host save offline. |
| **Paid Vehicles integration** | Buy and sell a vehicle from the Forward Station Shop on an isolated save. Check both transactions against that save's balance. Open the map editor and check that **Cash Control** and **Pricing** each appear once and open their own panels. |
| **Steam Workshop map defaults** | Save cash settings in the map editor and confirm `# cash-control:` comments are present in the map's `.toml`. Publish the map and subscribe on another installation with Cash Control. Check that the authored values appear in the New Save dialog and can be adjusted. |
| **Legacy map configuration** | Open a local map with a `<map>.cash-control.toml` companion. Check that its values prefill a new save. Save the settings in the map editor and confirm that the native `.toml` includes them for the next Workshop update. |

Automated tests cover Workshop-style cached map files. A live Workshop publish and subscription round trip is a manual test.
