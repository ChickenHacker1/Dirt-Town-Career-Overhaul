@echo off
setlocal
pushd "%~dp0"
if "%~1"=="" (set "SDK=E:\SteamLibrary\steamapps\common\Dirt Town\mods\mod_loader\sdk") else (set "SDK=%~f1")
if not exist "build\imgui" mkdir "build\imgui"
set "IMGUI=..\paid-vehicles\vendor\imgui"
set CFG=/I"%IMGUI%" /DIMGUI_USER_CONFIG="\"imconfig_game.h\""
cl /nologo /std:c++17 /EHsc /O2 /MT /utf-8 %CFG% /c /Fo"build\imgui\\" "%IMGUI%\imgui.cpp" "%IMGUI%\imgui_draw.cpp" "%IMGUI%\imgui_tables.cpp" "%IMGUI%\imgui_widgets.cpp" || exit /b 1
cl /nologo /std:c++17 /EHsc /W4 /O2 /MT /utf-8 /I"%SDK%" %CFG% /Fo"build\\" /LD mod.cpp build\imgui\*.obj /link /OUT:package\editor_vehicles\editor_vehicles.dll /IMPLIB:build\editor_vehicles.lib || exit /b 1
copy /Y README.md package\editor_vehicles\README.md >nul || exit /b 1
copy /Y "%IMGUI%\LICENSE.txt" package\editor_vehicles\IMGUI-LICENSE.txt >nul || exit /b 1
tar.exe -a -cf Editor-Vehicles-0.1.9.zip -C package editor_vehicles || exit /b 1
popd
