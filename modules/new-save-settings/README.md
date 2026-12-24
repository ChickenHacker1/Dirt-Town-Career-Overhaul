# New Save Settings 0.2.9

[Nexus Mods files](https://www.nexusmods.com/dirttown/mods/501?tab=files) · [Changelog](CHANGELOG.md)

This standalone panel lets compatible mods offer settings when starting or hosting a new save. It belongs to the legacy mod set. Save Manager supplies the panel for the development builds.

## Build

From this folder in an x64 Visual Studio developer prompt, pass the loader SDK and the ImGui sources from Paid Vehicles.

```bat
build.cmd "E:\SteamLibrary\steamapps\common\Dirt Town\mods\mod_loader\sdk" "..\paid-vehicles\vendor\imgui"
```

The build writes `package/new_save_settings/dirt_town_shared_gui.dll`. The original filename is required by this version of the loader.
