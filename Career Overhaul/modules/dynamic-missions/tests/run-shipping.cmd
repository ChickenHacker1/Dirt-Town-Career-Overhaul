@echo off
setlocal
pushd "%~dp0.."
if "%~1"=="" (set "GAME=E:\SteamLibrary\steamapps\common\Dirt Town\dirttown.exe") else (set "GAME=%~1")
if "%~2"=="" (set "SDK=E:\SteamLibrary\steamapps\common\Dirt Town\mods\mod_loader\sdk") else (set "SDK=%~2")
set "PROBE=build\shipping"
if not exist "%PROBE%" mkdir "%PROBE%"
python tests\native_preflight.py "%GAME%" || exit /b 1
cl /nologo /std:c++17 /EHsc /W4 /O2 /MT /utf-8 /I"%SDK%" /LD /Fo"%PROBE%\\" tests\shipping_loader.cpp /link /OUT:"%PROBE%\version.dll" /IMPLIB:"%PROBE%\version.lib" || exit /b 1
cl /nologo /std:c++17 /EHsc /W4 /O2 /MT /utf-8 /I"%SDK%" /Fo"%PROBE%\\" /Fe"%PROBE%\shipping-probe.exe" tests\shipping_probe.cpp || exit /b 1
"%PROBE%\shipping-probe.exe" "%GAME%" package\dynamic_missions\dynamic_missions.dll
exit /b %errorlevel%
