@echo off
setlocal
pushd "%~dp0"
if "%~1"=="" (set "SDK=E:\SteamLibrary\steamapps\common\Dirt Town\mods\mod_loader\sdk") else (set "SDK=%~f1")
if "%~2"=="" (set "IMGUI=..\Career Overhaul\paid-vehicles\vendor\imgui") else (set "IMGUI=%~f2")
if not exist "build" mkdir build
set CFG=/I"%IMGUI%" /DIMGUI_USER_CONFIG="\"imconfig_game.h\""
rem The local 27535554 loader requires the original DLL filename.
cl /nologo /std:c++17 /EHsc /O2 /MT /utf-8 /I"%SDK%" %CFG% /Fo"build\\" /LD runtime.cpp "%IMGUI%\imgui.cpp" "%IMGUI%\imgui_draw.cpp" "%IMGUI%\imgui_tables.cpp" "%IMGUI%\imgui_widgets.cpp" /link /OUT:package\new_save_settings\dirt_town_shared_gui.dll /IMPLIB:build\new_save_settings.lib || exit /b 1
popd
