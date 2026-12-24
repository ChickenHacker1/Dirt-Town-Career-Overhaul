@echo off
setlocal
pushd "%~dp0.."
call tests\run-vehicles.cmd "%~1" "%~2" || exit /b 1
if "%~2"=="" (set "GAME=E:\SteamLibrary\steamapps\common\Dirt Town\dirttown.exe") else (set "GAME=%~f2")
set "DM=..\dynamic-missions\package\dynamic_missions\dynamic_missions.dll"
set "CC=..\cash-control\package\cash_control\cash_control.dll"
build\port\port.exe "%GAME%" "%DM%" "..\paid-vehicles\package\paid_vehicles\paid_vehicles.dll" "%CC%" || exit /b 1
build\port\port.exe "%GAME%" "%DM%" build\port\vehicles\paid_vehicles.dll "%CC%"
exit /b %errorlevel%
