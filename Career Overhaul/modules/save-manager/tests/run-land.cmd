@echo off
setlocal
pushd "%~dp0.."
cl /nologo /LD /MT /Fo"build\legacy_land.obj" tests\legacy_land.cpp /link /OUT:build\probe\legacy_land.dll /IMPLIB:build\probe\legacy_land.lib || exit /b 1
build\runtime_test.exe build\probe\legacy_land.dll || exit /b 1
call tests\run-cash.cmd "%~1" "%~2" || exit /b 1
if "%~2"=="" (set "GAME=E:\SteamLibrary\steamapps\common\Dirt Town\dirttown.exe") else (set "GAME=%~f2")
rem The parcel, wallet and mission providers also work without Paid Vehicles.
build\port\port.exe "%GAME%" "..\dynamic-missions\package\dynamic_missions\dynamic_missions.dll" - "..\cash-control\package\cash_control\cash_control.dll" "..\land-ownership\package\land_ownership\land_ownership.dll" || exit /b 1
build\port\port.exe "%GAME%" "..\dynamic-missions\package\dynamic_missions\dynamic_missions.dll" "..\paid-vehicles\package\paid_vehicles\paid_vehicles.dll" "..\cash-control\package\cash_control\cash_control.dll" "..\land-ownership\package\land_ownership\land_ownership.dll"
if errorlevel 1 exit /b 1
build\port\port.exe "%GAME%" "..\dynamic-missions\package\dynamic_missions\dynamic_missions.dll" "build\port\vehicles\paid_vehicles.dll" "..\cash-control\package\cash_control\cash_control.dll" "..\land-ownership\package\land_ownership\land_ownership.dll"
exit /b %errorlevel%
