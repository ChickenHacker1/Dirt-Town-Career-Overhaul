@echo off
setlocal
pushd "%~dp0.."
if "%~1"=="" (set "SDK=E:\SteamLibrary\steamapps\common\Dirt Town\mods\mod_loader\sdk") else (set "SDK=%~f1")
if "%~2"=="" (set "GAME=E:\SteamLibrary\steamapps\common\Dirt Town\dirttown.exe") else (set "GAME=%~f2")
if not exist "build\wallet-tests" mkdir build\wallet-tests
set "IMGUI=vendor\imgui"
set CFG=/I"%IMGUI%" /DIMGUI_USER_CONFIG="\"imconfig_game.h\""
python -B tests\native_preflight.py "%GAME%" || exit /b 1
call build.cmd "%SDK%" || exit /b 1
cl /nologo /std:c++17 /EHsc /MT /utf-8 /I"%SDK%" %CFG% /Fobuild\wallet-tests\fixture.obj /c tests\wallets.cpp || exit /b 1
cl /nologo /std:c++17 /EHsc /MT /utf-8 /Fobuild\wallet-tests\core.obj /Febuild\wallet-check.exe ..\save-manager\core.cpp build\wallet-tests\fixture.obj build\wallets.obj build\editor.obj build\session_log.obj build\imgui\*.obj || exit /b 1
build\wallet-check.exe "%GAME%" || exit /b 1
cl /nologo /std:c++17 /EHsc /MT /utf-8 /I"%SDK%" %CFG% /Fobuild\wallet-tests\editor.obj /Febuild\editor-check.exe tests\editor.cpp build\wallets.obj build\session_log.obj build\imgui\*.obj || exit /b 1
build\editor-check.exe || exit /b 1
popd
