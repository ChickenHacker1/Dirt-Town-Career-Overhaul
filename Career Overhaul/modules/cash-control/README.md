# Cash Control 0.3.6

This release candidate requires Save Manager 0.1.6 for gameplay. It targets Windows x64 and Dirt Town 0.2.0 Steam build 27535554 (`8bc760ee0dcf`). Use Mod Loader 4.1.1 or later. The build uses the 4.1.2 SDK.

Hosts keep the account selected for their save. Guests spend their own native profile credits. Two-client verification remains pending.

## Install or update

1. Close the game. Back up the complete profile and use a separate test installation with a disposable profile copy. See [migration and recovery](../save-manager/MIGRATION.md).
2. Put `Save-Manager-0.1.13.zip`, `Cash-Control-0.3.6.zip`, `Paid-Vehicles-0.4.18.zip`, `Land-Ownership-0.1.41.zip` and `Dynamic-Missions-0.1.77.zip` in the test mods folder. Leave them zipped. Keep older builds and the standalone New Save Settings and Linked Saves runtimes disabled.
3. Disable DLL hot reload. Restart and check for provider conflicts before opening a site.

[Changelog](CHANGELOG.md) · [Features and test checklist](FEATURES.md)

## Start a new save

Choose **New** or **Host New** in the Site Register, check **Isolate this save's cash account** to give the new save its own wallet, then enter **Starting Cash**. Leave isolation off to use the current global profile balance. Select **Start New Save** or **Host New Save** to confirm.

Compatible mods can add their settings to the same panel. When several mods add settings for the selected site, each gets a labeled section above the cancel and confirmation buttons.

The dialog starts with the map author's settings. Sites without a Cash Control configuration default to the global account and a starting amount of zero. Your changes apply to this save. **Continue** restores its account choice and current balance. Each new isolated save starts its own wallet, including new saves on the same site. Checkpoints created during the same playthrough share that wallet. Older saves resume using the map's Cash Control configuration and any existing map wallet.

## Set defaults for a map

1. Open a saved local map in the map editor. Save a new map once to make the **Cash Control** toolbar button available.
2. Open **Cash Control** and check **Enable Cash Control for this map**.
3. Set **Starting cash** and click **Save cash settings**. These values fill in the new-save dialog. Players can change them before starting.

Mission payouts, Shop orders, and other native transactions use the active account. Save Manager stores each managed balance separately from terrain. Native profile writes retain global credits and classes. Legacy wallet tables and recovery files are import sources. A missing managed balance blocks saving. Restore the complete matching backup if a wallet cannot be opened.

## Publish a map on Steam Workshop

Click **Save cash settings** in the map editor before publishing the map or updating its Workshop item. Cash Control writes its settings as `# cash-control:` comments at the top of the native `<map>.toml` file. Subscribed maps use those settings from Dirt Town's Workshop cache. Players install Cash Control and subscribe to each map through the usual Workshop flow.

The editor writes a header like this for an opted-in map.

```toml
# cash-control: version = 1
# cash-control: enabled = true
# cash-control: starting_cash = 1500.00
```

For maps authored with older releases, open the map's Cash Control panel and save once to copy its settings from `<map>.cash-control.toml` into the map file. Embedded settings take precedence over the older companion.

## Paid Vehicles compatibility

Paid Vehicles purchases and sales use the active account. Save Manager commits the managed balance with each vehicle trade or contract task receipt. Reopening an older checkpoint keeps the latest balance and does not repeat a paid task. Global and guest credits still depend on native profile saves.

The exported `CCGetCashApi(1)` returns the table declared in `cash_control_api.h`. On the gameplay thread, `balance_slot` returns `CC_CASH_ACTIVE` and the game's live balance address when the site wallet is available. Use the address only within the current callback. `CC_CASH_UNMANAGED` allows a caller to use native behavior. `CC_CASH_UNAVAILABLE` means the requested wallet could not be used for a transaction.

## Build and test

Use an x64 Visual Studio Developer Command Prompt and the Mod Loader 4.1.2 SDK folder containing `modloader.h`. The build writes `package\cash_control\cash_control.dll`. The provider uses the public header in `../save-manager`. The tests also use its persistence core and `../../shared-gui`.

```bat
build.cmd "C:\path\to\mod_loader\sdk"
tests\run.cmd "C:\path\to\mod_loader\sdk" "C:\path\to\Dirt Town\dirttown.exe"
```

Run `tests\run-land.cmd` from Save Manager after building the four gameplay modules and running its own tests. The test command also requires Python. It checks native bindings, the New Save dialog, editor controls, and wallet persistence. [Project license](LICENSE)
