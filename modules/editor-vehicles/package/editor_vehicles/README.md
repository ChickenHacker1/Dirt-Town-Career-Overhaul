# Editor Vehicles 0.1.9

Editor Vehicles adds a searchable **Modded vehicles** list to Dirt Town's **Spawn** tool.

1. Put `Editor-Vehicles-0.1.9.zip` in the game's `mods` folder. This build supports Dirt Town 0.2.0, Steam build 27535554 (`8bc760ee0dcf`), with Dirt Town Mod Loader 4.0.6-community.1.
2. Open a site in the map editor. Select **Spawn** and expand **Modded vehicles**.
3. Select a vehicle, then left-click the terrain to place one copy facing the camera's direction. Use **Cancel placement**, press **Esc**, or switch tools to cancel. Select a vehicle again to place another copy.
4. Save the site with the editor's **Save** button. Keep Editor Vehicles and the vehicle mods installed when reopening or playing the site. List them as dependencies when sharing the map.

The picker uses vehicle entries from Dirt Town's equipment catalog. Vanilla vehicles and attachments are still available in the stock selectors. Native editor history tracks each placement. Paid Vehicles and New Save Settings are optional. The shared editor widgets are compiled into this module.

The static editor preview uses the installed vehicle's mesh, model axes, and configured paint colors. These also apply when you reopen a site with existing placements from 0.1.3 or later. Discard failed placements recorded by 0.1.1 or 0.1.2 and place those vehicles again.

Run `build.cmd` from an x64 Visual Studio developer prompt to build the DLL and ZIP. The script accepts a Mod Loader SDK directory as its first argument.
