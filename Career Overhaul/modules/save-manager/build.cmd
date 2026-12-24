@echo off
setlocal
pushd "%~dp0"
set "SDK=%~1"
if "%SDK%"=="" set "SDK=E:\SteamLibrary\steamapps\common\Dirt Town\mods\mod_loader\sdk"
if not exist "%SDK%\modloader.h" exit /b 1
set "IMGUI=..\paid-vehicles\vendor\imgui"
set "GUI=..\..\shared-gui"
if not exist build mkdir build
cl /nologo /std:c++17 /EHsc /O2 /Gw /MT /utf-8 /W4 /I"%SDK%" /I"%IMGUI%" /I"%GUI%" /DIMGUI_USER_CONFIG="\"imconfig_game.h\"" /Fo"build\\" /LD mod.cpp core.cpp editor.cpp "%IMGUI%\imgui.cpp" "%IMGUI%\imgui_draw.cpp" "%IMGUI%\imgui_tables.cpp" "%IMGUI%\imgui_widgets.cpp" /link /OUT:package\save_manager\save_manager.dll /IMPLIB:build\save_manager.lib
if errorlevel 1 exit /b 1
popd
