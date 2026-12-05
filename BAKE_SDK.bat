@echo off
rem BAKE SDK launcher - every BAKE tool in one window.
cd /d "%~dp0"
set "PY="
where python >nul 2>nul && set "PY=python"
if not defined PY where py >nul 2>nul && set "PY=py -3"
if not defined PY (
	echo Python 3 was not found. Install it from python.org (tick "Add Python to PATH"), then run this again.
	pause
	exit /b 1
)

rem Install requirements.txt for this Python (idempotent; already-satisfied is a no-op).
if exist "%~dp0tools\jericho_setup\reqs.py" (
	%PY% "%~dp0tools\jericho_setup\reqs.py"
	if errorlevel 1 (
		echo Could not install the Python packages the BAKE SDK needs. See the lines above.
		pause
		exit /b 1
	)
)

where pythonw >nul 2>nul && (start "" pythonw JERICHO\MODS\bake\tools\sdk\bake_sdk.py %* & goto :end)
start "" %PY% JERICHO\MODS\bake\tools\sdk\bake_sdk.py %*
:end
