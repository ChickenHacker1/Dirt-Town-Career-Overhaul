@echo off
setlocal
pushd "%~dp0.."
if "%~1"=="" (set "SDK=E:\SteamLibrary\steamapps\common\Dirt Town\mods\mod_loader\sdk") else (set "SDK=%~1")
if not exist "build" mkdir "build"
cl /nologo /std:c++17 /EHsc /W4 /O2 /MT /utf-8 /I"%SDK%" /I"..\paid-vehicles\vendor" /Fo"build\\" /Fe"build\editor-roundtrip.exe" tests\editor_roundtrip.cpp editor_flags.cpp mission_requirements.cpp || exit /b 1
build\editor-roundtrip.exe
exit /b %errorlevel%
