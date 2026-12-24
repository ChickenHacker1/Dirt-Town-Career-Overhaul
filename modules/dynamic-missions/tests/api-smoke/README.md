# Dynamic Missions API smoke test

This separate code mod calls the public Dynamic Missions API in a running game. It matches the four authored missions in the disposable test yard before changing any offers.

From an x64 Visual Studio Developer Command Prompt in this directory, set the SDK path and build the DLL.

```bat
set "SMOKE_SDK=C:\path\to\Dirt Town\mods\mod_loader\sdk"
cl /nologo /std:c++17 /EHsc /W4 /O2 /MT /utf-8 /I"%SMOKE_SDK%" /LD smoke.cpp /link /OUT:dt_mission_api_smoke.dll
```

1. With the game closed, put the DLL and `mod.toml` in the game's `mods/dt_mission_api_smoke` folder.
2. Copy `dt_mission_api_smoke.toml` and `dt_mission_api_smoke.dynamic-missions.toml` from `site` into `%APPDATA%/Dirt Town/<profile>/sites/dt_mission_api_smoke`.
3. Launch Dirt Town and start a fresh save on **Dynamic Missions API Test Yard**. Leave the game unpaused until the HUD shows two pending offers.
4. Set `run API smoke test = on` in the game's `mod_configs/dt_mission_api_smoke.ini`. The mod resets the setting to `off` and logs each check in `mods/modloader.log`. If you opened Jobs before starting the test, resume play so the native flat-pad objective can complete.
5. Leave the site to save, restart the game, and continue the same save. The mod checks that the completed, rejected, unlocked pending, and locked states were restored.

The ground already meets the flat-pad objective. This fixture checks the native completion state returned by the API. The live run did not observe a reward payment.

## Actual payout

Copy `dt_mission_payout_smoke.toml` and `dt_mission_payout_smoke.dynamic-missions.toml` from `site` into `%APPDATA%/Dirt Town/<profile>/sites/dt_mission_payout_smoke`. Start a fresh save on **Dynamic Missions Payout Test Yard**, wait for two pending offers, and turn on `run API smoke test`. Once the test is armed, get into the dozer to earn the $100 payout.

Leave the site, quit Dirt Town, relaunch it, and continue the same save. The test mod logs the API payout before completion ($0), immediately after completion ($100), and after restart ($100) in `mods/modloader.log`.
