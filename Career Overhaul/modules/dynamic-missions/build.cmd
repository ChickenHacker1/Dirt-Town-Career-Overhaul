@echo off
setlocal
pushd "%~dp0"
if "%~1"=="" (set "SDK=E:\SteamLibrary\steamapps\common\Dirt Town\mods\mod_loader\sdk") else (set "SDK=%~1")
if not exist "build\imgui" mkdir "build\imgui"
set "IMGUI=..\paid-vehicles\vendor\imgui"
set CFG=/I"%IMGUI%" /DIMGUI_USER_CONFIG="\"imconfig_game.h\""
cl /nologo /std:c++17 /EHsc /O2 /MT /utf-8 %CFG% /c /Fo"build\imgui\\" "%IMGUI%\imgui.cpp" "%IMGUI%\imgui_draw.cpp" "%IMGUI%\imgui_tables.cpp" "%IMGUI%\imgui_widgets.cpp" || exit /b 1
cl /nologo /std:c++17 /EHsc /W4 /O2 /MT /utf-8 /I"%SDK%" /I"..\paid-vehicles\vendor" %CFG% /Fo"build\\" /LD editor_mod.cpp editor_flags.cpp mission_requirements.cpp requirements_form.cpp player_offers.cpp offer_details.cpp ..\paid-vehicles\catalog.cpp build\imgui\*.obj /link /OUT:package\dynamic_missions\dynamic_missions.dll /IMPLIB:build\dynamic_missions.lib || exit /b 1
popd
