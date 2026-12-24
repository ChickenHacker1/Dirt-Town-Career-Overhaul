# Cash Control

Cash Control lets single-player saves use either the global profile balance or their own cash account.

## Install or update

Cash Control 0.2.10 supports Windows x64, Dirt Town 0.2.0 Steam build 27366926 (`25c710534b58`), and Dirt Town Mod Loader 4.0.1. Close Dirt Town, remove any older Cash Control ZIP or unpacked copy from `mods`, then place `Cash-Control-0.2.10.zip` in that folder and leave it zipped. [Dirt Town Mod Loader 4.0.1](https://github.com/veilednet/DirtTownModLoader/releases/tag/v4.0.1)

[Changelog](CHANGELOG.md) · [Features and test checklist](FEATURES.md)

## Start a new save

Install **Dirt Town Shared GUI** alongside Cash Control to enable **New Save Settings**. Keep one copy of the Shared GUI ZIP in the game's `mods` folder, even if several mods use it. [Download Dirt Town Shared GUI 0.1.3](https://github.com/ChickenHacker1/Dirt-Town-Paid-Vehicles/releases/download/v0.3.13/Dirt-Town-Shared-GUI-0.1.3.zip)

Choose **New** in the Site Register, check **Isolate this save's cash account** to give the new save its own wallet, then enter **Starting Cash**. Leave isolation off to use the current global profile balance. Select **Start New Save** to confirm.

Compatible mods can add their settings to the same panel. When several mods add settings for the selected site, each gets a labeled section above the shared **Cancel** and **Start New Save** buttons.

The dialog starts with the map author's settings. Sites without a Cash Control configuration default to the global account and a starting amount of zero. Your changes apply to this save. **Continue** restores its account choice and current balance. Each new isolated save starts its own wallet, including new saves on the same site. Checkpoints created during the same playthrough share that wallet. Older saves resume using the map's Cash Control configuration and any existing map wallet.

## Set defaults for a map

1. Open a saved local map in the map editor. Save a new map once to make the **Cash Control** toolbar button available.
2. Open **Cash Control** and check **Enable Cash Control for this map**.
3. Set **Starting cash** and click **Save cash settings**. These values fill in the new-save dialog. Players can change them before starting.

Mission payouts, Shop orders, and other native transactions use the active account. Dirt Town saves wallet balances with its normal player profile writes.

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

Both modules can run on their own. With both installed, Paid Vehicles purchases and sales use the active cash account.

The exported `CCGetCashApi(1)` returns the table declared in `cash_control_api.h`. On the gameplay thread, `balance_slot` returns `CC_CASH_ACTIVE` and the game's live balance address when the site wallet is available. Use the address only within the current callback. `CC_CASH_UNMANAGED` allows a caller to use native behavior. `CC_CASH_UNAVAILABLE` means the requested wallet could not be used for a transaction.

## Build and test

Use an x64 Visual Studio Developer Command Prompt and the Mod Loader 4.0.1 SDK folder containing `modloader.h`. The shared GUI headers, Dear ImGui, and toml++ are included in the checkout. The build writes `package\cash_control\cash_control.dll`.

```bat
build.cmd "C:\path\to\mod_loader\sdk"
tests\run.cmd "C:\path\to\mod_loader\sdk" "C:\path\to\Dirt Town\dirttown.exe"
```

The test command also requires Python. It checks native bindings, the New Save dialog, editor controls, and wallet persistence. [Project license](LICENSE)
