@echo off
rem Guided setup for your Driver game discs. See docs\JERICHO\SETUP_WIZARD.md.
cd /d "%~dp0"

rem Offer a JERICHO update first (via update_jericho --check / the existing
rem downloader). A failed or offline check is a one-line note, never a stop.
if exist "%~dp0update_jericho.bat" call :offer_update

where python >nul 2>nul && (python jericho_setup.py %* & goto :end)
where py >nul 2>nul && (py -3 jericho_setup.py %* & goto :end)
echo Python 3 was not found. Install it from python.org (tick "Add Python to PATH"), then run this again.
:end
pause
exit /b 0

:offer_update
call "%~dp0update_jericho.bat" --check
if errorlevel 3 goto :eof
if errorlevel 2 goto :ask_update
goto :eof
:ask_update
echo.
set "JER_UPD="
set /p JER_UPD=A newer or re-cut JERICHO is available. Update now before setup? [Y/N] 
if /i not "%JER_UPD%"=="Y" if /i not "%JER_UPD%"=="YES" (
	echo Continuing with the current install.
	goto :eof
)
call "%~dp0update_jericho.bat"
goto :eof
