@echo off
rem Guided setup for your Driver game discs. See docs\JERICHO\SETUP_WIZARD.md.
cd /d "%~dp0"
where python >nul 2>nul && (python jericho_setup.py %* & goto :end)
where py >nul 2>nul && (py -3 jericho_setup.py %* & goto :end)
echo Python 3 was not found. Install it from python.org (tick "Add Python to PATH"), then run this again.
:end
pause
