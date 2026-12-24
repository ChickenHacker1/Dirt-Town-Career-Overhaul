@echo off
setlocal
pushd "%~dp0.."
set "SDK=%~1"
if "%SDK%"=="" set "SDK=..\dynamic-missions\build\loader-review\sdk"
if "%~2"=="" (set "GAME=E:\SteamLibrary\steamapps\common\Dirt Town\dirttown.exe") else (set "GAME=%~2")
set "PORT=build\port"
if not exist "%PORT%" mkdir "%PORT%"
set "IMGUI=..\paid-vehicles\vendor\imgui"
rem Reuse the objects built by tests\run.cmd. Keep the mock loader inside the disposable fixture.
cl /nologo /std:c++17 /EHsc /MT /W4 /I"%SDK%" /LD /Fo"%PORT%\\" ..\dynamic-missions\tests\shipping_loader.cpp /link /OUT:%PORT%\version.dll /IMPLIB:%PORT%\version.lib || exit /b 1
cl /nologo /std:c++17 /EHsc /MT /W4 /I"%SDK%" /I"%IMGUI%" /I"..\..\shared-gui" /DIMGUI_USER_CONFIG="\"imconfig_game.h\"" /Fo"%PORT%\\" /Fe"%PORT%\port.exe" tests\runtime_test.cpp build\core.obj build\editor.obj build\imgui.obj build\imgui_draw.obj build\imgui_tables.obj build\imgui_widgets.obj || exit /b 1
"%PORT%\port.exe" "%GAME%" "..\dynamic-missions\package\dynamic_missions\dynamic_missions.dll"
exit /b %errorlevel%
