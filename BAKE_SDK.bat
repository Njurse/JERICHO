@echo off
rem BAKE SDK launcher - every BAKE tool in one window.
cd /d "%~dp0"
where pythonw >nul 2>nul && (start "" pythonw JERICHO\MODS\bake\tools\sdk\bake_sdk.py %* & goto :end)
where python >nul 2>nul && (start "" python JERICHO\MODS\bake\tools\sdk\bake_sdk.py %* & goto :end)
where py >nul 2>nul && (start "" py -3 JERICHO\MODS\bake\tools\sdk\bake_sdk.py %* & goto :end)
echo Python 3 was not found. Install it from python.org (tick "Add Python to PATH"), then run this again.
:end
