@echo off
setlocal
pushd "%~dp0.."
if "%~1"=="" (set "SDK=E:\SteamLibrary\steamapps\common\Dirt Town\mods\mod_loader\sdk") else (set "SDK=%~f1")
if not exist "build\imgui\imgui.obj" call build.cmd "%SDK%" || exit /b 1
cl /nologo /std:c++17 /EHsc /W4 /MT /utf-8 /I"%SDK%" /I"..\paid-vehicles\vendor\imgui" /DIMGUI_USER_CONFIG="\"imconfig_game.h\"" /Fo"build\placement-test.obj" /Fe"build\placement-test.exe" tests\placement.cpp build\imgui\*.obj || exit /b 1
build\placement-test.exe || exit /b 1
popd
