# New Save Settings 0.2.9

New Save Settings lets compatible mods register sections in a single panel when a player starts a new save. This directory contains the source for the standalone mod. The runtime supports Dirt Town 0.2.0 Steam build 27535554 (`8bc760ee0dcf`) with the separate local 4.0.6 loader. The last published release was 0.1.2. Builds 0.2.1 through 0.2.9 are staging builds. The provider API is unchanged. [Changelog](CHANGELOG.md)

Use **New** for a single-player save or **Host New** for a new multiplayer save. Review the selected map's settings and choose **Start New Save** or **Host New Save**. **Host** on an existing save and **Continue** use the saved configuration. Canceling discards the changes.

The host can set starting cash, wallet and fleet isolation, starter equipment, price weights and resale percentage with Cash Control and Paid Vehicles. Linked Saves groups remain single-player only. Guests keep their own profiles. Paid Vehicles 0.4.13 does not synchronize the host's price overrides to guests.

Build from an x64 Visual Studio developer shell. Pass the path to the Mod Loader SDK if it differs from the default in the script.

```bat
shared-gui\build.cmd "E:\SteamLibrary\steamapps\common\Dirt Town\mods\mod_loader\sdk"
```

The build uses the repository's pinned ImGui sources and writes the DLL to `shared-gui/package/new_save_settings`. ZIP the `new_save_settings` folder with its manifest and ImGui license as `New-Save-Settings-0.2.9.zip`. Include [CHANGELOG.md](CHANGELOG.md) as `new_save_settings/docs/CHANGELOG.md` in the archive. Keep the filename `dirt_town_shared_gui.dll` because the local compatibility loader checks it.

Close the game and move any older copy, including Dirt Town Shared GUI, out of `mods` before installing the new ZIP.

[Provider API](new_save_api.h) · [ImGui license](package/new_save_settings/IMGUI-LICENSE.txt)
