@echo off
setlocal
set "SDK=E:\SteamLibrary\steamapps\common\Dirt Town\mods\mod_loader\sdk"
if not "%~1"=="" set "SDK=%~f1"
pushd "%~dp0"
set "IMGUI=..\vendor\imgui"
set "BUILD=..\build\shared_gui"
if not exist "%BUILD%" mkdir "%BUILD%"
set CFG=/I"%IMGUI%" /DIMGUI_USER_CONFIG="\"imconfig_game.h\""
rem The local 27535554 loader requires the original DLL filename.
cl /nologo /std:c++17 /EHsc /O2 /MT /utf-8 /I"%SDK%" %CFG% /Fo"%BUILD%\\" /LD runtime.cpp "%IMGUI%\imgui.cpp" "%IMGUI%\imgui_draw.cpp" "%IMGUI%\imgui_tables.cpp" "%IMGUI%\imgui_widgets.cpp" /link /OUT:package\new_save_settings\dirt_town_shared_gui.dll /IMPLIB:"%BUILD%\new_save_settings.lib"
set "RESULT=%ERRORLEVEL%"
popd
exit /b %RESULT%
