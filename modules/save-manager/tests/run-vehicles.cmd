@echo off
setlocal
pushd "%~dp0.."
set "SDK=%~1"
if "%SDK%"=="" set "SDK=..\dynamic-missions\build\loader-review\sdk"
if "%~2"=="" (set "GAME=E:\SteamLibrary\steamapps\common\Dirt Town\dirttown.exe") else (set "GAME=%~f2")
rem Build both modules and run Save Manager's tests\run.cmd first.
call tests\run-missions.cmd "%SDK%" "%GAME%" || exit /b 1
set "DM=..\dynamic-missions\package\dynamic_missions\dynamic_missions.dll"
build\port\port.exe "%GAME%" "%DM%" "..\paid-vehicles\package\paid_vehicles\paid_vehicles.dll" || exit /b 1
if not exist build\port\vehicles mkdir build\port\vehicles
cl /nologo /std:c++17 /EHsc /MT /utf-8 /I"%SDK%" /LD /Fo"build\port\vehicles\\" ..\paid-vehicles\tests\managed_provider.cpp ..\paid-vehicles\build\catalog.obj ..\paid-vehicles\build\shop_catalog.obj ..\paid-vehicles\build\new_save.obj ..\paid-vehicles\build\session_log.obj ..\paid-vehicles\build\imgui\*.obj /link /OUT:build\port\vehicles\paid_vehicles.dll /IMPLIB:build\port\vehicles\paid_vehicles.lib || exit /b 1
build\port\port.exe "%GAME%" "%DM%" build\port\vehicles\paid_vehicles.dll
exit /b %errorlevel%
