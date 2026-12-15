@echo off
setlocal EnableExtensions
set "MODDIR=%~dp0"
set "REPO=%MODDIR%..\..\.."
set "ID=christmasevent"
set "RUNTIME=%REPO%\src_rebuild\bin\Release_dev\JERICHO\MODS\%ID%"
call "%REPO%\JERICHO\sdk\build_mods.bat" "%MODDIR:~0,-1%"
if errorlevel 1 ( echo %ID%: build failed & exit /b 1 )
if not exist "%RUNTIME%" mkdir "%RUNTIME%" >nul 2>&1
copy /y "%MODDIR%%ID%.dll" "%RUNTIME%\" >nul || exit /b 1
copy /y "%MODDIR%mod.toml" "%RUNTIME%\" >nul || exit /b 1
echo %ID%: installed (enable it in modlist.ini)
exit /b 0
