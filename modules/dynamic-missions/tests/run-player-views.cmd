@echo off
setlocal
pushd "%~dp0.."
if "%~1"=="" (set "SDK=E:\SteamLibrary\steamapps\common\Dirt Town\mods\mod_loader\sdk") else (set "SDK=%~1")
set "IMGUI=..\paid-vehicles\vendor\imgui"
set CFG=/I"%IMGUI%" /DIMGUI_USER_CONFIG="\"imconfig_game.h\""
cl /nologo /std:c++17 /EHsc /W4 /O2 /MT /utf-8 /I"%SDK%" /I"..\paid-vehicles\vendor" %CFG% /Fo"build\\" /Fe"build\player-offer-views.exe" tests\player_offer_views.cpp offer_details.cpp editor_flags.cpp mission_requirements.cpp build\catalog.obj build\imgui\*.obj || exit /b 1
build\player-offer-views.exe
exit /b %errorlevel%
