@echo off
setlocal
pushd "%~dp0\.."
set "SDK=%~1"
if "%SDK%"=="" set "SDK=E:\SteamLibrary\steamapps\common\Dirt Town\mods\mod_loader\sdk"
if not exist build mkdir build
if not exist build\probe mkdir build\probe
call build.cmd "%SDK%" || exit /b 1
python -B tests\native_preflight.py %2 || exit /b 1
cl /nologo /std:c++17 /EHsc /MT /W4 /Fo"build\\" /Fe"build\core_test.exe" core.cpp tests\core_test.cpp || exit /b 1
build\core_test.exe "build\registry-fixtures" || exit /b 1
set "IMGUI=..\paid-vehicles\vendor\imgui"
cl /nologo /std:c++17 /EHsc /MT /W4 /I"%SDK%" /I"%IMGUI%" /I"..\..\shared-gui" /DIMGUI_USER_CONFIG="\"imconfig_game.h\"" /Fo"build\\" /Fe"build\runtime_test.exe" tests\runtime_test.cpp core.cpp editor.cpp "%IMGUI%\imgui.cpp" "%IMGUI%\imgui_draw.cpp" "%IMGUI%\imgui_tables.cpp" "%IMGUI%\imgui_widgets.cpp" || exit /b 1
build\runtime_test.exe || exit /b 1
cl /nologo /std:c++17 /EHsc /MT /W4 /I"%SDK%" /I"%IMGUI%" /I"..\..\shared-gui" /DIMGUI_USER_CONFIG="\"imconfig_game.h\"" /Fo"build\\" /Fe"build\editor_test.exe" tests\editor_test.cpp build\core.obj build\imgui.obj build\imgui_draw.obj build\imgui_tables.obj build\imgui_widgets.obj || exit /b 1
build\editor_test.exe || exit /b 1
cl /nologo /std:c++17 /EHsc /MT /W4 /I"%IMGUI%" /I"..\..\shared-gui" /DIMGUI_USER_CONFIG="\"imconfig_game.h\"" /Fo"build\\" /Fe"build\name_dialog_test.exe" tests\name_dialog_test.cpp build\imgui.obj build\imgui_draw.obj build\imgui_tables.obj build\imgui_widgets.obj || exit /b 1
build\name_dialog_test.exe || exit /b 1
cl /nologo /std:c++17 /EHsc /MT /W4 /LD /I"%SDK%" /Fo"build\\" tests\api-consumer\probe.cpp /link /OUT:build\linked_saves_api_test.dll /IMPLIB:build\linked_saves_api_test.lib || exit /b 1
cl /nologo /std:c++17 /EHsc /MT /W4 /Fobuild\ /Febuild\persistence.exe tests\persistence.cpp build\core.obj || exit /b 1
build\persistence.exe || exit /b 1
cl /nologo /std:c++17 /EHsc /MT /W4 /LD /I"%SDK%" /Fobuild\ tests\loader.cpp /link /OUT:build\probe\version.dll /IMPLIB:build\probe\loader.lib || exit /b 1
cl /nologo /std:c++17 /EHsc /MT /W4 /LD /Fobuild\ examples\provider.cpp /link /OUT:build\probe\example.dll /IMPLIB:build\probe\provider.lib || exit /b 1
cl /nologo /std:c++17 /EHsc /MT /W4 /Fobuild\ /Febuild\probe\shipping.exe tests\shipping.cpp || exit /b 1
build\probe\shipping.exe accept %2 || exit /b 1
build\probe\shipping.exe reject %2 || exit /b 1
popd
