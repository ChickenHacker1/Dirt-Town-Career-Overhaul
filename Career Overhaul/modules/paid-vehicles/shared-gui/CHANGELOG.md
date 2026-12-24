0.1.2: Improved tooltip placement. Long explanations wrap to fit the screen and appear above the control when there is too little room below it.  
0.1.2: Added padding inside the main settings panel and detail windows so button hover outlines remain visible at the edges.  
0.2.1: Added detail windows with two independently scrolling panes. Paid Vehicles uses them to show price weights and a live Shop price preview side by side.  
0.2.1: Added section dividers and rows with right-aligned values. On narrow panels, the value moves below its label.  
0.2.2: Fixed a canceled launch carrying confirmed settings into a later save. Returning to the Site Register without launching the selected site now clears those choices, including the selected linked run.  
0.2.3: Added insert_toolbar_button to the shared GUI library so multiple editor mods can add toolbar buttons in sequence while preserving the spacing between controls.  
0.2.3: Kept the existing New Save Settings controls and provider API.  
0.2.4: Let settings respond to choices made in another section before the player starts the save. For example, Cash Control can offer a shared account when the player selects a group in Linked Saves.  
0.2.4: Added settings_draft so mods can read another section's current choices.  
0.2.4: Added action_button so mods can enable or disable buttons as the player changes settings.  
0.2.5: Added a naming dialog for actions such as Create New Group in Linked Saves. The text field receives focus when the dialog opens. Blank names cannot be confirmed.  
0.2.5: Made Cancel and Esc discard the typed name and return to the main panel without changing the current selection. Mods receive the confirmed name through the optional name_dialog control.  
0.2.6: Repackaged the 0.2.5 panel without changing its executable code or provider API. This was the last build for Steam build 27366926 (25c710534b58) and Mod Loader 4.0.1.  
0.2.6: Added paper_status to the shared GUI library to wrap long messages, such as an exported map's folder path, within the available panel width.  
0.2.7: Updated the Site Register integration for Dirt Town 0.2.0, Steam build 27535554 (8bc760ee0dcf). This covers choosing a site, starting a new save and starting fresh after a save warning.  
0.2.7: Kept the existing settings controls and provider API. This build requires the local 4.0.6 compatibility loader. Stock 4.0.6 skips native mods on this game build.  
0.2.8: Renamed Dirt Town Shared GUI to New Save Settings in the mod list, download and startup log. The package folder and log ID are now new_save_settings.  
0.2.8: Kept the 0.2.7 panel and provider API. The DLL is still named dirt_town_shared_gui.dll so the local loader recognizes it.  
0.2.8: To upgrade, close Dirt Town and move the old Dirt Town Shared GUI ZIP or unpacked folder out of mods. Install one copy of New-Save-Settings-0.2.8.zip.

## New Save Settings 0.2.9

- Choose **Host New** to configure the selected map before starting a multiplayer save. **Host New Save** confirms the choices and starts hosting.
- **Host** on an existing save and **Continue** keep the saved settings. Canceling a launch clears the draft.
- Hosted games omit the single-player Linked Saves group picker. Guests keep their own inventories and wallets.
